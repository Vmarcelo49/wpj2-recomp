#!/usr/bin/env python3
"""Decode a display list captured with the devtools `gfxdump` command.

Wonder Project J2 draws with the original Fast3D (F3D) microcode. The capture
is a big-endian RDRAM image (BASE_n.bin) plus BASE_n.txt with the list range.

  gbi_dump.py dev/house_0.bin                  # every command, nested lists
  gbi_dump.py dev/house_0.bin --summary        # opcode counts, rects, scissors
  gbi_dump.py dev/house_0.bin --rects          # texture/fill rectangles only

Coordinates of rectangles and scissors are printed in screen pixels (the
RDP's 10.2 fixed point divided by 4).
"""
import argparse
import collections
import pathlib
import struct

OPS = {
    0x00: "SPNOOP", 0x01: "MTX", 0x03: "MOVEMEM", 0x04: "VTX", 0x06: "DL",
    0x09: "SPRITE2D_BASE",
    0xB1: "TRI4?", 0xB2: "RDPHALF_CONT", 0xB3: "RDPHALF_2", 0xB4: "RDPHALF_1",
    0xB5: "LINE3D", 0xB6: "CLEARGEOMETRYMODE", 0xB7: "SETGEOMETRYMODE",
    0xB8: "ENDDL", 0xB9: "SETOTHERMODE_L", 0xBA: "SETOTHERMODE_H",
    0xBB: "TEXTURE", 0xBC: "MOVEWORD", 0xBD: "POPMTX", 0xBE: "CULLDL",
    0xBF: "TRI1",
    0xC0: "NOOP", 0xE4: "TEXRECT", 0xE5: "TEXRECTFLIP", 0xE6: "RDPLOADSYNC",
    0xE7: "RDPPIPESYNC", 0xE8: "RDPTILESYNC", 0xE9: "RDPFULLSYNC",
    0xEA: "SETKEYGB", 0xEB: "SETKEYR", 0xEC: "SETCONVERT", 0xED: "SETSCISSOR",
    0xEE: "SETPRIMDEPTH", 0xEF: "RDPSETOTHERMODE", 0xF0: "LOADTLUT",
    0xF2: "SETTILESIZE", 0xF3: "LOADBLOCK", 0xF4: "LOADTILE", 0xF5: "SETTILE",
    0xF6: "FILLRECT", 0xF7: "SETFILLCOLOR", 0xF8: "SETFOGCOLOR",
    0xF9: "SETBLENDCOLOR", 0xFA: "SETPRIMCOLOR", 0xFB: "SETENVCOLOR",
    0xFC: "SETCOMBINE", 0xFD: "SETTIMG", 0xFE: "SETZIMG", 0xFF: "SETCIMG",
}
FORMATS = ["RGBA", "YUV", "CI", "IA", "I", "?5", "?6", "?7"]
SIZES = ["4b", "8b", "16b", "32b"]
MOVEMEM = {0x80: "VIEWPORT", 0x82: "LOOKATY", 0x84: "LOOKATX", 0x86: "L0",
           0x88: "L1", 0x8A: "L2", 0x8C: "L3", 0x8E: "L4", 0x90: "L5",
           0x92: "L6", 0x94: "L7", 0x96: "TXTATT", 0x98: "MATRIX_1",
           0x9A: "MATRIX_2", 0x9C: "MATRIX_3", 0x9E: "MATRIX_4"}


