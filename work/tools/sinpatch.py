#!/usr/bin/env python3
"""Patches that never quote the code they change.

A sinpatch holds only the port's new lines. Each changed file and each replaced
run of lines in the original is named by its SHA-256 hash, so the patch works
only on the exact pinned original and contains none of its text (no context,
no removed lines), unlike a unified diff.

Format (bytes; one record per line, LF):
    sinpatch 1
    # comment
    file <path> <sha256 of the original> <sha256 of the result> <eol> <final> [<other>]
    @ <line> <count> <hash>
    +<new line>
    ...
<eol> is crlf or lf (the result's line endings), <final> is nl or nonl
(whether the result ends with a line ending), <other> the result's lines
(1-based, comma separated, a-b for runs) that end the other way. A hunk replaces <count> lines of
the original starting at 1-based <line> (with count 0: inserts before it) by
the + lines that follow; <hash> is the first 16 hex digits of the SHA-256 of
the replaced lines joined with LF (without endings), or - when count is 0.
Lines are compared without their endings. Hunks are in original order.

    sinpatch.py make <git dir> <revision>   # the work tree's changes, to stdout
    sinpatch.py apply <dir> <patch>         # all or nothing; checks every hash
    sinpatch.py check <dir> <patch>         # 'original', 'patched' or an error
"""
import difflib
import hashlib
import subprocess
import sys
from pathlib import Path

MAGIC = b'sinpatch 1'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def lines_hash(lines):
    return sha(b'\n'.join(lines))[:16]


def split(data):
    """Lines without endings, the usual ending, whether the data ends with one,
    and the lines (0-based) that end the other way."""
    if not data:
        return [], 'lf', 'nonl', []
    final = 'nl' if data.endswith(b'\n') else 'nonl'
    raw = data.split(b'\n')
    ended = len(raw) - 1   # lines followed by \n
    if final == 'nl':
        raw.pop()
    crlf = [i < ended and r.endswith(b'\r') for i, r in enumerate(raw)]
    lines = [r[:-1] if c else r for r, c in zip(raw, crlf)]
    flags = crlf[:ended]
    eol = 'crlf' if sum(flags) * 2 > len(flags) else 'lf'
    other = [i for i, c in enumerate(flags) if c != (eol == 'crlf')]
    return lines, eol, final, other


def join(lines, eol, final, other=()):
    other = set(other)
    out = []
    for i, line in enumerate(lines):
        if i == len(lines) - 1 and final == 'nonl':
            out.append(line)
        else:
            crlf = (eol == 'crlf') != (i in other)
            out.append(line + (b'\r\n' if crlf else b'\n'))
    return b''.join(out)


def runs(numbers):
    """[0, 1, 2, 5] -> '1-3,6' (1-based)."""
    out, i = [], 0
    while i < len(numbers):
        j = i
        while j + 1 < len(numbers) and numbers[j + 1] == numbers[j] + 1:
            j += 1
        out.append(str(numbers[i] + 1) if i == j else f'{numbers[i] + 1}-{numbers[j] + 1}')
        i = j + 1
    return ','.join(out)


def unruns(text):
    out = []
    for part in filter(None, text.split(',')):
        a, _, b = part.partition('-')
        out.extend(range(int(a) - 1, int(b or a)))
    return out


def make_file(path, before, after):
    a = split(before)[0]
    b, eol, final, other = split(after)
    if join(b, eol, final, other) != after:
        raise ValueError(f'{path}: line endings sinpatch can\'t record')
    head = b'file %s %s %s %s %s' % (path.encode(), sha(before).encode(), sha(after).encode(), eol.encode(), final.encode())
    out = [head + (b' ' + runs(other).encode() if other else b'')]
    matcher = difflib.SequenceMatcher(None, a, b, autojunk=False)
    for op, i1, i2, j1, j2 in matcher.get_opcodes():
        if op == 'equal':
            continue
        h = lines_hash(a[i1:i2]) if i2 > i1 else '-'
        out.append(b'@ %d %d %s' % (i1 + 1, i2 - i1, h.encode()))
        out.extend(b'+' + line for line in b[j1:j2])
    return out


