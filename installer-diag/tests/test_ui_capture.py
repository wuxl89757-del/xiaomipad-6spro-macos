# SPDX-License-Identifier: BSD-2-Clause-Patent
import importlib.util
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zlib


SOURCE = Path(__file__).resolve().parents[1] / 'ui/check_inputs.py'
spec = importlib.util.spec_from_file_location('ui_capture', SOURCE)
capture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(capture)


class CaptureTests(unittest.TestCase):
    def test_native_geometry_gate_requires_visible_intended_keyboard_bounds(self):
        good = {'test_geometry': {'viewport': [3048, 2032], 'keyboard': [180, 1552, 2867, 1961]}}
        self.assertEqual(capture.verify_keyboard_geometry([good]), good['test_geometry'])
        for bad in (
            [], [good, good], [{'test_geometry': {'viewport': [2032, 3048], 'keyboard': [180, 1552, 2867, 1961]}}],
            [{'test_geometry': {'viewport': [3048, 2032], 'keyboard': [360, 3174, 3047, 3583]}}],
            [{'test_geometry': {'viewport': [3048, 2032], 'keyboard': [0, 0, 20, 20]}}],
        ):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                capture.verify_keyboard_geometry(bad)

    def test_failed_native_fixture_keeps_nonzero_and_bounded_child_evidence(self):
        # Public synthetic fixtures only: reproduce the lost exit-3 lookup detail.
        stdout = 'discard-old-stdout\n' + 'x' * 5000 + '\n{"op":"ui_proxy","value":"http:"}\n'
        stderr = 'discard-old-stderr\n' + 'y' * 5000 + '\nno label "key:abc"\n'
        failure = subprocess.CalledProcessError(3, ['synthetic-native-ui'], output=stdout, stderr=stderr)
        with tempfile.TemporaryDirectory() as temporary, \
                patch.object(capture.subprocess, 'run', side_effect=failure):
            with self.assertRaises(RuntimeError) as raised:
                capture.check(Path('synthetic-native-ui'), Path('synthetic-font'), Path(temporary))
        message = str(raised.exception)
        self.assertIn('native LVGL fixture child exited 3', message)
        self.assertIn('stdout tail (4096 chars)', message)
        self.assertIn('stderr tail (4096 chars)', message)
        self.assertIn('{"op":"ui_proxy","value":"http:"}', message)
        self.assertIn('no label "key:abc"', message)
        self.assertNotIn('discard-old-stdout', message)
        self.assertNotIn('discard-old-stderr', message)
        self.assertLess(len(message), 8400)
        self.assertIs(raised.exception.__cause__, failure)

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