class Decoder:
    def __init__(self, ram, mode):
        self.ram = ram
        self.mode = mode
        self.segments = [0] * 16
        self.counts = collections.Counter()
        self.rects = []
        self.scissors = []
        self.timg = None
        self.tiles = {}
        self.viewports = []
        self.matrices = []
        self.vertex_loads = []
        self.half = []

    def phys(self, segaddr):
        seg = (segaddr >> 24) & 0x0F
        if segaddr & 0x80000000:
            return segaddr & 0x00FFFFFF
        return (self.segments[seg] + (segaddr & 0x00FFFFFF)) & 0x00FFFFFF

    def word(self, addr):
        return struct.unpack_from(">I", self.ram, addr)[0]

    def out(self, depth, text):
        if self.mode == "all":
            print("  " * depth + text)

    def run(self, addr, depth=0):
        pc = addr
        steps = 0
        while 0 <= pc < len(self.ram) - 8 and steps < 200000:
            steps += 1
            w0, w1 = struct.unpack_from(">II", self.ram, pc)
            op = w0 >> 24
            name = OPS.get(op, f"OP_{op:02X}")
            self.counts[name] += 1
            here = pc
            pc += 8
            text = self.describe(op, name, w0, w1, depth)
            self.out(depth, f"{0x80000000 + here:08X}: {w0:08X} {w1:08X}  {text}")
            if op == 0x06:  # G_DL
                target = self.phys(w1)
                if (w0 >> 16) & 0xFF == 1:
                    pc = target
                    continue
                if depth < 16:
                    self.run(target, depth + 1)
            elif op == 0xB8:  # G_ENDDL
                return
        return

    def describe(self, op, name, w0, w1, depth):
        if op == 0xBC:  # MOVEWORD
            index = w0 & 0xFF
            offset = (w0 >> 8) & 0xFFFF
            if index == 0x06:
                seg = offset // 4
                self.segments[seg] = w1 & 0x00FFFFFF
                return f"MOVEWORD SEGMENT {seg} = 0x{w1:08X}"
            return f"MOVEWORD index=0x{index:02X} offset=0x{offset:X} data=0x{w1:08X}"
        if op == 0x01:
            params = (w0 >> 16) & 0xFF
            kind = "PROJECTION" if params & 1 else "MODELVIEW"
            load = "LOAD" if params & 2 else "MUL"
            push = " PUSH" if params & 4 else ""
            m = self.matrix(self.phys(w1))
            self.matrices.append((kind, load, m))
            rows = " | ".join(" ".join(f"{v:9.3f}" for v in row) for row in m)
            return f"MTX {kind} {load}{push} @0x{self.phys(w1):06X} [{rows}]"
        if op == 0x03:
            index = (w0 >> 16) & 0xFF
            length = w0 & 0xFFFF
            what = MOVEMEM.get(index, f"0x{index:02X}")
            extra = ""
            if index == 0x80:
                a = self.phys(w1)
                vs = struct.unpack_from(">4h", self.ram, a)
                vt = struct.unpack_from(">4h", self.ram, a + 8)
                vp = (vs[0] / 4, vs[1] / 4, vt[0] / 4, vt[1] / 4)
                self.viewports.append(vp)
                extra = f" scale=({vp[0]},{vp[1]}) trans=({vp[2]},{vp[3]})"
            return f"MOVEMEM {what} len={length} @0x{self.phys(w1):06X}{extra}"
        if op == 0x04:
            n = ((w0 >> 20) & 0xF) + 1
            v0 = (w0 >> 16) & 0xF
            a = self.phys(w1)
            verts = []
            for i in range(n):
                x, y, z, _flag, s, t = struct.unpack_from(">hhhHhh", self.ram, a + i * 16)
                verts.append((x, y, z, s / 32, t / 32))
            self.vertex_loads.append(verts)
            if self.mode == "all":
                vs = " ".join(f"({x},{y},{z})" for x, y, z, _s, _t in verts[:4])
                return f"VTX n={n} v0={v0} @0x{a:06X} {vs}{' ...' if n > 4 else ''}"
            return ""
        if op == 0x06:
            return f"DL {'BRANCH' if (w0 >> 16) & 0xFF == 1 else 'CALL'} 0x{w1:08X} -> 0x{self.phys(w1):06X}"
        if op == 0xBF:
            return f"TRI1 {((w1 >> 16) & 0xFF) // 10} {((w1 >> 8) & 0xFF) // 10} {(w1 & 0xFF) // 10}"
        if op == 0xFD:
            fmt = FORMATS[(w0 >> 21) & 7]
            siz = SIZES[(w0 >> 19) & 3]
            width = (w0 & 0xFFF) + 1
            self.timg = (fmt, siz, width, self.phys(w1))
            return f"SETTIMG {fmt}{siz} w={width} @0x{self.phys(w1):06X}"
        if op == 0xFF:
            fmt = FORMATS[(w0 >> 21) & 7]
            siz = SIZES[(w0 >> 19) & 3]
            width = (w0 & 0xFFF) + 1
            return f"SETCIMG {fmt}{siz} w={width} @0x{self.phys(w1):06X}"
        if op == 0xF5:
            fmt = FORMATS[(w0 >> 21) & 7]
            siz = SIZES[(w0 >> 19) & 3]
            line = (w0 >> 9) & 0x1FF
            tmem = w0 & 0x1FF
            tile = (w1 >> 24) & 7
            pal = (w1 >> 20) & 0xF
            self.tiles[tile] = (fmt, siz)
            return f"SETTILE t{tile} {fmt}{siz} line={line} tmem=0x{tmem:X} pal={pal}"
        if op in (0xF2, 0xF4):
            uls = ((w0 >> 12) & 0xFFF) / 4
            ult = (w0 & 0xFFF) / 4
            lrs = ((w1 >> 12) & 0xFFF) / 4
            lrt = (w1 & 0xFFF) / 4
            return f"{name} t{(w1 >> 24) & 7} ({uls},{ult})-({lrs},{lrt})"
        if op == 0xED:
            x0 = ((w0 >> 12) & 0xFFF) / 4
            y0 = (w0 & 0xFFF) / 4
            x1 = ((w1 >> 12) & 0xFFF) / 4
            y1 = (w1 & 0xFFF) / 4
            self.scissors.append((x0, y0, x1, y1))
            return f"SETSCISSOR ({x0},{y0})-({x1},{y1})"
        if op in (0xE4, 0xE5):
            x1 = ((w0 >> 12) & 0xFFF) / 4
            y1 = (w0 & 0xFFF) / 4
            x0 = ((w1 >> 12) & 0xFFF) / 4
            y0 = (w1 & 0xFFF) / 4
            tile = (w1 >> 24) & 7
            self.rects.append(("TEXRECT", x0, y0, x1, y1, self.timg))
            return f"{name} t{tile} ({x0},{y0})-({x1},{y1}) timg={self.timg}"
        if op == 0xF6:
            x1 = ((w0 >> 12) & 0xFFF) / 4
            y1 = (w0 & 0xFFF) / 4
            x0 = ((w1 >> 12) & 0xFFF) / 4
            y0 = (w1 & 0xFFF) / 4
            self.rects.append(("FILLRECT", x0, y0, x1, y1, None))
            return f"FILLRECT ({x0},{y0})-({x1},{y1})"
        if op in (0xB3, 0xB2, 0xB4):
            if op == 0xB3:
                s = ((w1 >> 16) & 0xFFFF) / 32
                t = (w1 & 0xFFFF) / 32
                return f"{name} s={s} t={t}"
            if op == 0xB2:
                dsdx = struct.unpack(">h", struct.pack(">H", (w1 >> 16) & 0xFFFF))[0] / 1024
                dtdy = struct.unpack(">h", struct.pack(">H", w1 & 0xFFFF))[0] / 1024
                return f"{name} dsdx={dsdx} dtdy={dtdy}"
        if op in (0xFA, 0xFB, 0xF9, 0xF7, 0xF8):
            return f"{name} 0x{w1:08X}"
        return name

    def matrix(self, addr):
        ints = struct.unpack_from(">16h", self.ram, addr)
        fracs = struct.unpack_from(">16H", self.ram, addr + 32)
        vals = [ints[i] + fracs[i] / 65536.0 for i in range(16)]
        return [vals[r * 4:(r + 1) * 4] for r in range(4)]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("capture", help="BASE_n.bin from gfxdump (BASE_n.txt next to it)")
    ap.add_argument("--start", help="display list address (default from the .txt)")
    group = ap.add_mutually_exclusive_group()
    group.add_argument("--summary", action="store_true")
    group.add_argument("--rects", action="store_true")
    args = ap.parse_args()

    path = pathlib.Path(args.capture)
    ram = path.read_bytes()
    start = None
    info = path.with_suffix(".txt")
    if args.start:
        start = int(args.start, 0) & 0x00FFFFFF
    elif info.exists():
        for line in info.read_text().splitlines():
            if line.startswith("dl_start="):
                start = int(line.split("=", 1)[1], 0) & 0x00FFFFFF
    if start is None:
        ap.error("no display list address: pass --start")

    mode = "all" if not (args.summary or args.rects) else "quiet"
    dec = Decoder(ram, mode)
    dec.run(start)
    if args.rects or args.summary:
        for kind, x0, y0, x1, y1, timg in dec.rects:
            src = f"{timg[0]}{timg[1]} w={timg[2]} @0x{timg[3]:06X}" if timg else ""
            print(f"{kind:8s} ({x0:6.2f},{y0:6.2f})-({x1:6.2f},{y1:6.2f}) {src}")
    if args.summary:
        print("\nscissors:", sorted(set(dec.scissors)))
        print("viewports (scale x,y / translate x,y):", sorted(set(dec.viewports)))
        print("matrices:", len(dec.matrices), "vertex loads:", len(dec.vertex_loads))
        for kind, load, m in dec.matrices[:6]:
            print(" ", kind, load, [[round(v, 4) for v in row] for row in m])
        print("\nopcodes:")
        for name, count in dec.counts.most_common():
            print(f"  {name:20s} {count}")


if __name__ == "__main__":
    main()
