#!/usr/bin/env python3
"""Compare big-endian RDRAM dumps written by the devtools `dump` command.

Finds values that changed between snapshots in a given way, the usual
"RAM search" workflow for locating game variables:

  # f32 values that grew by 30..60 between a.bin and b.bin
  ram_search.py a.bin b.bin --type f32 --delta 30:60
  # s16 values that never changed across three snapshots
  ram_search.py a.bin b.bin c.bin --type s16 --same
  # s16 values that kept rising, e.g. while holding a button
  ram_search.py a.bin b.bin c.bin --type s16 --monotonic up

Addresses are printed as N64 virtual addresses (0x80000000 + offset).
"""
import argparse
import struct
import sys

TYPES = {
    "u8": ("B", 1), "s8": ("b", 1), "u16": (">H", 2), "s16": (">h", 2),
    "u32": (">I", 4), "s32": (">i", 4), "f32": (">f", 4),
}


def values(blob, fmt, size, start, end):
    unpack = struct.Struct(fmt).unpack_from
    for off in range(start, end - size + 1, size):
        yield off, unpack(blob, off)[0]


def parse_range(text):
    lo, _, hi = text.partition(":")
    return float(lo), float(hi or lo)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dumps", nargs="+", help="dumps in chronological order")
    ap.add_argument("--type", default="f32", choices=TYPES)
    ap.add_argument("--delta", help="last-first must lie in LO:HI")
    ap.add_argument("--same", action="store_true", help="value identical in all dumps")
    ap.add_argument("--changed", action="store_true", help="value differs between first and last")
    ap.add_argument("--monotonic", choices=["up", "down"], help="strictly increasing/decreasing across dumps")
    ap.add_argument("--range", help="every value lies in LO:HI")
    ap.add_argument("--start", default="0x80000000")
    ap.add_argument("--end", default="0x80800000")
    ap.add_argument("--limit", type=int, default=60)
    args = ap.parse_args()

    fmt, size = TYPES[args.type]
    blobs = [open(p, "rb").read() for p in args.dumps]
    start = int(args.start, 0) - 0x80000000
    end = min(int(args.end, 0) - 0x80000000, min(len(b) for b in blobs))
    series = [dict(values(b, fmt, size, start, end)) for b in blobs]

    delta = parse_range(args.delta) if args.delta else None
    vrange = parse_range(args.range) if args.range else None
    hits = []
    for off in series[0]:
        vals = [s[off] for s in series]
        if args.type == "f32" and any(v != v or abs(v) > 1e7 for v in vals):
            continue
        if args.same and any(v != vals[0] for v in vals):
            continue
        if args.changed and vals[-1] == vals[0]:
            continue
        if delta and not (delta[0] <= vals[-1] - vals[0] <= delta[1]):
            continue
        if vrange and not all(vrange[0] <= v <= vrange[1] for v in vals):
            continue
        if args.monotonic == "up" and not all(b > a for a, b in zip(vals, vals[1:])):
            continue
        if args.monotonic == "down" and not all(b < a for a, b in zip(vals, vals[1:])):
            continue
        hits.append((off, vals))
    print(f"{len(hits)} matches")
    for off, vals in hits[: args.limit]:
        shown = " ".join(f"{v:.3f}" if isinstance(v, float) else str(v) for v in vals)
        print(f"0x{0x80000000 + off:08X}: {shown}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
