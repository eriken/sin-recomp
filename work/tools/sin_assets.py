#!/usr/bin/env python3
"""Copy SiN's data archives and movies from the CD, or read one member from an archive."""
import argparse, hashlib, json, struct
from pathlib import Path
from inspect_sin import Disc

class Archive:
    def __init__(self, path):
        self.path = Path(path)
        self.size = self.path.stat().st_size
        self.entries = {}
        with self.path.open('rb') as f:
            head = f.read(12)
            if len(head) != 12: raise ValueError('Truncated header')
            magic, offset, length = struct.unpack('<4sII', head)
            if magic not in (b'SPAK', b'PACK'): raise ValueError('Unknown archive')
            width = 128 if magic == b'SPAK' else 64
            if offset < 12 or not length or length % width or offset + length > self.size:
                raise ValueError('Invalid directory bounds')
            f.seek(offset)
            for _ in range(length // width):
                record = f.read(width)
                name = record[:-8].split(b'\0', 1)[0].decode('ascii')
                off, size = struct.unpack('<II', record[-8:])
                if not name or off + size > self.size: raise ValueError('Invalid member')
                if name in self.entries: raise ValueError('Duplicate member: ' + name)
                self.entries[name] = (off, size)
    def read(self, member):
        offset, size = self.entries[member]
        with self.path.open('rb') as f:
            f.seek(offset); data = f.read(size)
        if len(data) != size: raise ValueError('Truncated member')
        return data

def copy_archives(image, destination):
    disc = Disc(image)
    destination.mkdir(parents=True, exist_ok=True)
    result = []
    for i in range(4):
        name = f'pak{i}.sin'
        off, size = disc.files['setup/data/base/' + name]
        target = destination / name
        digest = hashlib.sha256()
        # Re-running verifies existing archives rather than overwriting them.
        if target.exists():
            with target.open('rb') as f:
                for chunk in iter(lambda: f.read(1024*1024), b''): digest.update(chunk)
            original = hashlib.sha256()
            for pos in range(0, size, 1024*1024):
                original.update(disc.read(off + pos, min(size-pos, 1024*1024)))
            if target.stat().st_size != size or digest.digest() != original.digest():
                raise ValueError('Existing archive differs: ' + str(target))
        else:
            with target.open('xb') as f:
                for pos in range(0, size, 1024*1024):
                    data = disc.read(off + pos, min(size-pos, 1024*1024))
                    digest.update(data); f.write(data)
        archive = Archive(target)
        result.append({'name':name, 'bytes':size, 'members':len(archive.entries), 'sha256':digest.hexdigest()})
    # The movies (Ritual logo, intro, ending) sit beside the archives, outside them.
    movies = destination / 'movies'
    for path, (off, size) in sorted(disc.files.items()):
        if not (path.startswith('setup/data/base/movies/') and path.lower().endswith('.avi')): continue
        movies.mkdir(exist_ok=True)
        target = movies / path.rsplit('/', 1)[1]
        if not target.exists():
            with target.open('xb') as f:
                for pos in range(0, size, 1024*1024):
                    f.write(disc.read(off + pos, min(size-pos, 1024*1024)))
        result.append({'name':'movies/' + target.name, 'bytes':size})
    return result

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    cp = sub.add_parser('copy'); cp.add_argument('image', type=Path); cp.add_argument('destination', type=Path)
    rd = sub.add_parser('read'); rd.add_argument('archive', type=Path); rd.add_argument('member'); rd.add_argument('output', type=Path)
    args = parser.parse_args()
    if args.command == 'copy': print(json.dumps(copy_archives(args.image, args.destination), indent=2))
    else:
        data = Archive(args.archive).read(args.member)
        with args.output.open('xb') as f: f.write(data)
        print(json.dumps({'bytes':len(data), 'sha256':hashlib.sha256(data).hexdigest()}))
