# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Strict optional HTTP host:port configuration. No credentials, paths or SOCKS."""
import ipaddress
import re

MAX_PROXY_TEXT = 320


class InvalidProxy(ValueError):
    def __init__(self):
        super().__init__('invalid-proxy')


def normalize_proxy(value):
    if not isinstance(value, str) or len(value) > MAX_PROXY_TEXT:
        raise InvalidProxy()
    if value == '':
        return ''
    if not value.isascii() or any(ord(c) <= 32 or ord(c) == 127 for c in value):
        raise InvalidProxy()
    endpoint = value[7:] if value[:7].lower() == 'http://' else value
    if any(c in endpoint for c in '/\\?#@'):
        raise InvalidProxy()
    try:
        if endpoint.startswith('['):
            match = re.fullmatch(r'\[([0-9a-fA-F:.]+)\]:([0-9]{1,5})', endpoint)
            if not match:
                raise ValueError
            host = '[' + str(ipaddress.IPv6Address(match[1])) + ']'
            port_text = match[2]
        else:
            if endpoint.count(':') != 1:
                raise ValueError
            host, port_text = endpoint.split(':')
            if not re.fullmatch(r'[0-9]{1,5}', port_text):
                raise ValueError
            if re.fullmatch(r'[0-9.]+', host):
                host = str(ipaddress.IPv4Address(host))
            else:
                if not 1 <= len(host) <= 253 or host.endswith('..'):
                    raise ValueError
                labels = host.rstrip('.').split('.')
                if any(not re.fullmatch(r'[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?', label)
                       for label in labels):
                    raise ValueError
                host = host.lower()
        port = int(port_text)
        if not 1 <= port <= 65535:
            raise ValueError
    except ValueError:
        raise InvalidProxy() from None
    return 'http://' + host + ':' + str(port)
