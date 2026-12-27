#!/usr/bin/env python3
"""Materialize only pinned Mu DEC metadata dependencies; add no firmware module.
SPDX-License-Identifier: BSD-2-Clause-Patent
"""
import argparse
import json
from pathlib import Path, PurePosixPath
import subprocess


def initialize(mu, lock, git_options=()):
    def git(*args):
        return subprocess.check_output(['git', *git_options, '-C', str(mu), *args], text=True).strip()

    if git('rev-parse', 'HEAD') != lock['sources']['mu_gitlinks']['Mu_Basecore']:
        raise ValueError('Mu source gitlink differs')
    if git('diff', 'HEAD', '--', '.gitmodules'):
        raise ValueError('Mu dependency URL metadata differs from pinned source')
    dependencies = lock['mu_metadata_gitlinks']
    for path, pin in dependencies.items():
        if PurePosixPath(path).is_absolute() or '..' in PurePosixPath(path).parts:
            raise ValueError('metadata gitlink path escapes Mu')
        entry = git('ls-tree', 'HEAD', '--', path).split()
        if entry != ['160000', 'commit', pin['commit'], path]:
            raise ValueError('metadata gitlink differs: ' + path)
        if git('config', '--file', '.gitmodules', '--get', 'submodule.' + path + '.url') != pin['url']:
            raise ValueError('metadata dependency URL differs: ' + path)
    # Validate every request before changing selected submodule configuration.
    for path, pin in dependencies.items():
        git('submodule', 'sync', '--', path)
        git('submodule', 'update', '--init', '--depth=1', '--', path)
        actual = subprocess.check_output(['git', '-C', str(mu / path), 'rev-parse', 'HEAD'], text=True).strip()
        if actual != pin['commit'] or not (mu / path / pin['include']).is_dir():
            raise ValueError('metadata dependency checkout/include differs: ' + path)
        print('Pinned metadata include ready: ' + path + '@' + actual)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mu', type=Path, required=True)
    parser.add_argument('--lock', type=Path, required=True)
    args = parser.parse_args()
    initialize(args.mu.resolve(), json.loads(args.lock.read_text(encoding='utf-8')))
