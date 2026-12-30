#!/usr/bin/env python3
"""The Android app's icon (res/drawable-nodpi/icon_art.png): screenshots of the game's main menu, taken while playing an original copy, with
plain picture filters over them. No file of the disc is read, and nothing is generated: the middle value of the screenshots (the menu's clouds
move, the head does not), local contrast, five flat blues, and ink where the picture darkens. README.md says whose it is.

    python android/make_icon.py <screenshot.png> [more.png ...] [--crop x0,y0,x1,y1]

Run again only if the drawing changes; tools/check_publishable.py then wants the new file's SHA-256.
Deps: Pillow, numpy.
"""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

WORK, SIZE = 864, 512
BLUES = ((9, 14, 32), (24, 48, 104), (58, 104, 176), (138, 184, 232), (236, 246, 255))
INK = np.array([10, 14, 28], np.float32)


def grey(values):
    return Image.fromarray(np.clip(values, 0, 255).astype(np.uint8))


def blurred(values, radius):
    return np.asarray(grey(values).filter(ImageFilter.GaussianBlur(radius)), np.float32)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("shots", nargs="+", type=Path)
    ap.add_argument("--crop", default="622,0,1252,630", help="the head's square (of a 1920 x 1061 screenshot)")
    ap.add_argument("--out", type=Path, default=Path(__file__).parent / "res" / "drawable-nodpi" / "icon_art.png")
    args = ap.parse_args()
    crop = tuple(int(v) for v in args.crop.split(","))

    shots = np.stack([np.asarray(Image.open(f).convert("RGB").crop(crop), np.float32) for f in args.shots])
    still = Image.fromarray(np.median(shots, 0).astype(np.uint8)).resize((WORK, WORK), Image.LANCZOS)
    v = np.asarray(still, np.float32) @ np.array([.35, .45, .20], np.float32)
    for radius, much in ((90, 0.9), (14, 0.7)):
        v = v + much * (v - blurred(v, radius))
    low, high = np.percentile(v, (2, 99.3))
    v = 255 * np.clip((v - low) / (high - low), 0, 1) ** 0.92
    v = np.asarray(grey(v).filter(ImageFilter.MedianFilter(9)).filter(ImageFilter.MedianFilter(9)), np.float32)

    steps = v / 255 * len(BLUES)
    level = np.floor(steps)
    edge = np.clip((steps - level - 0.85) / 0.15, 0, 1)  # (a short ramp between two blues: smooth edges)
    level = np.clip((level + edge) / (len(BLUES) - 1), 0, 1)
    at = np.linspace(0, 1, len(BLUES))
    colour = np.stack([np.interp(level, at, [b[i] for b in BLUES]) for i in range(3)], -1)
    ink = np.clip((blurred(v, 5.5) - blurred(v, 2.2) - 3.0) / 9.0, 0, 1)[..., None]

    args.out.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(np.clip(colour * (1 - ink) + INK * ink, 0, 255).astype(np.uint8)).resize((SIZE, SIZE), Image.LANCZOS).save(args.out, optimize=True)


if __name__ == "__main__":
    main()
