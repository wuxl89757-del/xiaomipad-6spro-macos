# SPDX-License-Identifier: BSD-2-Clause-Patent
import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest
import zlib


SOURCE = Path(__file__).resolve().parents[1] / 'ui/check_inputs.py'
spec = importlib.util.spec_from_file_location('ui_capture', SOURCE)
capture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(capture)


class CaptureTests(unittest.TestCase):
    def test_shipping_geometry_ppm_to_png_is_lossless_and_crc_valid(self):
        width, height = 3048, 2032
        row = (bytes(range(256)) * 36)[:width * 3]
        with tempfile.TemporaryDirectory() as temporary:
            source, destination = Path(temporary) / 'source.ppm', Path(temporary) / 'target.png'
            source.write_bytes(b'P6\n3048 2032\n255\n' + row * height)
            capture.ppm_to_png(source, destination)
            self.assertFalse(source.exists())
            encoded = destination.read_bytes()
        self.assertEqual(encoded[:8], b'\x89PNG\r\n\x1a\n')
        position, chunks = 8, {}
        while position < len(encoded):
            size = struct.unpack_from('>I', encoded, position)[0]
            kind = encoded[position + 4:position + 8]
            body = encoded[position + 8:position + 8 + size]
            crc = struct.unpack_from('>I', encoded, position + 8 + size)[0]
            self.assertEqual(crc, zlib.crc32(kind + body) & 0xffffffff)
            chunks[kind] = body
            position += size + 12
        self.assertEqual(struct.unpack('>IIBBBBB', chunks[b'IHDR']), (width, height, 8, 2, 0, 0, 0))
        self.assertEqual(zlib.decompress(chunks[b'IDAT']), (b'\0' + row) * height)

    def test_wrong_geometry_or_truncated_capture_is_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            source, destination = Path(temporary) / 'source.ppm', Path(temporary) / 'target.png'
            for body in (b'P6\n1 1\n255\nabc', b'P6\n3048 2032\n255\nabc'):
                source.write_bytes(body)
                with self.assertRaises(ValueError):
                    capture.ppm_to_png(source, destination)
                self.assertFalse(destination.exists())
