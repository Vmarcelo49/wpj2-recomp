#!/usr/bin/env python3
"""Print a region of one or more big-endian RDRAM dumps side by side.

  ram_view.py a.bin b.bin --addr 0x803655A0 --count 16 --type f32
"""
import argparse
import struct

TYPES = {"u8": ("B", 1), "s8": ("b", 1), "u16": (">H", 2), "s16": (">h", 2),
         "u32": (">I", 4), "s32": (">i", 4), "f32": (">f", 4), "x32": (">I", 4)}

ap = argparse.ArgumentParser()
ap.add_argument("dumps", nargs="+")
ap.add_argument("--addr", required=True)
ap.add_argument("--count", type=int, default=16)
ap.add_argument("--type", default="f32", choices=TYPES)
args = ap.parse_args()
fmt, size = TYPES[args.type]
blobs = [open(p, "rb").read() for p in args.dumps]
base = int(args.addr, 0)
for i in range(args.count):
    a = base + i * size
    off = a - 0x80000000
    vals = [struct.unpack_from(fmt, b, off)[0] for b in blobs]
    if args.type == "f32":
        cells = [f"{v:12.3f}" for v in vals]
    elif args.type == "x32":
        cells = [f"  0x{v:08X}" for v in vals]
    else:
        cells = [f"{v:12d}" for v in vals]
    print(f"0x{a:08X} +0x{a - base:03X}: " + " ".join(cells))
