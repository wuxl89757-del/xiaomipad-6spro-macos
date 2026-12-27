#!/usr/bin/env python3
"""Payload-aware v4 transport, independent of the unchanged strict preview packer.
SPDX-License-Identifier: BSD-2-Clause-Patent
"""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import struct
import zlib
from prepare_linux_payload import check_packed, require, sha

PAGE=4096


def aligned(value): return (value+PAGE-1)//PAGE*PAGE


def header(size):
    data=bytearray(PAGE);data[:8]=b'ANDROID!'
    struct.pack_into('<4I',data,8,size,0,0,1584);struct.pack_into('<I',data,40,4)
    return bytes(data)


def combined_inputs(shim,fd,dtb,packed,lock):
    t=lock['transport'];geometry=check_packed(packed)
    require(geometry['logical_bytes']==t['fat_bytes'],'packed logical FAT size differs from fixed capacity')
    require(len(shim)==t['original_shim_bytes'] and sha(shim)==t['original_shim_sha256'],'original BootShim identity differs')
    require(shim[56:60]==b'ARMd' and struct.unpack_from('<QQ',shim,8)==(t['fd_base'],len(shim)+t['fd_bytes']),'original BootShim header differs')
    require(len(fd)==t['fd_bytes']==0x300000,'firmware FD length differs')
    require(len(dtb)==t['outer_dtb_bytes'] and sha(dtb)==t['outer_dtb_sha256'],'accepted outer dummy DTB identity differs')
    require(dtb[:4]==b'\xd0\x0d\xfe\xed' and struct.unpack_from('>I',dtb,4)[0]==len(dtb),'outer DTB geometry differs')
    require(len(packed)<=t['packed_limit_bytes'] and geometry['mailbox_span_bytes']<=t['mailbox_limit_bytes'],'packed FAT exceeds independent transport limits')
    padded=packed+bytes(geometry['mailbox_span_bytes']-len(packed))
    changed=bytearray(shim);span=len(shim)+len(fd)+len(padded)
    require(span<2**64,'outer decompressed span overflow')
    struct.pack_into('<Q',changed,16,span)
    return bytes(changed)+fd+padded,geometry,bytes(changed)


def pack(shim,fd,dtb,packed,lock):
    combined,geometry,changed=combined_inputs(shim,fd,dtb,packed,lock)
    gz=gzip.compress(combined,compresslevel=9,mtime=0);kernel=gz+dtb
    data=header(len(kernel))+kernel+bytes(aligned(len(kernel))-len(kernel))
    require(len(data)<lock['transport']['boot_limit_exclusive'],'complete boot image exceeds strict actual partition bound')
    report=verify(data,shim,fd,dtb,packed,lock)
    return data,report


def verify(data,shim,fd,dtb,packed,lock):
    combined,geometry,changed=combined_inputs(shim,fd,dtb,packed,lock)
    require(PAGE<=len(data)<lock['transport']['boot_limit_exclusive'],'boot image length invalid')
    size=struct.unpack_from('<I',data,8)[0]
    require(data[:PAGE]==header(size),'v4 header/metadata/header padding differs')
    require(len(data)==PAGE+aligned(size) and not any(data[PAGE+size:]),'boot trailing data or page padding differs')
    kernel=data[PAGE:PAGE+size];gz=gzip.compress(combined,compresslevel=9,mtime=0)
    require(kernel==gz+dtb,'outer gzip encoding or appended dummy bytes differ')
    inflater=zlib.decompressobj(31)
    try: raw=inflater.decompress(kernel,len(combined)+1)
    except zlib.error: raise ValueError('outer gzip invalid') from None
    require(raw==combined and inflater.eof and inflater.unused_data==dtb,'shim/FD/padded packed FAT/dummy did not round-trip')
    return {'header_version':4,'header_bytes':1584,'page_bytes':PAGE,'android_ramdisk_bytes':0,'signature_bytes':0,
            'boot_image_bytes':len(data),'boot_image_sha256':sha(data),'boot_limit_exclusive':lock['transport']['boot_limit_exclusive'],
            'kernel_payload_bytes':size,'kernel_page_padding_bytes':aligned(size)-size,'outer_gzip_bytes':len(gz),
            'outer_decompressed_bytes':len(combined),'arm64_effective_image_bytes':struct.unpack_from('<Q',raw,16)[0],
            'outer_dtb_bytes':len(dtb),'outer_dtb_sha256':sha(dtb),'shim_bytes':len(shim),
            'original_shim_sha256':sha(shim),'embedded_shim_sha256':sha(changed),
            'fd_base':lock['transport']['fd_base'],'fd_bytes':len(fd),'fd_sha256':sha(fd),
            'packed':geometry,'packed_4k_padding_bytes':geometry['mailbox_span_bytes']-len(packed),
            'hardware_tested':False}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('shim','fd','outer-dtb','packed','lock','output','report'): parser.add_argument('--'+name,required=True,type=Path)
    args=parser.parse_args();lock=json.loads(args.lock.read_text())
    inputs=[getattr(args,name).read_bytes() for name in ('shim','fd','outer_dtb','packed')]
    data,report=pack(*inputs,lock)
    args.output.parent.mkdir(parents=True,exist_ok=True)
    pending=args.output.with_suffix(args.output.suffix+'.pending');pending.write_bytes(data)
    verify(pending.read_bytes(),*inputs,lock);pending.replace(args.output)
    args.report.write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print('Payload-aware v4 roundtrip passed; Android ramdisk empty; hardware untested.')
