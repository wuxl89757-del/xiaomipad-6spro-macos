#!/usr/bin/python3.12
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""BusyBox DHCP hook. Only RAM resolver state and the selected radio's IP routes."""
import ipaddress
import os
from pathlib import Path
import re
import subprocess
import sys


def main():
    env = os.environ
    interface = env.get('interface', '')
    if not re.fullmatch(r'[A-Za-z0-9_.-]{1,15}', interface):
        raise ValueError('invalid interface')
    def ip(*args):
        subprocess.run(['/bin/ip', *args], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if sys.argv[1] == 'deconfig':
        ip('-4', 'addr', 'flush', 'dev', interface)
        ip('link', 'set', interface, 'up')
    elif sys.argv[1] in ('bound', 'renew'):
        address = str(ipaddress.IPv4Address(env['ip']))
        net = ipaddress.IPv4Network('0.0.0.0/' + env.get('subnet', '255.255.255.0'))
        ip('-4', 'addr', 'flush', 'dev', interface)
        ip('addr', 'add', address + '/' + str(net.prefixlen), 'dev', interface)
        routers = env.get('router', '').split()
        if routers:
            ip('route', 'replace', 'default', 'via', str(ipaddress.IPv4Address(routers[0])), 'dev', interface)
        dns = [str(ipaddress.ip_address(x)) for x in env.get('dns', '').split()[:3]]
        Path('/run/resolv.conf').write_text('options timeout:2 attempts:2\n' + ''.join('nameserver ' + x + '\n' for x in dns))


if __name__ == '__main__':
    main()
