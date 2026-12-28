# SPDX-License-Identifier: BSD-2-Clause-Patent
import io
import json
import os
from pathlib import Path
import socket
import ssl
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, patch

from test_diag import HERE, diag, probe

sys.path.insert(0, str(HERE / 'runtime'))
from proxy_config import normalize_proxy


class ProxyValidationTests(unittest.TestCase):
    def test_blank_is_direct_and_supported_endpoints_are_normalized(self):
        for value, expected in [('', ''), ('proxy.example:8080', 'http://proxy.example:8080'),
                                ('HTTP://Proxy.Example:080', 'http://proxy.example:80'),
                                ('192.0.2.1:3128', 'http://192.0.2.1:3128'),
                                ('[2001:db8:0::1]:8080', 'http://[2001:db8::1]:8080'),
                                ('localhost:1', 'http://localhost:1')]:
            with self.subTest(value=value):
                self.assertEqual(normalize_proxy(value), expected)

    def test_malformed_or_unsupported_input_is_rejected_without_echo(self):
        values = [None, 7, ' ', ' proxy:80', 'proxy:80 ', 'proxy\n:80', 'proxy\t:80',
                  'https://proxy:80', 'socks5://proxy:80', 'http://user:pass@proxy:80',
                  'proxy:80/', 'proxy:80?q=1', 'proxy:80#fragment', 'proxy:0', 'proxy:65536',
                  'proxy:-1', 'proxy:abc', 'proxy', 'proxy:80:81', '[::1]', '::1:80',
                  '[not-ipv6]:80', '[fe80::1%eth0]:80', '999.1.1.1:80', 'bad..host:80',
                  '-bad.example:80', 'bad_.example:80', 'a' * 64 + '.example:80', '代理:80']
        for value in values:
            with self.subTest(value=repr(value)):
                with self.assertRaises(ValueError) as caught:
                    normalize_proxy(value)
                self.assertEqual(str(caught.exception), 'invalid-proxy')


class ProbeRoutingTests(unittest.TestCase):
    def execute_probe(self, value, body=b'[]'):
        captured = {}
        original_handler = probe.urllib.request.HTTPSHandler
        response = MagicMock()
        response.code = response.status = 200
        response.msg = 'OK'
        response.info.return_value = {}
        response.geturl.return_value = probe.URL
        response.read.return_value = body
        response.__enter__.return_value = response
        class Transport(original_handler):
            def https_open(self, request):
                captured['host'] = request.host
                captured['tunnel_host'] = getattr(request, '_tunnel_host', None)
                captured['context'] = self._context
                return response
        context = ssl.create_default_context()
        with tempfile.TemporaryDirectory() as temporary, \
                patch.dict(os.environ, {'https_proxy': 'http://ambient.invalid:1', 'NO_PROXY': '*'}), \
                patch.object(probe.urllib.request, 'HTTPSHandler', Transport), \
                patch.object(probe.ssl, 'create_default_context', return_value=context) as ca, \
                patch.object(probe, 'DESTINATION', Path(temporary) / 'probe.bin'), \
                patch.object(socket, 'getaddrinfo', side_effect=AssertionError('no preflight origin DNS')):
            result = probe.probe(value)
            self.assertEqual((Path(temporary) / 'probe.bin').read_bytes(), body)
        ca.assert_called_once_with(cafile=probe.CAFILE)
        self.assertTrue(context.check_hostname)
        self.assertEqual(context.verify_mode, ssl.CERT_REQUIRED)
        self.assertIs(captured['context'], context)
        return captured, result

    def test_blank_uses_direct_actual_opener_path_without_ambient_proxy(self):
        captured, result = self.execute_probe('')
        self.assertEqual(captured['host'], 'api.github.com')
        self.assertIsNone(captured['tunnel_host'])
        self.assertFalse(result['proxy_enabled'])
        self.assertEqual(result['dns_scope'], 'local-origin')
        self.assertEqual(result['release_tag'], '')

    def test_explicit_proxy_routes_connect_despite_no_proxy_and_no_origin_dns(self):
        captured, result = self.execute_probe('http://192.0.2.10:8080')
        self.assertEqual(captured['host'], '192.0.2.10:8080')
        self.assertEqual(captured['tunnel_host'], 'api.github.com')
        self.assertTrue(result['proxy_enabled'])
        self.assertEqual(result['dns_scope'], 'proxy-mediated')

    def test_release_feed_reports_a_tag(self):
        _, result = self.execute_probe('', b'[{"tag_name":"v0.1.0"}]')
        self.assertEqual(result['release_tag'], 'v0.1.0')

    def test_child_control_is_bounded_and_has_exact_schema(self):
        self.assertEqual(probe.read_control(io.BytesIO(b'{"proxy":"proxy.example:80"}')), 'http://proxy.example:80')
        for body in [b'x' * 513, b'{}', b'{"proxy":"","url":"https://other.invalid"}',
                     b'{"proxy":null}', b'{"proxy":"proxy:80/path"}']:
            with self.subTest(body=body[:30]), self.assertRaises(ValueError):
                probe.read_control(io.BytesIO(body))


