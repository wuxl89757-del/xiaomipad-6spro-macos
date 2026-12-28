#!/usr/bin/python3.12
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Read the project's public release feed under the parent's total deadline."""
import json
from pathlib import Path
import ssl
import sys
import urllib.request

from proxy_config import normalize_proxy

URL = 'https://api.github.com/repos/wuxl89757-del/xiaomipad-6spro-macos/releases?per_page=1'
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
    request = urllib.request.Request(URL, headers={'Accept': 'application/vnd.github+json',
                                                   'User-Agent': 'sheng-install-update/1'})
    # The CONNECT route resolves the origin at the proxy, while TLS verifies the origin.
    with opener.open(request, timeout=10) as response:
        if response.geturl() != URL or response.status != 200:
            raise RuntimeError('probe-url-changed')
        body = response.read(65537)
        if len(body) > 65536:
            raise RuntimeError('https-size-limit')
        releases = json.loads(body)
        if not isinstance(releases, list) or len(releases) > 1:
            raise RuntimeError('invalid-release-feed')
        tag = ''
        if releases:
            release = releases[0]
            tag = release.get('tag_name') if isinstance(release, dict) else None
            if not isinstance(tag, str) or not 1 <= len(tag) <= 128 or not tag.isprintable():
                raise RuntimeError('invalid-release-tag')
        DESTINATION.write_bytes(body)
        return {'https_status': response.status, 'bytes': len(body), 'tls_verified': True,
                'proxy_enabled': bool(proxy), 'dns_scope': 'proxy-mediated' if proxy else 'local-origin',
                'release_tag': tag}


if __name__ == '__main__':
    print(json.dumps(probe(read_control(sys.stdin.buffer))))
