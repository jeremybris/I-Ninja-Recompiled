#!/usr/bin/env python3
"""Minimal XDVDFS (Xbox disc image) lister/extractor.

Usage:
  xiso.py list    <image.iso>
  xiso.py extract <image.iso> <outdir> [glob ...]   (globs match the in-image path, case-insensitive)

Handles both bare XISO images (filesystem at offset 0) and full redump-style
images (game partition at 0x18300000 for Xbox, plus the common XGD offsets).
"""
import fnmatch
import os
import struct
import sys

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"
PARTITION_OFFSETS = (0, 0x18300000, 0x0FD90000, 0x02080000)


def find_partition(f):
    for base in PARTITION_OFFSETS:
        f.seek(base + 32 * SECTOR)
        if f.read(20) == MAGIC:
            return base
    raise SystemExit("not an Xbox disc image (XDVDFS magic not found)")


def walk(f, base, dir_sector, dir_size, prefix=""):
    """Yield (path, is_dir, sector, size) for every entry under a directory."""
    if dir_size == 0:
        return
    f.seek(base + dir_sector * SECTOR)
    table = f.read(dir_size)
    stack = [0]
    seen = set()
    while stack:
        off = stack.pop()
        if off in seen or off + 14 > len(table):
            continue
        seen.add(off)
        left, right, sector, size, attr, nlen = struct.unpack_from("<HHIIBB", table, off)
        if left == 0xFFFF and right == 0xFFFF and sector == 0xFFFFFFFF:
            continue  # padding
        name = table[off + 14 : off + 14 + nlen].decode("latin-1")
        path = prefix + name
        is_dir = bool(attr & 0x10)
        yield path, is_dir, sector, size
        if is_dir:
            yield from walk(f, base, sector, size, path + "/")
        if left and left != 0xFFFF:
            stack.append(left * 4)
        if right and right != 0xFFFF:
            stack.append(right * 4)


def entries(f):
    base = find_partition(f)
    f.seek(base + 32 * SECTOR + 20)
    root_sector, root_size = struct.unpack("<II", f.read(8))
    return base, sorted(walk(f, base, root_sector, root_size), key=lambda e: e[0].lower())


def main(argv):
    if len(argv) < 3 or argv[1] not in ("list", "extract"):
        raise SystemExit(__doc__)
    with open(argv[2], "rb") as f:
        base, ents = entries(f)
        if argv[1] == "list":
            total = 0
            for path, is_dir, _sector, size in ents:
                if is_dir:
                    print(f"{'<DIR>':>12}  {path}/")
                else:
                    total += size
                    print(f"{size:>12}  {path}")
            print(f"-- {sum(1 for e in ents if not e[1])} files, {total} bytes, partition at 0x{base:X}")
            return
        if len(argv) < 4:
            raise SystemExit(__doc__)
        outdir = argv[3]
        globs = [g.lower() for g in argv[4:]]
        count = 0
        for path, is_dir, sector, size in ents:
            dest = os.path.join(outdir, *path.split("/"))
            if is_dir:
                if not globs:
                    os.makedirs(dest, exist_ok=True)
                continue
            if globs and not any(fnmatch.fnmatch(path.lower(), g) for g in globs):
                continue
            os.makedirs(os.path.dirname(dest) or ".", exist_ok=True)
            f.seek(base + sector * SECTOR)
            remaining = size
            with open(dest, "wb") as out:
                while remaining:
                    chunk = f.read(min(remaining, 1 << 20))
                    if not chunk:
                        raise SystemExit(f"short read in {path}")
                    out.write(chunk)
                    remaining -= len(chunk)
            count += 1
        print(f"extracted {count} files to {outdir}")


if __name__ == "__main__":
    main(sys.argv)
