# SPDX-License-Identifier: BSD-2-Clause-Patent
import importlib.util
import io
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import subprocess
import time
import types
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parents[1]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


builder = load('diag_builder', HERE / 'build.py')
try:
    import fcntl
except ImportError:
    # Windows host parser/safety tests inject the Linux-only ioctl boundary.
    sys.modules['fcntl'] = types.SimpleNamespace(ioctl=None)
diag = load('diag_runtime', HERE / 'runtime/diag.py')
probe = load('diag_probe', HERE / 'runtime/probe.py')


class SafetyTests(unittest.TestCase):
    def test_control_protocol_rejects_writes_paths_and_shell(self):
        for message in [{'op': 'shell', 'command': 'id'}, {'op': 'flash'}, {'op': 'mount'},
                        {'op': 'status', 'path': '/dev/sda'}, {'op': 'join', 'ssid': 'test'},
                        {'op': 'probe', 'url': 'https://other.invalid'}, None, [], 'status']:
            with self.subTest(message=message):
                with self.assertRaises(ValueError):
                    diag.dispatch(message)

    def test_all_real_block_nodes_get_ro_and_never_rw(self):
        with tempfile.TemporaryDirectory() as temporary:
            base = Path(temporary)
            for n in ('sda', 'sda1', 'sdb', 'sdb12', 'ram0', 'loop0', 'zram0'):
                (base / 'sys/class/block' / n).mkdir(parents=True)
                (base / 'dev').mkdir(exist_ok=True)
                (base / 'dev' / n).touch()
            calls = []
            def ioctl(fd, operation, value, *args):
                calls.append((operation, bytes(value)))
                if operation == diag.BLKROGET:
                    value[:] = (1).to_bytes(4, sys.byteorder)
            self.assertEqual(diag.protect_storage(base / 'sys', base / 'dev', ioctl), 4)
            self.assertEqual(len(calls), 8)
            self.assertTrue(all(value == (1).to_bytes(4, sys.byteorder)
                                for operation, value in calls if operation == diag.BLKROSET))

    def test_optional_operation_stops_on_ro_failure(self):
        with patch.object(diag, 'protect_storage', side_effect=OSError('denied')), patch.object(diag, 'wpa') as wpa:
            with self.assertRaises(OSError):
                diag.dispatch({'op': 'scan'})
            wpa.assert_not_called()

    def test_logs_never_include_exception_or_credentials(self):
        with tempfile.TemporaryDirectory() as temporary, patch.object(diag, 'RUN', Path(temporary)):
            with patch.object(diag, 'dispatch', side_effect=RuntimeError('private SSID and password')):
                result = diag.safe_reply({'op': 'join', 'ssid': 'private', 'password': 'secret'})
            text = json.dumps(result) + (Path(temporary) / 'events.jsonl').read_text()
            self.assertNotIn('private', text)
            self.assertNotIn('secret', text)
            self.assertEqual(result, {'ok': False, 'error': 'RuntimeError'})

    def test_mounts_are_virtual_and_no_storage_tool_calls(self):
        source = (HERE / 'runtime/diag.py').read_text()
        self.assertNotIn('shell=True', source)
        self.assertNotIn('BLKROSET, (0)', source)
        self.assertNotIn("['/bin/mount'", source)
        self.assertNotIn('/dev/disk/by-partlabel', source)
        self.assertLess(source.index("target=usb_worker"), source.index("for name in ('qrtr', 'qrtr-smd'"))
        self.assertIn("'SCSI_UFSHCD'", (HERE / 'build.py').read_text(encoding='utf-8'))


class NetworkTests(unittest.TestCase):
    def test_scan_parser_deduplicates_and_rejects_bad_rows(self):
        header = 'bssid / frequency / signal level / flags / ssid\n'
        reply = header + ('00:11\t5180\t-80\t[WPA2-PSK]\tTest\\x20Network\n'
                          '22:33\t5180\t-40\t[WPA2-PSK]\tTest\\x20Network\n'
                          '44:55\t2412\t-70\t[ESS]\tOpen\n'
                          'bad\t2412\tbroken\t[ESS]\tBad\n'
                          '00:00\t2412\t-30\t[ESS]\tBad\\nName\n')
        result = diag.parse_scan(reply)
        self.assertEqual([n['ssid'] for n in result], ['Test Network', 'Open'])
        self.assertEqual(result[0]['signal'], -40)
        self.assertTrue(result[0]['secure'])
        self.assertFalse(result[1]['secure'])

    def test_join_validates_before_sending_commands(self):
        wpa = object.__new__(diag.Supplicant)
        with patch.object(wpa, 'request') as request:
            for ssid, password in [('', 'abcdefgh'), ('x' * 33, ''), ('x', 'short'), ('x', 'x' * 64)]:
                with self.assertRaises(ValueError):
                    wpa.join(ssid, password)
            request.assert_not_called()

    def test_https_probe_has_fixed_endpoint_verified_tls_and_bound(self):
        source = (HERE / 'runtime/probe.py').read_text()
        self.assertIn("ssl.create_default_context(cafile=", source)
        self.assertEqual(probe.URL, 'https://example.com/')
        self.assertIn('response.read(65537)', source)
        self.assertNotIn('_create_unverified_context', source)
        self.assertNotIn('CERT_NONE', source)
        self.assertNotIn('http://', source)

    def test_redirects_including_https_to_http_are_rejected(self):
        request = probe.urllib.request.Request('https://example.com/')
        for target in ('http://example.org/', 'https://example.org/', 'https://example.com/other'):
            with self.subTest(target=target), self.assertRaises(RuntimeError):
                probe.NoRedirect().redirect_request(request, None, 302, 'Found', {}, target)

    def test_https_total_deadline_covers_a_stuck_child(self):
        # A real child simulates stalled DNS/read. subprocess.run must kill and reap
        # its own process within one total deadline, independent of socket progress.
        start = time.monotonic()
        with patch.object(diag, 'PROBE_PROGRAM', [sys.executable, '-c', 'import time; time.sleep(30)']), \
                patch.object(diag, 'PROBE_TIMEOUT', .15):
            with self.assertRaises(subprocess.TimeoutExpired):
                diag.https_probe()
        self.assertLess(time.monotonic() - start, 3)

    def test_oversized_response_cannot_create_a_download(self):
        from unittest.mock import MagicMock
        reply = MagicMock()
        reply.__enter__.return_value = reply
        reply.geturl.return_value = probe.URL
        reply.read.return_value = b'x' * 65537
        opener = MagicMock()
        opener.open.return_value = reply
        with tempfile.TemporaryDirectory() as temporary:
            destination = Path(temporary) / 'probe.bin'
            with patch.object(probe.ssl, 'create_default_context'), \
                    patch.object(probe.urllib.request, 'build_opener', return_value=opener), \
                    patch.object(probe, 'DESTINATION', destination):
                with self.assertRaises(RuntimeError):
                    probe.probe()
            self.assertFalse(destination.exists())
        reply.read.assert_called_once_with(65537)

    def test_touch_transform_enum_and_corners(self):
        with patch.object(diag, 'storage_ok'):
            with self.assertRaises(ValueError):
                diag.dispatch({'op': 'transform', 'value': '$(danger)'})
            with self.assertRaises(ValueError):
                diag.dispatch({'op': 'corner', 'corner': 'unknown'})


