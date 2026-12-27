#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the real native LVGL keyboard via pointer taps, never direct text injection."""
import argparse
import json
from pathlib import Path
import subprocess
import struct
import zlib


def verify_keyboard_geometry(actions):
    geometries = [item['test_geometry'] for item in actions if 'test_geometry' in item]
    expected = {'viewport': [3048, 2032], 'keyboard': [180, 1552, 2867, 1961]}
    if geometries != [expected]:
        raise ValueError('native headless keyboard geometry mismatch: ' + repr(geometries)[-512:])
    return geometries[0]


def ppm_to_png(source, destination):
    """Lossless conversion of our fixed P6 framebuffer dump, using host stdlib only."""
    with source.open('rb') as stream:
        if stream.readline() != b'P6\n':
            raise ValueError('unexpected screenshot format')
        width, height = map(int, stream.readline().split())
        if (width, height) != (3048, 2032) or stream.readline() != b'255\n':
            raise ValueError('unexpected screenshot geometry/depth')
        pixels = stream.read()
    stride = width * 3
    if len(pixels) != stride * height:
        raise ValueError('truncated screenshot')
    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body) & 0xffffffff)
    rows = b''.join(b'\0' + pixels[y * stride:(y + 1) * stride] for y in range(height))
    destination.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
                            chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))
    source.unlink()


def check(binary, font, directory):
    messages = []
    def tap(label):
        messages.append({'tap': label})
    def keys(text):
        for character in text:
            tap('key:' + character)
    messages.append({'fixture': True})
    messages.append({'ui': {'proxy_text': ''}})
    tap('field:ssid')
    keys('ab')
    tap('field:password')
    keys('pass')
    tap('key:1#')
    keys('1234')
    messages.append({'shot': str(directory / 'ui-test-password.ppm')})
    tap('field:proxy')
    tap('key:abc')
    keys('http:')
    tap('key:1#')
    keys('//')
    tap('key:abc')
    keys('proxy.example:')
    tap('key:1#')
    keys('8081')
    tap('key:BACKSPACE')
    keys('0')
    messages.append({'shot': str(directory / 'ui-test-proxy.ppm')})
    # Switching back to password must edit only the masked password field.
    tap('field:password')
    keys('5')
    tap('退格 / Backspace')
    messages.append({'inspect_inputs': True})
    # Ordinary status/error updates must retain the user's proxy draft.
    messages.append({'status': {'memory_kib': 15000000, 'cpus_online': 8}})
    messages.append({'ok': False, 'error': 'FixtureError'})
    messages.append({'ui': {'proxy_text': 'stale.example:1'}})
    tap('连接 / Join')
    tap('DNS + HTTPS 测试 / Probe')
    tap('field:proxy')
    tap('清空 / Clear')
    tap('DNS + HTTPS 测试 / Probe')
    messages.append({'inspect_inputs': True})
    messages.append({'ok': False, 'error': 'FixtureError'})
    messages.append({'shot': str(directory / 'ui-test-empty.ppm')})
    def execute(lines):
        try:
            completed = subprocess.run([str(binary), '--headless', '--lang', 'zh', '--font', str(font)],
                                       input=''.join(json.dumps(line, ensure_ascii=False) + '\n' for line in lines),
                                       capture_output=True, text=True, timeout=45, check=True)
        except subprocess.CalledProcessError as exc:
            # This host-only runner sends public synthetic fixtures. Keep failure
            # evidence visible without dumping unbounded child output into CI.
            raise RuntimeError(
                'native LVGL fixture child exited %s\nstdout tail (4096 chars):\n%s\n'
                'stderr tail (4096 chars):\n%s' %
                (exc.returncode, (exc.stdout or '')[-4096:], (exc.stderr or '')[-4096:])) from exc
        return [json.loads(line) for line in completed.stdout.splitlines()]
    geometry_actions = execute([{'fixture': True}, {'inspect_geometry': True}])
    geometry = verify_keyboard_geometry(geometry_actions)
    print('Native headless keyboard geometry: ' + json.dumps(geometry), flush=True)
    actions = execute(messages)
    inputs = [item['test_inputs'] for item in actions if 'test_inputs' in item]
    expected_proxy = 'http://proxy.example:8080'
    expected_inputs = {'ssid': 'ab', 'password': 'pass1234', 'proxy': expected_proxy, 'password_masked': True}
    if not inputs or inputs[0] != expected_inputs:
        raise ValueError('real touch keyboard focus/edit/password/proxy check failed')
    if {'op': 'join', 'ssid': 'ab', 'password': 'pass1234', 'proxy': expected_proxy} not in actions:
        raise ValueError('keyboard values did not reach local join protocol')
    if {'op': 'probe', 'proxy': expected_proxy} not in actions or {'op': 'probe', 'proxy': ''} not in actions:
        raise ValueError('proxy retained/cleared values did not reach probe protocol')
    if inputs[-1] != {'ssid': 'ab', 'password': '', 'proxy': '', 'password_masked': True}:
        raise ValueError('clear or join-password-erasure check failed')
    if {'op': 'ui_proxy', 'value': ''} not in actions:
        raise ValueError('cleared proxy draft was not sent to RAM owner')
    # A new real GUI process receives its RAM draft only at startup.
    restarted = execute([{'ui': {'proxy_text': expected_proxy}},
                         {'tap': 'DNS + HTTPS 测试 / Probe'}, {'inspect_inputs': True}])
    if {'op': 'probe', 'proxy': expected_proxy} not in restarted:
        raise ValueError('proxy did not restore across GUI process restart')
    for name in ('password', 'proxy', 'empty'):
        ppm_to_png(directory / ('ui-test-' + name + '.ppm'), directory / ('ui-test-' + name + '.png'))
    (directory / 'ui-test-fixtures.json').write_text(json.dumps({
        'synthetic_only': True, 'width': 3048, 'height': 2032,
        'notice': 'Public CI fixtures only; no runtime credentials or device identifiers.',
        'fixtures': [{'file': 'ui-test-password.png', 'focus': 'password', 'password_masked': True, 'proxy_blank': True},
                     {'file': 'ui-test-proxy.png', 'focus': 'proxy', 'endpoint': expected_proxy},
                     {'file': 'ui-test-empty.png', 'focus': 'proxy', 'proxy_blank': True, 'error': 'synthetic generic error'}]
    }, indent=2) + '\n', encoding='utf-8')
    return geometry_actions + actions + restarted


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('font', type=Path)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    result = check(args.binary, args.font, args.log.parent.resolve())
    args.log.write_text(''.join(json.dumps(item, ensure_ascii=False) + '\n' for item in result), encoding='utf-8')
    print('Native LVGL touch-keyboard focus, typing, editing, masking, clear and proxy restore passed.')
