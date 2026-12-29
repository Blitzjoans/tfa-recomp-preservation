#!/usr/bin/env python3
"""Makes the pictures of the setup screen (transformers/src/setup_screen.h) from the player's own disc.

Purpose: the screen a first start shows has the background of the game's own main menu, layer by layer, and its letters. The
         game is not there yet when it shows, so they travel with the program.
         They come from YOUR disc at build time: no image of the game is ever in the repository, and the folder this writes
         is never published.
Input:   --game <folder>   the disc's extracted files (TFA.ZIP, TFA2.ZIP)
         --prompts <folder> hd_textures/crisp_fonts (optional): the button symbols of each kind of pad
Output:  --out <folder>: clouds_a.png, clouds_b.png, optimus.png, shadow.png, eyes.png (the background: setup_screen.cpp's
         Backdrop puts them together), logo.png, font.png + font.txt, buttons.png + buttons.txt, text.otf
Exit:    0 made; 2 no disc data; 1 any other failure.
Deps:    Python 3.8+, Pillow, numpy; the tools of tools/hd_textures.
Called:  by hand, and by the packaging of a release (tools/setup_screen/README.md).
"""
from __future__ import annotations

import argparse
import pathlib
import shutil
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / "hd_textures"), str(HERE.parent)]
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402

import extract_pk_archive as pk  # noqa: E402
import itf_to_png  # noqa: E402
import make_crisp_fonts  # noqa: E402
import make_menu_logo  # noqa: E402

PICTURES = "USERINTERFACE/TEXTURES/BACKGROUND/"
WIDE, HIGH, OVER = 1024, 896, 128            # (the menu's 512 x 448 screen twice as fine; its pictures' top rows lie over the screen's)
FONT, FONT_TIMES = "FONTS/6MILL", 4          # (the main menu's letters)
SYMBOLS = {124: "back", 125: "confirm", 123: "other"}  # (the game's triangle, cross and square)
SETS = {"ps": "text_ps5", "xbox": "text_xbox", "steam": "text_steam", "switch": "text_switch", "xbox360": "text_xbox360", "keys": "text_keys"}


def entries(archive: pathlib.Path, names: list[str]) -> dict[str, bytes]:
    out = {}
    with open(archive, "rb") as fh:
        for name, method, _crc, csize, _usize, at in pk.read_central_directory(fh):
            n = name.replace("\\", "/").upper()
            if n in names:
                out[n] = pk.read_entry_data(fh, method, csize, at)
    missing = [n for n in names if n not in out]
    if missing:
        raise ValueError(f"{archive.name} does not have {', '.join(missing)}")
    return out


def texture(itf: bytes) -> Image.Image:
    fmt, swizzled, w, h, _mips, pals, data = itf_to_png.parse_itf(itf)
    return itf_to_png.decode(fmt, w, h, pals, data, 0, swizzled).convert("RGBA")


def on_screen(image: Image.Image) -> np.ndarray:
    """A 512 x 512 picture as the menu has it on the screen: twice as large, its top cut off, each colour by its own strength."""
    a = np.asarray(image, dtype=np.float32) / 255.0
    planes = [a[..., i] * a[..., 3] for i in range(3)]
    big = [np.asarray(Image.fromarray(p, "F").resize((WIDE, WIDE), Image.LANCZOS)) for p in planes]
    return (np.clip(np.stack(big, axis=2), 0.0, 1.0)[OVER:, :, :] * 255.0 + 0.5).astype(np.uint8)


