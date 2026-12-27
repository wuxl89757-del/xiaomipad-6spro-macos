import copy
import hashlib
import json
from pathlib import Path
import struct
import unittest
from test_build_inputs import ROOT, tool


class BridgePackingTests(unittest.TestCase):
    def inputs(self):
        lock=json.loads((ROOT/'input-lock.json').read_text())
        shim=bytearray(336);shim[56:60]=b'ARMd'
        struct.pack_into('<QQ',shim,8,0xA7100000,336+0x300000)
        dtb=b'\xd0\x0d\xfe\xed'+struct.pack('>I',40)+bytes(32)
        packed=struct.pack('<8sQII',b'UNXNFAT1',1024**2,1024**2,1)+struct.pack('<II',32,8)+struct.pack('<II',0,1024**2)
        lock['transport'].update(fat_bytes=1024**2,original_shim_sha256=hashlib.sha256(shim).hexdigest(),outer_dtb_bytes=40,outer_dtb_sha256=hashlib.sha256(dtb).hexdigest())
        return bytes(shim),b'F'*0x300000,dtb,packed,lock

    def test_embedded_span_is_explicit_and_every_input_roundtrips(self):
        p=tool('bootimg_bridge_v4');inputs=self.inputs()
        data,report=p.pack(*inputs)
        self.assertEqual(report['outer_decompressed_bytes'],336+0x300000+4096)
        self.assertEqual(report['arm64_effective_image_bytes'],336+0x300000+4096)
        self.assertEqual(report['android_ramdisk_bytes'],0)
        self.assertEqual(report['packed']['encoded_bytes'],40)
        self.assertEqual(report['packed']['mailbox_span_bytes'],4096)
        self.assertEqual(report['outer_dtb_bytes'],40)
        p.verify(data,*inputs)
        for index in (16,44,1584,4100,len(data)-1):
            bad=bytearray(data);bad[index]^=1
            with self.subTest(index=index),self.assertRaises(ValueError):p.verify(bytes(bad),*inputs)
        with self.assertRaises(ValueError):p.verify(data+b'x',*inputs)

    def test_bad_geometry_size_and_independent_limits_are_rejected(self):
        p=tool('bootimg_bridge_v4');shim,fd,dtb,packed,lock=self.inputs()
        for changed in (packed[:-1],packed+b'bad',packed[:24]+struct.pack('<II',0xfffffff8,8)+packed[32:]):
            with self.subTest(),self.assertRaises(ValueError):p.pack(shim,fd,dtb,changed,lock)
        for key in ('packed_limit_bytes','mailbox_limit_bytes','boot_limit_exclusive'):
            bad=copy.deepcopy(lock);bad['transport'][key]=1
            with self.subTest(key=key),self.assertRaises(ValueError):p.pack(shim,fd,dtb,packed,bad)
        with self.assertRaises(ValueError):p.pack(shim,fd[:-1],dtb,packed,lock)

    def test_chunk_declared_decode_size_cannot_escape_its_geometry(self):
        p=tool('bootimg_bridge_v4');shim,fd,dtb,packed,lock=self.inputs()
        corrupt=bytearray(packed);struct.pack_into('<I',corrupt,36,0xffffffff)
        with self.assertRaises(ValueError):p.pack(shim,fd,dtb,bytes(corrupt),lock)


if __name__=='__main__':unittest.main()
