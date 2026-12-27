#!/usr/bin/python3.12
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Fixed HTTPS probe child. The parent enforces a 12-second total process deadline."""
import json
from pathlib import Path
import ssl
import urllib.request

URL = 'https://example.com/'
CAFILE = '/etc/ssl/certs/ca-certificates.crt'
DESTINATION = Path('/run/sheng-diag/probe.bin')


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        raise RuntimeError('probe-redirect-refused')


def probe():
    context = ssl.create_default_context(cafile=CAFILE)
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect(),
                                        urllib.request.HTTPSHandler(context=context))
    # DNS resolution happens inside this child, within the parent's total deadline.
    with opener.open(URL, timeout=10) as response:
        if response.geturl() != URL:
            raise RuntimeError('probe-url-changed')
        body = response.read(65537)
        if len(body) > 65536:
            raise RuntimeError('https-size-limit')
        DESTINATION.write_bytes(body)
        return {'https_status': response.status, 'bytes': len(body), 'tls_verified': True}


if __name__ == '__main__':
    print(json.dumps(probe()))
