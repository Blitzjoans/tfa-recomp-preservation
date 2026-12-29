#!/usr/bin/env python3
"""setup.ico: the app's own plain sign (android/res/drawable/icon.xml), for a file that is handed on - the icon with Optimus Prime is made
from the player's disc on their own device. Run again only if the drawing changes.
    python installer/one_file/make_icon.py
Deps: Pillow.
"""
from pathlib import Path

from PIL import Image, ImageDraw

S = 8  # (drawn larger and made smaller: smooth edges)


def main():
    big = Image.new("RGBA", (108 * S, 108 * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    d.rounded_rectangle((0, 0, 108 * S - 1, 108 * S - 1), 18 * S, fill="#141A24")
    d.polygon([(x * S, y * S) for x, y in ((54, 14), (90, 36), (90, 75), (54, 95), (18, 75), (18, 36))], fill="#E23B2E")
    d.polygon([(x * S, y * S) for x, y in ((39, 40), (69, 40), (69, 49), (59, 49), (59, 78), (49, 78), (49, 49), (39, 49))], fill="#FFFFFF")
    sizes = [256, 128, 64, 48, 32, 24, 16]
    big.resize((256, 256), Image.LANCZOS).save(Path(__file__).with_name("setup.ico"), sizes=[(s, s) for s in sizes])


if __name__ == "__main__":
    main()
