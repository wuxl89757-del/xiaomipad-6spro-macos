#!/usr/bin/python3.12
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Fixed HTTPS probe child. The parent enforces a 12-second total process deadline."""
import json
from pathlib import Path
import ssl
import sys
import urllib.request

from proxy_config import normalize_proxy

URL = 'https://example.com/'
CAFILE = '/etc/ssl/certs/ca-certificates.crt'
DESTINATION = Path('/run/sheng-diag/probe.bin')
CONTROL_LIMIT = 512


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        raise RuntimeError('probe-redirect-refused')


class ExplicitHTTPProxy(urllib.request.BaseHandler):
    """Set one HTTPS CONNECT route without ambient proxy/no_proxy overrides.

    Request.set_proxy preserves the original host as _tunnel_host; Python's
    HTTPSHandler/HTTPSConnection then verifies TLS against that origin host.
    """
    handler_order = 100

    def __init__(self, proxy):
        self.authority = proxy.removeprefix('http://')

    def https_open(self, request):
        if request.full_url != URL:
            raise RuntimeError('probe-url-changed')
        request.set_proxy(self.authority, 'http')
        return None


def read_control(stream):
    body = stream.read(CONTROL_LIMIT + 1)
    if len(body) > CONTROL_LIMIT:
        raise ValueError('invalid-probe-control')
    try:
        message = json.loads(body)
    except (ValueError, UnicodeError):
        raise ValueError('invalid-probe-control') from None
    if not isinstance(message, dict) or set(message) != {'proxy'}:
        raise ValueError('invalid-probe-control')
    return normalize_proxy(message['proxy'])


def probe(proxy=''):
    proxy = normalize_proxy(proxy)
    context = ssl.create_default_context(cafile=CAFILE)
    handlers = [urllib.request.ProxyHandler({}), NoRedirect(), urllib.request.HTTPSHandler(context=context)]
    if proxy:
        handlers.append(ExplicitHTTPProxy(proxy))
    opener = urllib.request.build_opener(*handlers)
    # Proxy mode resolves only the proxy endpoint locally. The CONNECT authority
    # remains example.com:443 and the proxy resolves the origin; no origin-DNS gate.
    # All resolution happens in this child under the parent's total deadline.
    with opener.open(URL, timeout=10) as response:
        if response.geturl() != URL:
            raise RuntimeError('probe-url-changed')
        body = response.read(65537)
        if len(body) > 65536:
            raise RuntimeError('https-size-limit')
        DESTINATION.write_bytes(body)
        return {'https_status': response.status, 'bytes': len(body), 'tls_verified': True,
                'proxy_enabled': bool(proxy), 'dns_scope': 'proxy-mediated' if proxy else 'local-origin'}


if __name__ == '__main__':
    print(json.dumps(probe(read_control(sys.stdin.buffer))))