def shadow(image: Image.Image) -> np.ndarray:
    """What the menu's two shadows leave of the light on each row (the first 390 high from the bottom, the second 282)."""
    alpha = np.asarray(image, dtype=np.float32)[..., 3].mean(axis=1) / 255.0
    up = (HIGH - np.arange(HIGH, dtype=np.float32) - 0.5) * 448.0 / HIGH
    left = np.ones(HIGH, dtype=np.float32)
    for high, foot, top in ((390.0, 0.9, 0.01), (282.0, 0.75, 0.01)):
        at = (foot + (top - foot) * up / high) * len(alpha) - 0.5
        left *= 1.0 - np.where(up < high, np.interp(at, np.arange(len(alpha)), alpha), 0.0)
    return (np.clip(left, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)[:, None]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--game", required=True, type=pathlib.Path)
    ap.add_argument("--out", required=True, type=pathlib.Path)
    ap.add_argument("--prompts", type=pathlib.Path)
    args = ap.parse_args()
    if not (args.game / "TFA.ZIP").is_file():
        print(f"make_setup_screen: no TFA.ZIP in {args.game}: extract the disc first")
        return 2
    out = args.out
    out.mkdir(parents=True, exist_ok=True)

    # The main menu's layers (PAL 0x406C30 makes them; bg9, on its list too, is not drawn there).
    names = ("BG7", "BG5", "TITLE_OPT2", "VERTGRAD", "TITLE_EYES")
    p = dict(zip(names, (texture(v) for v in map(entries(args.game / "TFA.ZIP", [f"{PICTURES}{n}.ITF" for n in names]).get, [f"{PICTURES}{n}.ITF" for n in names]))))
    for name, sheet in (("clouds_a.png", "BG7"), ("clouds_b.png", "BG5")):
        p[sheet].convert("L").save(out / name, optimize=True)
    Image.fromarray(on_screen(p["TITLE_OPT2"])[..., 0], "L").save(out / "optimus.png", optimize=True)
    Image.fromarray(shadow(p["VERTGRAD"]), "L").save(out / "shadow.png", optimize=True)
    Image.fromarray(on_screen(p["TITLE_EYES"]), "RGB").save(out / "eyes.png", optimize=True)

    itf = make_menu_logo.read_texture(args.game)
    if itf:
        make_menu_logo.logo(itf).save(out / "logo.png", optimize=True)

    # The menu's letters: the atlas enlarged with sharp edges, and each one's place in it.
    f = entries(args.game / "TFA2.ZIP", [FONT + ".ITF", FONT + ".VBN"])
    vbn = out / "font.vbn"
    vbn.write_bytes(f[FONT + ".VBN"])
    try:
        _atlas, glyphs = make_crisp_fonts.read_vbn(str(vbn))
    finally:
        vbn.unlink()
    small = np.asarray(texture(f[FONT + ".ITF"]).convert("L"), dtype=np.float32) / 255.0
    small = small / max(float(small.max()), 1e-3)
    h, w = small.shape
    big = np.asarray(Image.fromarray(small, "F").resize((w * FONT_TIMES, h * FONT_TIMES), Image.BICUBIC))
    big = np.clip((big - 0.5) * FONT_TIMES * 0.62 + 0.5, 0.0, 1.0) # (the edge narrowed to the new size's pixel)
    grey = Image.fromarray((big * 255.0 + 0.5).astype(np.uint8), "L")
    Image.merge("LA", [Image.new("L", grey.size, 255), grey]).save(out / "font.png", optimize=True)
    lines = [f"{FONT_TIMES}"]
    for code, v in sorted(glyphs):
        if code < 256:
            u0, u1, v0, v1 = min(v[0], v[2]) * w, max(v[0], v[2]) * w, (1 - max(v[1], v[3])) * h, (1 - min(v[1], v[3])) * h
            lines.append(f"{ord(bytes([code]).decode('cp1252', 'replace'))} {u0:.2f} {v0:.2f} {u1:.2f} {v1:.2f} {v[4]:.2f} {v[5]:.2f}")
    (out / "font.txt").write_text("\n".join(lines) + "\n", encoding="ascii")

    # The button symbols of each kind of pad, a row for each.
    if args.prompts and args.prompts.is_dir():
        g = entries(args.game / "TFA2.ZIP", ["FONTS/DECKFONT.VBN"])
        vbn.write_bytes(g["FONTS/DECKFONT.VBN"])
        try:
            _atlas, deck = make_crisp_fonts.read_vbn(str(vbn))
        finally:
            vbn.unlink()
        cells = {c: v for c, v in deck if c in SYMBOLS}
        side, rows, names = 96, [], []
        for name, folder in SETS.items():
            sheet = args.prompts / folder / "TFA2" / "FONTS" / "DECK.png"
            if not sheet.is_file():
                continue
            image = Image.open(sheet).convert("RGBA")
            row = Image.new("RGBA", (side * len(SYMBOLS), side))
            for i, code in enumerate(SYMBOLS):
                x0, y0, x1, y1 = make_crisp_fonts.cell_of(cells[code], image.width, image.height)
                symbol = image.crop((x0, y0, x1, y1))
                box = symbol.getchannel("A").getbbox()
                symbol = symbol.crop(box) if box else symbol
                symbol.thumbnail((side - 8, side - 8), Image.LANCZOS)
                row.alpha_composite(symbol, (i * side + (side - symbol.width) // 2, (side - symbol.height) // 2))
            rows.append(row)
            names.append(name)
        if rows:
            sheet = Image.new("RGBA", (rows[0].width, side * len(rows)))
            for i, row in enumerate(rows):
                sheet.paste(row, (0, i * side))
            sheet.save(out / "buttons.png", optimize=True)
            (out / "buttons.txt").write_text(f"{side}\n" + "\n".join(names) + "\n", encoding="ascii")

    shutil.copyfile(make_crisp_fonts.FONT_BOLD, out / "text.otf")

    print(f"make_setup_screen: {out}: " + ", ".join(f"{x.name} {x.stat().st_size // 1024} KB" for x in sorted(out.iterdir())))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print(f"make_setup_screen: {exc}", file=sys.stderr)
        sys.exit(1)
