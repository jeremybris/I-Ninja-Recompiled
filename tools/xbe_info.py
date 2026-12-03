#!/usr/bin/env python3
"""Print the header, sections, linked XDK libraries and kernel imports of an Xbox XBE."""
import struct
import sys
import time

ENTRY_KEYS = {"retail": 0xA8FC57AB, "debug": 0x94859D4B}
THUNK_KEYS = {"retail": 0x5B6D40B6, "debug": 0xEFB1F152}


def main(path):
    data = open(path, "rb").read()
    if data[:4] != b"XBEH":
        raise SystemExit("not an XBE")
    u32 = lambda off: struct.unpack_from("<I", data, off)[0]
    base = u32(0x104)
    hdr = lambda va: va - base  # header-area VA -> file offset

    def cstr(va):
        off = hdr(va)
        return data[off : data.index(b"\0", off)].decode("latin-1")

    sections = []
    for i in range(u32(0x11C)):
        off = hdr(u32(0x120)) + i * 56
        flags, va, vsize, raw, rsize, name_va = struct.unpack_from("<6I", data, off)
        sections.append((cstr(name_va), va, vsize, raw, rsize, flags))

    def va2off(va):
        for _n, sva, vsize, raw, rsize, _f in sections:
            if sva <= va < sva + rsize:
                return raw + (va - sva)
        return hdr(va)

    image_end = base + u32(0x10C)
    for kind in ("retail", "debug"):
        entry = u32(0x128) ^ ENTRY_KEYS[kind]
        thunk = u32(0x158) ^ THUNK_KEYS[kind]
        if base <= entry < image_end and base <= thunk < image_end:
            break
    else:
        raise SystemExit("could not decode entry point")

    cert = hdr(u32(0x118))
    title = data[cert + 0xC : cert + 0x5C].decode("utf-16-le").rstrip("\0")
    print(f"title        : {title}")
    print(f"title id     : {u32(cert + 8):08X}   region flags: {u32(cert + 0xA0):08X}   version: {u32(cert + 0xAC):08X}")
    print(f"build        : {kind}, linked {time.strftime('%Y-%m-%d', time.gmtime(u32(0x114)))}")
    print(f"base         : {base:08X}   image size: {u32(0x10C):08X}")
    print(f"entry point  : {entry:08X}")
    print(f"kernel thunks: {thunk:08X}")
    print(f"TLS dir      : {u32(0x12C):08X}")
    for label, off in (("debug path", 0x14C),):
        if u32(off):
            print(f"{label:<13}: {cstr(u32(off))}")

    print("\nsections (name, va, vsize, raw, rawsize, flags):")
    for name, va, vsize, raw, rsize, flags in sections:
        f = "".join(c for bit, c in ((1, "W"), (2, "P"), (4, "X"), (8, "H")) if flags & bit)
        print(f"  {name:<12} {va:08X} {vsize:08X} {raw:08X} {rsize:08X} {f}")

    print("\nXDK libraries:")
    for i in range(u32(0x160)):
        off = hdr(u32(0x164)) + i * 16
        name = data[off : off + 8].rstrip(b"\0").decode()
        major, minor, build, flags = struct.unpack_from("<4H", data, off + 8)
        print(f"  {name:<8} {major}.{minor}.{build}  (qfe {flags & 0x1FFF})")

    ords = []
    off = va2off(thunk)
    while u32(off):
        ords.append(u32(off) & 0x7FFFFFFF)
        off += 4
    print(f"\nkernel imports ({len(ords)} ordinals):")
    print("  " + " ".join(str(o) for o in sorted(ords)))


if __name__ == "__main__":
    main(sys.argv[1])
