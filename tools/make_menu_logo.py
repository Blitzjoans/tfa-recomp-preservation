#!/usr/bin/env python3
"""Makes the F1 menu's logo from the player's own disc.

Purpose: the menu's top left corner shows the game's own logo (ARMADALOGO, the title screen's) in place of the word
         TRANSFORMERS. The picture comes from YOUR disc at build time: no image of the game is ever in the repository.
Input:   --game <folder>: the disc's files as build.ps1 extracted them (TFA.ZIP in it).
Output:  --out <file.inc>: the bytes of a PNG (the texture enlarged 4x, its empty border cut off), as a list of numbers for
         src/menu_logo.cpp. Only written when it changes.
         --png <file.png>: also the picture itself, for a look.
Exit:    0 made (or already the same); 2 no disc data yet (no TFA.ZIP, or the texture is not in it: the menu then shows the
         word as before); 1 any other failure.
Deps:    Python 3.8+, Pillow; tools/hd_textures/extract_pk_archive.py and itf_to_png.py (same repo).
Called:  transformers/logo.cmake, at the game build's configure step.
"""
from __future__ import annotations

import argparse
import io
import pathlib
import sys
import zlib

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "hd_textures"))

ARCHIVE = "TFA.ZIP"
ENTRY = "USERINTERFACE/TEXTURES/ARMADALOGO.ITF"
TIMES = 4


def read_texture(game: pathlib.Path) -> bytes | None:
    import extract_pk_archive as pk
    archive = game / ARCHIVE
    if not archive.is_file():
        return None
    with open(archive, "rb") as fh:
        for name, method, crc, csize, _usize, lofs in pk.read_central_directory(fh):
            if name.replace("\\", "/").upper() == ENTRY:
                data = pk.read_entry_data(fh, method, csize, lofs)
                if zlib.crc32(data) & 0xFFFFFFFF != crc:
                    raise ValueError(f"{ARCHIVE}: {ENTRY} fails its CRC check")
                return data
    return None


def logo(itf: bytes):
    """The texture, enlarged. The colours are weighted by the alpha while it is resized: no dark or white rim."""
    import itf_to_png
    from PIL import Image, ImageChops
    fmt, swizzled, width, height, _mips, pals, txtr = itf_to_png.parse_itf(itf)
    image = itf_to_png.decode(fmt, width, height, pals, txtr, 0, swizzled).convert("RGBA")
    box = image.getchannel("A").point(lambda v: 255 if v > 8 else 0).getbbox()
    if box is None:
        raise ValueError(f"{ENTRY} is empty")
    image = image.crop(box)
    alpha = image.getchannel("A")
    size = (image.width * TIMES, image.height * TIMES)
    weighted = [ImageChops.multiply(c, alpha).resize(size, Image.LANCZOS) for c in image.split()[:3]]
    large = alpha.resize(size, Image.LANCZOS)
    a = large.load()
    for band in weighted:
        p = band.load()
        for y in range(size[1]):
            for x in range(size[0]):
                p[x, y] = min(255, p[x, y] * 255 // a[x, y]) if a[x, y] else 0
    return Image.merge("RGBA", weighted + [large])


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--game", required=True, type=pathlib.Path, help="the disc's extracted files (TFA.ZIP in it)")
    ap.add_argument("--out", required=True, type=pathlib.Path, help="the .inc to write")
    ap.add_argument("--png", type=pathlib.Path, help="also the picture, as a PNG")
    args = ap.parse_args()
    try:
        itf = read_texture(args.game)
        if itf is None:
            print(f"make_menu_logo: no {ARCHIVE} with {ENTRY} in {args.game} (the disc is not extracted yet): no logo")
            return 2
        image = logo(itf)
        buf = io.BytesIO()
        image.save(buf, "PNG", optimize=True)
        data = buf.getvalue()
        lines = ["// Written by tools/make_menu_logo.py from your own disc: do not edit, do not publish."]
        lines += [",".join(str(b) for b in data[i:i + 32]) + "," for i in range(0, len(data), 32)]
        text = "\n".join(lines) + "\n"
        if not (args.out.is_file() and args.out.read_text(encoding="ascii") == text):
            args.out.parent.mkdir(parents=True, exist_ok=True)
            args.out.write_text(text, encoding="ascii", newline="\n")
        if args.png:
            args.png.write_bytes(data)
        print(f"make_menu_logo: {args.out} ({image.width} x {image.height}, {len(data)} bytes)")
        return 0
    except Exception as exc:  # (the build goes on without it: say why)
        print(f"make_menu_logo: failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
