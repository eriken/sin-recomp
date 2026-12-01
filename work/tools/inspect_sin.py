#!/usr/bin/env python3
"""Read a MODE1/2352 SiN CD without mounting, executing, or extracting it."""
import argparse, collections, json, re, struct
from pathlib import Path

class Disc:
    def __init__(self, path):
        self.f = open(path, 'rb')
        pvd = self.read(16 * 2048, 2048)
        if pvd[:7] != b'\x01CD001\x01':
            raise ValueError('Expected ISO9660 in MODE1/2352 sectors')
        self.files = {}
        self.walk(pvd[156:190])
    def read(self, offset, size):
        out = bytearray()
        while size:
            sector, inside = divmod(offset, 2048)
            n = min(size, 2048 - inside)
            self.f.seek(sector * 2352 + 16 + inside)
            data = self.f.read(n)
            if len(data) != n: raise ValueError('Truncated disc')
            out.extend(data); offset += n; size -= n
        return bytes(out)
    def walk(self, rec, prefix=''):
        extent, size = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0]
        data = self.read(extent * 2048, size)
        pos = 0
        while pos < len(data):
            n = data[pos]
            if n == 0: pos = (pos // 2048 + 1) * 2048; continue
            r = data[pos:pos+n]; pos += n
            if len(r) < 34: raise ValueError('Invalid ISO directory record')
            name = r[33:33+r[32]].decode('ascii').split(';')[0]
            if name in ('\0', '\1'): continue
            path = prefix + name
            if r[25] & 2: self.walk(r, path + '/')
            else: self.files[path] = (struct.unpack_from('<I', r, 2)[0] * 2048, struct.unpack_from('<I', r, 10)[0])

def imports(path):
    text = Path(path).read_text(errors='replace')
    text = re.sub(r'/\*.*?\*/|//[^\n]*', '', text, flags=re.S)
    end = text.index('} game_import_t;')
    start = text.rfind('typedef struct', 0, end)
    return re.findall(r'\(\s*\*\s*(\w+)\s*\)', text[start:end])

def inspect(image, sin, engine):
    disc = Disc(image)
    result = {'image': str(image), 'archives': [], 'executables': []}
    for path, (base, size) in sorted(disc.files.items()):
        if not path.startswith('setup/data/'): continue
        if path.endswith(('.exe', '.dll')):
            result['executables'].append({'path': path, 'size': size})
        if not path.endswith('.sin'): continue
        magic, offset, length = struct.unpack('<4sII', disc.read(base, 12))
        if magic not in (b'SPAK', b'PACK'): raise ValueError(f'Unknown archive: {magic!r}')
        record_size = 128 if magic == b'SPAK' else 64
        if length % record_size or offset + length > size: raise ValueError('Invalid archive directory')
        directory = disc.read(base + offset, length)
        entries = []; types = collections.Counter(); maps = []; models = []
        for i in range(0, length, record_size):
            rec = directory[i:i+record_size]
            name = rec[:-8].split(b'\0', 1)[0].decode('ascii')
            off, count = struct.unpack('<II', rec[-8:])
            if off + count > size: raise ValueError('Invalid archive entry')
            types[Path(name).suffix.lower()] += 1
            entries.append({'name': name, 'offset': off, 'size': count})
            if name.lower().endswith('.bsp'):
                head = disc.read(base + off, min(count, 8))
                maps.append({'name': name, 'magic': head[:4].decode('ascii', 'replace'), 'version': struct.unpack('<I', head[4:8])[0]})
            elif name.lower().endswith(('.sam', '.sbm', '.md2', '.def')) and len(models) < 8:
                models.append({'name': name, 'header_hex': disc.read(base + off, min(count, 16)).hex()})
        result['archives'].append({'path': path, 'magic': magic.decode(), 'entry_size': record_size, 'entry_count': len(entries), 'extensions': dict(types.most_common()), 'maps': maps, 'model_samples': models})
    s = imports(sin / 'game.h'); q = imports(engine / 'src/game/header/game.h')
    result['api'] = {'sin_callback_count': len(s), 'quake_callback_count': len(q), 'sin_only_names': sorted(set(s)-set(q)), 'shared_names': sorted(set(s)&set(q)), 'note': 'Name comparison only; shared callbacks may have incompatible signatures or behavior.'}
    return result

if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('image', type=Path)
    ap.add_argument('--sin', type=Path, default=Path('work/source/sin-game'))
    ap.add_argument('--engine', type=Path, default=Path('work/source/yquake2'))
    args = ap.parse_args()
    print(json.dumps(inspect(args.image, args.sin, args.engine), indent=2))
