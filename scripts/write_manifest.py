#!/usr/bin/env python3
"""Record build provenance and artifact digests. SPDX-License-Identifier: BSD-2-Clause"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tomllib


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--root', required=True, type=Path)
    parser.add_argument('--build', required=True, type=Path)
    args = parser.parse_args()
    dist = args.root / 'dist'
    lock = json.loads((args.root / 'source-lock.json').read_text())
    report = json.loads((args.build / 'boot.json').read_text())
    report.update(profile='sheng-16gb-picker-preview-only', firmware_only=True,
                  dual_boot_supported=False, hardware_tested=False,
                  sources=lock, staging=json.loads((args.build / 'staging.json').read_text()),
                  source_revision=subprocess.check_output(['git', '-C', str(args.root), 'rev-parse', 'HEAD'], text=True).strip(),
                  source_date_epoch=1798243200,
                  tools={}, licenses={})
    touch_origin = args.root / 'preview/touch/ORIGIN.toml'
    if 'touch_driver' in lock:
        report['touch_driver_origin'] = tomllib.loads(touch_origin.read_text(encoding='utf-8'))
        report['touch_hardware_tested'] = False
        report['networking_in_firmware'] = False
    if 'touch_dma' in lock:
        report['touch_dma_origin'] = tomllib.loads((args.root / lock['touch_dma']['import_manifest']).read_text(encoding='utf-8'))
    notices = [args.root / 'LICENSE', args.root / 'preview/LICENSE']
    notices += sorted((args.root / 'LICENSES').glob('*'))
    notices += sorted((args.root / 'preview/LICENSES').glob('*'))
    notices += [args.root / 'preview/touch/upstream/LICENSE', args.root / 'preview/touch/upstream/NOTICE',
                args.root / 'preview/touch/target/LICENSE', args.root / 'preview/touch/dma-source/LICENSE']
    for name in lock['mu_gitlinks']:
        source = args.build / 'uefi-sheng' / name
        notices += sorted(source.glob('License*')) + sorted(source.glob('LICENSE*'))
    for path in notices:
        if path.is_file():
            try:
                label = path.relative_to(args.root).as_posix()
            except ValueError:
                label = path.relative_to(args.build).as_posix()
            report['licenses'][label] = path.read_text(encoding='utf-8')
    for name, command in [('python', ['python3', '--version']), ('clang', ['clang', '--version']),
                          ('lld', ['lld-link', '--version']), ('dtc', ['dtc', '--version'])]:
        report['tools'][name] = subprocess.check_output(command, text=True, stderr=subprocess.STDOUT).strip()
    (dist / 'manifest.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    files = sorted(p for p in dist.rglob('*') if p.is_file() and p.name != 'SHA256SUMS')
    checksums = ''.join(hashlib.sha256(p.read_bytes()).hexdigest() + '  ' + p.relative_to(dist).as_posix() + '\n' for p in files)
    (dist / 'SHA256SUMS').write_text(checksums, encoding='utf-8')
    print('manifest and SHA256SUMS written for', len(files), 'artifacts and logs')


if __name__ == '__main__':
    main()
