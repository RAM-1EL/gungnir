#!/usr/bin/env python3
"""Extract Xbox 360 disc images (XDVDFS) into one folder, as fnxf_xiii's README asks:
disc 1 first, then each later disc without overwriting a file that is already there.

usage: python3 -I xiso_extract.py <out_dir> disc1.iso [disc2.iso ...]
Reads the images only; writes only under out_dir.
"""
import os
import struct
import sys

MAGIC = b'MICROSOFT*XBOX*MEDIA'
OFFSETS = [0, 0xFD90000, 0x2080000, 0x18300000]  # plain, XGD2, XGD3, XGD1
SECTOR = 2048
CHUNK = 8 << 20


def find_base(f):
    for off in OFFSETS:
        f.seek(off + 0x10000)
        if f.read(20) == MAGIC:
            return off
    raise SystemExit('no XDVDFS volume found')


def read_dir(f, base, sec, size):
    """Entries of a directory: [(name, sector, size, is_dir)]."""
    if size == 0:
        return []
    f.seek(base + sec * SECTOR)
    tree = f.read(size)
    out = []
    stack = [0]
    seen = set()
    while stack:
        o = stack.pop()
        if o in seen or o * 4 + 14 > len(tree):
            continue
        seen.add(o)
        l, r, s, z, attr, nl = struct.unpack_from('<HHIIBB', tree, o * 4)
        if l == 0xFFFF:
            continue
        name = tree[o * 4 + 14:o * 4 + 14 + nl].decode('latin-1')
        out.append((name, s, z, bool(attr & 0x10)))
        if l:
            stack.append(l)
        if r:
            stack.append(r)
    return out


def extract(path, root, stats):
    with open(path, 'rb') as f:
        base = find_base(f)
        f.seek(base + 0x10000 + 20)
        rsec, rsize = struct.unpack('<II', f.read(8))
        todo = [(rsec, rsize, root)]
        while todo:
            sec, size, dst_dir = todo.pop()
            for name, s, z, is_dir in read_dir(f, base, sec, size):
                if name in ('.', '..') or '/' in name or '\\' in name:
                    continue
                dst = os.path.join(dst_dir, name)
                if not os.path.realpath(dst).startswith(root + os.sep):
                    raise SystemExit(f'unsafe name {name!r}')
                if is_dir:
                    os.makedirs(dst, exist_ok=True)
                    todo.append((s, z, dst))
                    continue
                if os.path.exists(dst):
                    stats['skipped'] += 1
                    continue
                tmp = dst + '.part'
                f.seek(base + s * SECTOR)
                left = z
                with open(tmp, 'wb') as o:
                    while left:
                        b = f.read(min(CHUNK, left))
                        if not b:
                            raise SystemExit(f'short read in {path}: {name}')
                        o.write(b)
                        left -= len(b)
                os.replace(tmp, dst)
                stats['files'] += 1
                stats['bytes'] += z
        print(f'{os.path.basename(path)}: {stats}', flush=True)


def main():
    root = os.path.realpath(sys.argv[1])
    os.makedirs(root, exist_ok=True)
    stats = {'files': 0, 'bytes': 0, 'skipped': 0}
    for iso in sys.argv[2:]:
        extract(iso, root, stats)


if __name__ == '__main__':
    main()
