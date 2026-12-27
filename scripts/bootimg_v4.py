#!/usr/bin/env python3
"""Minimal Android boot v4 transport: gzip(BootShim + FD) + DTB; no ramdisk.

Every byte, metadata field and padding span is checked before publication.
SPDX-License-Identifier: BSD-2-Clause
"""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import struct
import zlib

PAGE = 4096
HEADER_SIZE = 1584
MAX_IMAGE = 201326592  # observed actual boot partition size, stricter than historical profile
FD_BASE = 0xA7100000
FD_SIZE = 0x300000


def align(size):
    return (size + PAGE - 1) // PAGE * PAGE


def validate_inputs(shim, fd, dtb):
    if len(fd) != FD_SIZE:
        raise ValueError('firmware FD must be exactly 0x300000 bytes')
    if len(shim) < 64 or shim[56:60] != b'ARM\x64':
        raise ValueError('BootShim requires the ARM64 Image header')
    if struct.unpack_from('<Q', shim, 8)[0] != FD_BASE:
        raise ValueError('BootShim FD base differs')
    if struct.unpack_from('<Q', shim, 16)[0] != len(shim) + len(fd):
        raise ValueError('BootShim Image size differs')
    if len(dtb) < 40 or dtb[:4] != b'\xd0\x0d\xfe\xed' or struct.unpack_from('>I', dtb, 4)[0] != len(dtb):
        raise ValueError('invalid compiled DTB length or magic')


def header(kernel_size):
    result = bytearray(PAGE)
    result[:8] = b'ANDROID!'
    # size, empty ramdisk, no OS metadata, v4 header size; reserved and cmdline zero.
    struct.pack_into('<4I', result, 8, kernel_size, 0, 0, HEADER_SIZE)
    struct.pack_into('<I', result, 40, 4)
    # v4 signature_size at offset 1580 is zero; no boot signature or AVB material.
    return bytes(result)


def pack(shim, fd, dtb):
    validate_inputs(shim, fd, dtb)
    kernel = gzip.compress(shim + fd, compresslevel=9, mtime=0) + dtb
    data = header(len(kernel)) + kernel + bytes(align(len(kernel)) - len(kernel))
    if len(data) > MAX_IMAGE:
        raise ValueError('image exceeds actual boot partition capacity')
    verify(data, shim, fd, dtb)
    return data


def verify(data, shim, fd, dtb):
    validate_inputs(shim, fd, dtb)
    if len(data) < PAGE or len(data) > MAX_IMAGE:
        raise ValueError('invalid boot image size')
    kernel_size = struct.unpack_from('<I', data, 8)[0]
    if data[:PAGE] != header(kernel_size):
        raise ValueError('unexpected boot v4 header metadata, ramdisk or padding')
    expected_size = PAGE + align(kernel_size)
    if len(data) != expected_size or any(data[PAGE + kernel_size:]):
        raise ValueError('unexpected image length, trailing data or padding')
    kernel = data[PAGE:PAGE + kernel_size]
    if kernel != gzip.compress(shim + fd, compresslevel=9, mtime=0) + dtb:
        raise ValueError('unexpected gzip encoding or payload metadata')
    unpacker = zlib.decompressobj(16 + zlib.MAX_WBITS)
    try:
        combined = unpacker.decompress(kernel, len(shim) + len(fd) + 1)
    except zlib.error as error:
        raise ValueError('invalid gzip payload') from error
    if combined != shim + fd or not unpacker.eof or unpacker.unused_data != dtb:
        raise ValueError('BootShim, firmware and appended DTB did not round-trip')
    return {'header_version': 4, 'header_size': HEADER_SIZE, 'page_size': PAGE,
            'ramdisk_bytes': 0, 'signature_bytes': 0, 'image_bytes': len(data),
            'max_image_bytes': MAX_IMAGE, 'kernel_bytes': kernel_size,
            'fd_base': hex(FD_BASE), 'fd_bytes': len(fd), 'shim_bytes': len(shim),
            'image_sha256': hashlib.sha256(data).hexdigest(),
            'fd_sha256': hashlib.sha256(fd).hexdigest(),
            'shim_sha256': hashlib.sha256(shim).hexdigest(),
            'dtb_sha256': hashlib.sha256(dtb).hexdigest(), 'hardware_tested': False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('shim', 'fd', 'dtb', 'output', 'report'):
        parser.add_argument('--' + name, required=True, type=Path)
    args = parser.parse_args()
    inputs = [getattr(args, name).read_bytes() for name in ('shim', 'fd', 'dtb')]
    data = pack(*inputs)
    report = verify(data, *inputs)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    pending = args.output.with_suffix(args.output.suffix + '.pending')
    pending.write_bytes(data)
    # Inspect the bytes actually written; publish only after the independent unpack.
    verify(pending.read_bytes(), *inputs)
    pending.replace(args.output)
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('verified Android v4 image:', args.output, len(data), 'bytes, ramdisk=0')


if __name__ == '__main__':
    main()
