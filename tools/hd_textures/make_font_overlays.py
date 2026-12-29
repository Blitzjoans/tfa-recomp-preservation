#!/usr/bin/env python3
"""The part of the sharp fonts that does not come from the disc: assets/crisp_fonts, which a program without the game carries.

    python tools/hd_textures/make_font_overlays.py --archives <hd_textures/archives> --converted <hd_textures/converted/textures> [--out assets/crisp_fonts]

make_crisp_fonts.py makes the whole font images on a PC with Python. The program the players download makes them itself, on their own
device (transformers/src/disc_art.cpp): the disc's letters rebuilt sharp, and over them what is here, all of it drawn by our own tools -
DECK's letters from the free font, the arrows, the buttons of each kind of pad and the keyboard's keys (the default layout's).
cells.txt says where each goes: atlas, what it is, its rectangle in the game's image, and at 8 times its size the box the console's own
symbol fills in it, with its opacity. Steam's pictures of the buttons, where the player has Steam, are read there and not kept here.
Deps: Pillow, numpy (as make_crisp_fonts.py).
"""
import argparse
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_crisp_fonts as f  # noqa: E402

S = f.SCALE
LOOKS = {
    "ps5": f.draw_symbol,
    "xbox": lambda *a: f.draw_xbox(*a, "one"),
    "xbox360": lambda *a: f.draw_xbox(*a, "360"),
    "switch": f.draw_switch,
    "steam": f.draw_steam,
}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--archives", required=True)
    ap.add_argument("--converted", required=True)
    ap.add_argument("--out", default=os.path.join(HERE, "..", "..", "assets", "crisp_fonts"))
    args = ap.parse_args()
    fonts_dir = os.path.join(args.archives, "TFA2", "FONTS")
    by_atlas = {}
    for name in sorted(os.listdir(fonts_dir)):
        if name.upper().endswith(".VBN"):
            atlas, glyphs = f.read_vbn(os.path.join(fonts_dir, name))
            if atlas.upper() in f.ATLASES:
                by_atlas.setdefault(atlas.upper(), []).append((os.path.splitext(name)[0].upper(), glyphs))
    os.makedirs(args.out, exist_ok=True)
    layout = f.key_layout(None)
    lines = []
    for atlas, fonts in sorted(by_atlas.items()):
        native = f.to_float(Image.open(f.find_file(args.converted, "TFA2/FONTS", atlas, [".png"])))
        h, w = native.shape[:2]
        sheets = {}

        def put(sheet, cell, picture):
            x0, y0, x1, y1 = cell
            sheets.setdefault(sheet, np.zeros((h * S, w * S, 4), np.float32))[y0 * S:y1 * S, x0 * S:x1 * S] = picture

        def measured(cell, level):
            x0, y0, x1, y1 = cell
            a = native[y0:y1, x0:x1, 3]
            top = float(a.max()) if a.max() > 0 else 1.0
            size = ((x1 - x0) * S, (y1 - y0) * S)
            box = f.ink_box(f.resize_plane(a / top, size), level) or (0, 0) + size
            return size, tuple(int(v) for v in box), top

        def note(kind, cell, box, top):
            lines.append(" ".join([atlas, kind] + [str(v) for v in cell + tuple(box)] + [str(int(round(top * 255)))]))

        buttons, arrows = {}, {}
        for font, glyphs in fonts:
            for code, vals in glyphs:
                cell = f.cell_of(vals, w, h)
                if code in f.BUTTONS.get(font, {}):
                    buttons[cell] = f.BUTTONS[font][code]
                elif code in f.ARROWS.get(font, {}):
                    arrows[cell] = f.ARROWS[font][code]
        for cell, kind in sorted(buttons.items()):
            (cw, ch), box, top = measured(cell, 0.3)
            for look, draw in LOOKS.items():
                put(look, cell, draw(kind, cw, ch, box, top))
            put("keys", cell, f.draw_keycaps([f.shown_key(layout.get(kind, []))], cw, ch, box, top))
            note(kind, cell, box, top)
        for cell, kinds in sorted(arrows.items()):
            x0, y0, x1, y1 = cell
            (cw, ch), box, top = measured(cell, 0.5)
            put("text", cell, f.draw_arrows(kinds.split(), cw, ch, box, top, native[y0:y1, x0:x1]))
            (cw, ch), wide, top = measured(cell, 0.3)
            put("keys", cell, f.draw_keycaps([f.shown_key(layout.get(k, [])) for k in kinds.split()], cw, ch, wide, top))
            note("arrow", cell, box, top)

        # the letters, as make_crisp_fonts.py fits them
        for font, glyphs in fonts:
            if font not in f.VECTOR_FONTS:
                continue
            fitter = f.VectorFitter(f.FONT_REGULAR, 480)
            cells = {}
            for code, vals in glyphs:
                cell = f.cell_of(vals, w, h)
                if not 33 <= code <= 255 or cell in buttons or cell in arrows or cell[2] <= cell[0] or cell[3] <= cell[1]:
                    continue
                ch = bytes([code]).decode("cp1252", errors="replace")
                if ch != "\ufffd" and ch.isprintable():
                    cells[code] = (ch, cell)

            def covered(cell):
                x0, y0, x1, y1 = cell
                a = native[y0:y1, x0:x1, 3]
                return f.resize_plane(a / a.max(), ((x1 - x0) * S, (y1 - y0) * S)) if a.max() > 0 else None

            ratios = []
            for ch, cell in cells.values():
                cov = covered(cell)
                box = f.ink_box(cov) if cov is not None else None
                vec = f.render_char(fitter.font(fitter.em), ch, 0)
                if box and vec is not None and ch.isalnum() and box[2] - box[0] >= 3.5 * S:
                    ratios.append((box[2] - box[0]) / (box[3] - box[1]) / (vec.shape[1] / vec.shape[0]))
            ratio = float(np.median(ratios)) if ratios else 1.0
            best = None
            for stroke in range(0, 25, 4):
                game = ours = 0.0
                for ch, cell in cells.values():
                    cov = covered(cell)
                    v = fitter.fit(cov, ch, stroke, ratio)[0] if cov is not None and ch.isalnum() else None
                    if v is not None:
                        game, ours = game + float(np.clip(cov, 0, 1).sum()), ours + float(v.sum())
                error = abs(ours / max(game, 1e-6) - 1.0)
                if best is None or error < best[0]:
                    best = (error, stroke)
            for ch, cell in cells.values():
                cov = covered(cell)
                v, same = fitter.fit(cov, ch, best[1], ratio) if cov is not None else (None, 0.0)
                if v is None or same < 0.55:
                    continue
                x0, y0, x1, y1 = cell
                a = native[y0:y1, x0:x1]
                top = float(a[..., 3].max())
                solid = a[..., 3] > 0.5 * top
                colour = a[..., :3][solid].mean(axis=0) if solid.any() else np.ones(3)
                put("text", cell, np.concatenate([np.broadcast_to(colour, v.shape + (3,)), (np.clip(v, 0, 1) * top)[..., None]], -1))
                note("letter", cell, (0, 0, v.shape[1], v.shape[0]), top)
        for sheet, picture in sheets.items():
            # (what is clear black: the image is small, and the program fills in the colours round the letters)
            picture[picture[..., 3] <= 0.002] = 0
            f.to_image(picture).quantize(256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE).save(os.path.join(args.out, f"{sheet}_{atlas}.png"), optimize=True)
    with open(os.path.join(args.out, "cells.txt"), "w", encoding="ascii", newline="\n") as out:
        out.write("\n".join(lines) + "\n")
    total = sum(os.path.getsize(os.path.join(args.out, n)) for n in os.listdir(args.out))
    print(f"{args.out}: {len(lines)} cells, {total // 1024} KB")


if __name__ == "__main__":
    main()
