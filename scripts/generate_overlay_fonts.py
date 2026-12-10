#!/usr/bin/env python3
"""Make the static Roboto faces used by the in-game controls panel.

resources/fonts/Roboto.ttf is a variable font. The panel draws its text with
Dear ImGui, whose TrueType rasterizer only reads a font's default instance, so
this tool cuts the Regular and Bold instances out of it and keeps printable
ASCII only (the panel's text is English).

Usage:
    python3 scripts/generate_overlay_fonts.py \
        --font resources/fonts/Roboto.ttf --output-dir resources/fonts

Requires fontTools. The generated fonts are checked in, so fontTools is only
needed when regenerating them.
"""

import argparse
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

# (file name, weight)
FACES = [
    ("Roboto-Regular-ASCII.ttf", 400),
    ("Roboto-Bold-ASCII.ttf", 700),
]


def make_face(source: Path, weight: int, output: Path) -> None:
    font = TTFont(str(source))
    static = instancer.instantiateVariableFont(font, {"wght": weight, "wdth": 100},
                                               updateFontNames=True)
    options = subset.Options()
    options.layout_features = ["kern"]
    options.name_IDs = ["*"]
    options.notdef_outline = True
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=range(0x20, 0x7F))
    subsetter.subset(static)
    static.save(str(output))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--font", type=Path, default=Path("resources/fonts/Roboto.ttf"))
    parser.add_argument("--output-dir", type=Path, default=Path("resources/fonts"))
    args = parser.parse_args()

    for name, weight in FACES:
        output = args.output_dir / name
        make_face(args.font, weight, output)
        print(f"wrote {output} ({output.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
