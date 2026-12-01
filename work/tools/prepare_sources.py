#!/usr/bin/env python3
"""Fetch pinned upstream code and apply port patches without replacing local edits."""
import argparse
import subprocess
from pathlib import Path

import sinpatch

ROOT = Path(__file__).resolve().parents[2]
SOURCES = {
    'gameplay': ('sin-game', 'https://github.com/jimdose/SiN_110_Source.git',
                 '51f633c0b4971201e320e6452db643f2ed829419', 'SiN-gameplay-macos.sinpatch'),
}

def run(*args, cwd=None, capture=False):
    return subprocess.run(args, cwd=cwd, check=True,
                          stdout=subprocess.PIPE if capture else None).stdout

def prepare(kind):
    folder, url, revision, patch_name = SOURCES[kind]
    target = ROOT / 'work/source' / folder
    patch = ROOT / 'patches' / patch_name
    if not target.exists():
        target.parent.mkdir(parents=True, exist_ok=True)
        run('git', 'clone', '--no-checkout', url, str(target))
        run('git', 'checkout', '--detach', revision, cwd=target)
    if not (target / '.git').exists():
        raise RuntimeError(f'{target} is not an upstream Git checkout')
    head = run('git', 'rev-parse', 'HEAD', cwd=target, capture=True).decode().strip()
    if head != revision:
        raise RuntimeError(f'{target}: expected {revision}, found {head}; no files changed')
    # The patch (work/tools/sinpatch.py) holds only the port's new lines and names
    # the original by hashes; it checks every file before writing any.
    data = patch.read_bytes()
    patched = {f['name'] for f in sinpatch.parse(data)}
    changed = set(run('git', 'diff', '--name-only', revision, cwd=target, capture=True).decode().split())
    if changed - patched:
        raise RuntimeError(f'{target}: unexpected local changes in {sorted(changed - patched)}; no files changed')
    try:
        state = sinpatch.state(target, data)
    except ValueError as e:
        raise RuntimeError(f'{target}: unexpected local changes ({e}); no files changed')
    if state == 'patched':
        print(f'{kind}: pinned source and patch already prepared')
    else:
        sinpatch.apply(target, data)
        assert sinpatch.state(target, data) == 'patched'
        print(f'{kind}: pinned source patched successfully')

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--only', choices=['gameplay', 'all'], default='gameplay')
    args = parser.parse_args()
    for kind in SOURCES if args.only == 'all' else [args.only]:
        prepare(kind)