class ProxySessionTests(unittest.TestCase):
    def setUp(self):
        self.saved = (diag.SESSION_PROXY, diag.SESSION_PROXY_DRAFT)
        diag.SESSION_PROXY = diag.SESSION_PROXY_DRAFT = ''

    def tearDown(self):
        diag.SESSION_PROXY, diag.SESSION_PROXY_DRAFT = self.saved

    def test_proxy_goes_only_to_fixed_child_stdin_under_total_deadline(self):
        diag.SESSION_PROXY = 'http://private.example:8080'
        result = {'https_status': 200, 'bytes': 2, 'tls_verified': True,
                  'proxy_enabled': True, 'dns_scope': 'proxy-mediated', 'release_tag': ''}
        with patch.object(diag, 'run', return_value=json.dumps(result)) as run:
            self.assertEqual(diag.https_probe(), result)
        self.assertEqual(run.call_args.args, (diag.PROBE_PROGRAM,))
        self.assertEqual(run.call_args.kwargs['timeout'], 12)
        self.assertEqual(json.loads(run.call_args.kwargs['input_text']), {'proxy': diag.SESSION_PROXY})
        self.assertNotIn('private', ' '.join(diag.PROBE_PROGRAM))

    def test_legacy_join_and_probe_schemas_remain_accepted(self):
        with patch.object(diag, 'storage_ok'), patch.object(diag, 'event'), \
                patch.object(diag, 'network_status', return_value={'associated': True, 'ip': '192.0.2.10'}), \
                patch.object(diag, 'wpa') as wpa:
            self.assertTrue(diag.dispatch({'op': 'join', 'ssid': 'fixture', 'password': 'fixture-pass'})['associated'])
            wpa.return_value.join.assert_called_once_with('fixture', 'fixture-pass')
        result = {'https_status': 200, 'bytes': 1, 'tls_verified': True,
                  'proxy_enabled': False, 'dns_scope': 'local-origin', 'release_tag': ''}
        with patch.object(diag, 'storage_ok'), patch.object(diag, 'event'), patch.object(diag, 'https_probe', return_value=result):
            self.assertEqual(diag.dispatch({'op': 'probe'}), result)

    def test_invalid_proxy_prevents_join_and_probe(self):
        with patch.object(diag, 'storage_ok'), patch.object(diag, 'wpa') as wpa, patch.object(diag, 'https_probe') as https:
            for message in [{'op': 'join', 'ssid': 'fixture', 'password': 'fixture-pass', 'proxy': 'bad/path:80'},
                            {'op': 'probe', 'proxy': 'bad/path:80'}]:
                with self.assertRaises(ValueError):
                    diag.dispatch(message)
            wpa.assert_not_called()
            https.assert_not_called()

    def test_draft_survives_status_and_errors_but_is_private_and_not_enabled(self):
        private = 'http://private.example:'
        with patch.object(diag, 'storage_ok'):
            diag.dispatch({'op': 'ui_proxy', 'value': private}, local=True)
        self.assertEqual(diag.gui_private_state(), {'proxy_text': private})
        self.assertFalse(diag.session_proxy_status()['proxy_enabled'])
        with self.assertRaises(ValueError):
            diag.dispatch({'op': 'ui_proxy', 'value': private}, local=False)
        with tempfile.TemporaryDirectory() as temporary, patch.object(diag, 'RUN', Path(temporary)):
            reply = diag.safe_reply({'op': 'proxy', 'value': private})
            exported = json.dumps(reply) + (Path(temporary) / 'events.jsonl').read_text() + json.dumps(diag.session_proxy_status())
            self.assertNotIn('private', exported)
            self.assertNotIn('http://', exported)
        self.assertEqual(diag.gui_private_state(), {'proxy_text': private})

    def test_explicit_blank_resets_session_to_direct(self):
        with patch.object(diag, 'storage_ok'):
            self.assertTrue(diag.dispatch({'op': 'proxy', 'value': 'Proxy.Example:8080'})['proxy_enabled'])
            self.assertFalse(diag.dispatch({'op': 'proxy', 'value': ''})['proxy_enabled'])
        self.assertEqual(diag.SESSION_PROXY, '')
        self.assertEqual(diag.gui_private_state(), {'proxy_text': ''})