def make(git_dir, revision):
    def git(*args):
        return subprocess.run(['git', *args], cwd=git_dir, check=True, stdout=subprocess.PIPE).stdout
    changed = git('diff', '--name-only', '-z', revision).split(b'\0')
    out = [MAGIC,
           b'# SiN Recomp\'s changes to the pinned SiN 1.10 gameplay source (revision %s).' % revision.encode(),
           b'# Only the new lines are here: the original is identified by SHA-256 hashes, never quoted.',
           b'# Apply with work/tools/sinpatch.py (prepare_sources.py does).']
    for name in sorted(n.decode() for n in changed if n):
        before = git('show', f'{revision}:{name}')
        path = Path(git_dir) / name
        if not path.exists():
            raise ValueError(f'{name}: deleted files are not supported')
        out.extend(make_file(name, before, path.read_bytes()))
    return b'\n'.join(out) + b'\n'


def parse(patch):
    rows = patch.split(b'\n')
    if rows[0] != MAGIC:
        raise ValueError('not a sinpatch')
    files, current, hunk = [], None, None
    for row in rows[1:]:
        if not row or row.startswith(b'#'):   # new lines always start with +
            continue
        if row.startswith(b'file '):
            fields = row[5:].decode().split(' ')
            if len(fields) < 5 or fields[4] not in ('nl', 'nonl'):
                raise ValueError(f'bad sinpatch file line: {row[:80]!r}')
            name, before, after, eol, final = fields[:5]
            other = unruns(fields[5]) if len(fields) > 5 else []
            current = {'name': name, 'before': before, 'after': after, 'eol': eol, 'final': final, 'other': other, 'hunks': []}
            files.append(current)
        elif row.startswith(b'@ '):
            line, count, h = row[2:].decode().split(' ')
            hunk = {'line': int(line), 'count': int(count), 'hash': h, 'new': []}
            current['hunks'].append(hunk)
        elif row.startswith(b'+'):
            hunk['new'].append(row[1:])
        else:
            raise ValueError(f'bad sinpatch line: {row[:40]!r}')
    return files


def apply_file(f, data):
    a = split(data)[0]
    out, pos = [], 0
    for h in f['hunks']:
        start = h['line'] - 1
        if start < pos or start + h['count'] > len(a):
            raise ValueError(f"{f['name']}: hunk at line {h['line']} out of order or past the end")
        old = a[start:start + h['count']]
        if (lines_hash(old) if old else '-') != h['hash']:
            raise ValueError(f"{f['name']}: lines {h['line']}..{h['line'] + h['count'] - 1} aren't the expected original")
        out.extend(a[pos:start])
        out.extend(h['new'])
        pos = start + h['count']
    out.extend(a[pos:])
    result = join(out, f['eol'], f['final'], f['other'])
    if sha(result) != f['after']:
        raise ValueError(f"{f['name']}: the result doesn't match the patch's hash")
    return result


def state(directory, patch):
    """'original', 'patched', or raises naming the first file that is neither."""
    seen = set()
    for f in parse(patch):
        h = sha((Path(directory) / f['name']).read_bytes())
        seen.add('original' if h == f['before'] else 'patched' if h == f['after'] else f['name'])
    if seen <= {'original'}:
        return 'original'
    if seen == {'patched'}:
        return 'patched'
    bad = sorted(s for s in seen if s not in ('original', 'patched'))
    raise ValueError(f"{bad[0] if bad else 'some files'}: neither the original nor the patched file")


def apply(directory, patch):
    files = parse(patch)
    results = []
    for f in files:   # everything checked before anything is written
        path = Path(directory) / f['name']
        data = path.read_bytes()
        if sha(data) != f['before']:
            raise ValueError(f"{f['name']}: not the pinned original")
        results.append((path, apply_file(f, data)))
    for path, data in results:
        path.write_bytes(data)


def main(argv):
    if len(argv) == 3 and argv[0] == 'make':
        sys.stdout.buffer.write(make(argv[1], argv[2]))
    elif len(argv) == 3 and argv[0] == 'apply':
        apply(argv[1], Path(argv[2]).read_bytes())
    elif len(argv) == 3 and argv[0] == 'check':
        print(state(argv[1], Path(argv[2]).read_bytes()))
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
