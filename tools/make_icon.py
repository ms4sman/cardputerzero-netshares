#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generates the NetShares icon from the bundled Phosphor icon font.

    python3 tools/make_icon.py            # run from the repository root; needs Pillow

Writes:
    assets/images/netshares.png       100 px  launcher icon
    assets/images/netshares_100.png   100 px  launcher fallback
    assets/images/netshares_80.png     80 px  launcher fallback
    assets/store/icon.png             256 px  store listing icon (app-builder.json)

The design: white NAS drives with a yellow up/down transfer badge, on a
transparent background (no built-in corners or border, per the store
guidelines). Drawn at 512 px and scaled down.
"""

import os

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = os.path.join(ROOT, "assets", "fonts", "Phosphor-Fill.ttf")

YELLOW = (254, 212, 13, 255)  # the app's accent colour
WHITE = (255, 255, 255, 255)
BLACK = (0, 0, 0, 255)

HARD_DRIVES = ""     # Phosphor "hard-drives"
ARROWS_DOWN_UP = ""  # Phosphor "arrows-down-up"

MASTER = 512


def draw_glyph(img, char, size, center, color):
    font = ImageFont.truetype(FONT, size)
    draw = ImageDraw.Draw(img)
    left, top, right, bottom = draw.textbbox((0, 0), char, font=font)
    x = center[0] - (right - left) / 2 - left
    y = center[1] - (bottom - top) / 2 - top
    draw.text((x, y), char, font=font, fill=color)


def make_master():
    img = Image.new("RGBA", (MASTER, MASTER), (0, 0, 0, 0))
    draw_glyph(img, HARD_DRIVES, 400, (236, 236), WHITE)
    # Badge: yellow disc (slightly larger than the glyph) with black arrows.
    radius = 170 / 2 + 30
    cx, cy = 380, 380
    ImageDraw.Draw(img).ellipse([cx - radius, cy - radius, cx + radius, cy + radius], fill=YELLOW)
    draw_glyph(img, ARROWS_DOWN_UP, 170, (cx, cy), BLACK)
    return img


def main():
    master = make_master()
    outputs = {
        os.path.join("assets", "images", "netshares.png"): 100,
        os.path.join("assets", "images", "netshares_100.png"): 100,
        os.path.join("assets", "images", "netshares_80.png"): 80,
        os.path.join("assets", "store", "icon.png"): 256,
    }
    for relative, size in outputs.items():
        path = os.path.join(ROOT, relative)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        master.resize((size, size), Image.LANCZOS).save(path, optimize=True)
        print(f"{relative}: {size}x{size}")


if __name__ == "__main__":
    main()
