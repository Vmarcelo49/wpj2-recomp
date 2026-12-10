#!/usr/bin/env python3
"""Apply the port's source patches to N64Recomp output.

N64Recomp turns every MIPS instruction into one C statement preceded by a
comment with its address, e.g.

    // 0x800A2890: lui         $at, 0x4320
    ctx->r1 = S32(0X4320 << 16);

Each patch below names a function, an instruction address and the exact
statement expected there, and replaces that statement. The game's logic is
untouched; only screen-space constants are routed through host helpers
declared in include/wpj2_patches.h.

The tracked trees in src/game/generated (Japanese) and generated_en (English)
are already patched. Run this again after regenerating them:

  python3 scripts/apply_code_patches.py src/game/generated src/game/generated_en

It is idempotent and fails loudly if an expected statement is missing.
"""
import pathlib
import re
import sys

MARK = "/* WPJ2 patch */"
INCLUDE = '#include "wpj2_patches.h"'

# Widescreen (src/game/widescreen.cpp). The sprite drawing routines place
# sprites at x = ... + (offset + 160.0) and clip them to 0..320; with a
# margin M they place them at +M and clip to 0..320+2M, so the renderer can
# show the extra columns beside the 4:3 view. Bird's flight code keeps it
# within x -130..130; it is widened by M on both sides.
CENTER = "WPJ2_WS_CENTER"   # v -> v + M (160.0 centers sprites, 192.0 starts the tile loop)
WIDTH = "WPJ2_WS_WIDTH"     # 320.0 -> 320 + 2M
WIDEN = "WPJ2_WS_WIDEN"     # +-v   -> +-(v + M)


def lui_f32(kind, imm):
    return (f"ctx->r1 = S32({imm} << 16);",
            f"ctx->r1 = S32(wpj2_ws_f32({imm} << 16, {kind})); {MARK}")


def lui_f64(kind, imm):
    return (f"ctx->r1 = S32({imm} << 16);",
            f"ctx->r1 = S32(wpj2_ws_f64_hi({imm} << 16, {kind})); {MARK}")


def sprite_block(center_vrams, f64_vram, clip_vrams):
    out = [(v, *lui_f32(CENTER, "0X4320")) for v in center_vrams]
    out.append((f64_vram, *lui_f64(WIDTH, "0X4074")))
    out += [(v, *lui_f32(WIDTH, "0X43A0")) for v in clip_vrams]
    return out


PATCHES = {
    # Sprite with one or more textured pieces (characters, objects, HUD).
    "func_800A19B0": sprite_block([0x800A2890, 0x800A28F4], 0x800A29A0,
                                  [0x800A29C0, 0x800A29E0, 0x800A2A18, 0x800A2A38]),
    # Sprite variant drawn through a sub-viewport.
    "func_8009DB6C": sprite_block([0x8009E9D4, 0x8009EA44], 0x8009EB08,
                                  [0x8009EB28, 0x8009EB48, 0x8009EB80, 0x8009EBA0]),
    # Tiled background maps (64x32 tiles), two code paths. The tile loop
    # starts 192 pixels left of the camera and walks 8 columns of 64; it
    # starts M further left and walks enough extra columns for 2M more.
    "func_800A9564": sprite_block([0x800AA5BC], 0x800AA650,
                                  [0x800AA670, 0x800AA690, 0x800AA6C8, 0x800AA6E8])
                   + sprite_block([0x800AB010], 0x800AB0A4,
                                  [0x800AB0C4, 0x800AB0E4, 0x800AB11C, 0x800AB13C])
                   + [(0x800A9E7C, *lui_f32(CENTER, "0X4340")),
                      (0x800ABA2C, "ctx->r1 = SIGNED(ctx->r15) < 0X8 ? 1 : 0;",
                       f"ctx->r1 = SIGNED(ctx->r15) < wpj2_ws_columns(0X8, 64) ? 1 : 0; {MARK}")],
    # Bird's flight bounds: doubles +-130.0 in .rodata, then +-130.0f.
    "func_80023634": [
        (0x800239B8, "ctx->f_odd[(5 - 1) * 2] = MEM_W(ctx->r1, -0X1C50);",
         f"ctx->f_odd[(5 - 1) * 2] = wpj2_ws_f64_hi(MEM_W(ctx->r1, -0X1C50), {WIDEN}); {MARK}"),
        (0x800239D8, *lui_f32(WIDEN, "0X4302")),
        (0x80023A00, "ctx->f_odd[(7 - 1) * 2] = MEM_W(ctx->r1, -0X1C48);",
         f"ctx->f_odd[(7 - 1) * 2] = wpj2_ws_f64_hi(MEM_W(ctx->r1, -0X1C48), {WIDEN}); {MARK}"),
        (0x80023A1C, *lui_f32(WIDEN, "0XC302")),
    ],
}