class PackingTests(unittest.TestCase):
    def reference(self):
        return dict(ramdisk=b'', ramdisk_addr=0, kernel_addr=32768, tags_addr=31457280)

    def test_v0_roundtrip_all_fields_and_no_released_ramdisk(self):
        payload = b'test-only-kernel' * 1000
        packed = builder.pack_boot(payload, self.reference())
        parsed = builder.parse_boot(packed)
        self.assertEqual(parsed['kernel'], payload)
        self.assertEqual(parsed['ramdisk'], b'')
        self.assertEqual(parsed['kernel_addr'], 32768)
        self.assertEqual(parsed['ramdisk_addr'], 0)
        self.assertEqual(parsed['tags_addr'], 31457280)
        self.assertEqual(parsed['cmdline'], builder.CMDLINE)
        self.assertNotIn(b'root=PARTLABEL', packed[:4096])
        self.assertNotIn(b'mem=', builder.CMDLINE)
        self.assertEqual(len(packed) % 4096, 0)

    def test_transport_rejects_ramdisk_trailer_and_bad_version(self):
        with self.assertRaises(ValueError):
            builder.pack_boot(b'kernel', {**self.reference(), 'ramdisk': b'unsafe'})
        good = builder.pack_boot(b'kernel', self.reference())
        for bad in [good + b'x', good[:8], good[:40] + struct.pack('<I', 3) + good[44:]]:
            with self.assertRaises(ValueError):
                builder.parse_boot(bad)

    def test_module_closure_includes_dependencies_and_rejects_missing(self):
        deps = 'kernel/a.ko: kernel/b.ko\nkernel/b.ko:\nkernel/c.ko:\n'
        self.assertEqual(builder.module_closure(deps, ['a']), ['kernel/a.ko', 'kernel/b.ko'])
        with self.assertRaises(ValueError):
            builder.module_closure('kernel/a.ko: absent.ko\n', ['a'])

    def test_newc_contains_only_requested_files_and_modes(self):
        with tempfile.TemporaryDirectory() as temporary:
            p = Path(temporary)
            (p / 'init').write_text('#!/usr/bin/python3.12\n')
            result = builder.newc(p)
            self.assertTrue(result.startswith(b'070701'))
            self.assertIn(b'init\0', result)
            self.assertIn(b'TRAILER!!!\0', result)

    def test_source_locks_and_coherent_closure(self):
        lock = builder.LOCK
        self.assertEqual(lock['kernel']['commit'], '87ac0f2347eb433933841e6854950dd90e96e6b2')
        self.assertEqual(len(lock['reference_module_closure']), 20)
        self.assertIn('qrtr-smd', lock['module_roots'])
        self.assertIn('kernel/net/qrtr/qrtr-smd.ko.zst', lock['reference_module_closure'])
        for pin in lock['packages'] + lock['ui_inputs']:
            self.assertRegex(pin['sha256'], r'^[0-9a-f]{64}$')
        self.assertEqual(lock['firmware']['files']['novatek/novatek_nt36532_n81a_fw_csot.bin']['sha256'],
                         '750508bb4d75472d35ce5852ec8470d66afa6bf4a4274c136b3759034260ef59')


class ProcessTests(unittest.TestCase):
    def test_owned_reaper_preserves_unrelated_child_exit_status(self):
        # The unrelated child exits first; a waitpid(-1) loop would steal exit 7
        # from its Popen owner and can make a failed operation appear successful.
        owned = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(5)'])
        other = subprocess.Popen([sys.executable, '-c', 'raise SystemExit(7)'])
        try:
            time.sleep(.15)
            with patch.object(diag, 'WPA', types.SimpleNamespace(process=owned)):
                diag.reap_owned()
            self.assertEqual(other.wait(timeout=3), 7)
            self.assertIsNone(owned.poll())
        finally:
            owned.terminate()
            owned.wait(timeout=3)
            if other.poll() is None:
                other.terminate()
                other.wait(timeout=3)


if __name__ == '__main__':
    unittest.main()