# High-resolution dialog text (src/game/hd_text.cpp): each glyph routine
# reports the character it is about to draw (code, advance, bitmap width and
# height), and the dialog code reports clearing its text strip and copying
# it into the three slice images (stack slots 0x34, 0x30, 0x2C hold their
# addresses at 0x80030DE0).
def glyph_hook(vram, frame, width, rows):
    stmt = f"ctx->r29 = ADD32(ctx->r29, -{frame});"
    return (vram, stmt, f"wpj2_text_glyph(rdram, (int32_t)ctx->r4, (int32_t)ctx->r5, {width}, {rows}); "
                        f"{stmt} {MARK}")


PATCHES.update({
    "func_80091A04": [glyph_hook(0x80091A04, "0X28", 8, 8)],
    "func_80091E34": [glyph_hook(0x80091E34, "0X28", 10, 10)],
    "func_80093B30": [glyph_hook(0x80093B30, "0X28", 16, 16)],
    "func_80094230": [glyph_hook(0x80094230, "0X30", 12, 12)],
    "func_8002DA1C": [(0x8002DA1C, "ctx->r29 = ADD32(ctx->r29, -0X8);",
                       f"wpj2_text_clear(rdram); ctx->r29 = ADD32(ctx->r29, -0X8); {MARK}")],
    "func_800305A4": [(0x80030DE0, "ctx->r15 = S32(0X8018 << 16);",
                       "wpj2_text_copy(rdram, (uint32_t)MEM_W(0X34, ctx->r29), (uint32_t)MEM_W(0X30, ctx->r29), "
                       f"(uint32_t)MEM_W(0X2C, ctx->r29)); ctx->r15 = S32(0X8018 << 16); {MARK}")],
})

FUNC_RE = re.compile(r"^RECOMP_FUNC void (\w+)\(")


def patch_tree(tree: pathlib.Path):
    todo = dict(PATCHES)
    changed_files = 0
    applied = already = 0
    seen = set()
    for path in sorted(tree.glob("funcs_*.c")):
        lines = path.read_text().split("\n")
        current = None
        hit = False
        modified = False
        for i, line in enumerate(lines):
            m = FUNC_RE.match(line)
            if m:
                current = m.group(1)
                continue
            if current not in todo:
                continue
            for vram, expected, replacement in todo[current]:
                if not line.strip().startswith(f"// 0x{vram:08X}:"):
                    continue
                hit = True
                seen.add((current, vram))
                j = i + 1
                body = lines[j].strip()
                indent = lines[j][: len(lines[j]) - len(lines[j].lstrip())]
                if body == replacement:
                    already += 1
                elif body == expected:
                    lines[j] = indent + replacement
                    applied += 1
                    modified = True
                else:
                    sys.exit(f"{path}: {current} 0x{vram:08X}: expected '{expected}', found '{body}'")
        if hit:
            if INCLUDE not in lines:
                for k, line in enumerate(lines):
                    if line.startswith('#include "funcs.h"'):
                        lines.insert(k + 1, INCLUDE)
                        modified = True
                        break
                else:
                    sys.exit(f"{path}: no '#include \"funcs.h\"' to anchor the patch header")
            if modified:
                path.write_text("\n".join(lines))
                changed_files += 1
    missing = [(f, v) for f, sites in PATCHES.items() for v, _, _ in sites if (f, v) not in seen]
    if missing:
        sys.exit(f"{tree}: patch sites not found: " + ", ".join(f"{f}@0x{v:08X}" for f, v in missing))
    print(f"{tree}: {applied} applied, {already} already present, {changed_files} files written")


def main():
    trees = [pathlib.Path(p) for p in sys.argv[1:]] or [pathlib.Path("src/game/generated"),
                                                       pathlib.Path("src/game/generated_en")]
    for tree in trees:
        if not tree.is_dir():
            sys.exit(f"not a directory: {tree}")
        patch_tree(tree)


if __name__ == "__main__":
    main()
