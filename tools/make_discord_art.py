#!/usr/bin/env python3
"""Draws the Discord Rich Presence art into docs/discord/, all 1024 x 1024 PNG as Discord asks.

- logo.png: the launcher's flaming basketball (tools/make_icon.py), as a full square: Discord
  rounds or circles it itself. The app's icon in the Developer Portal and the Rich Presence
  asset `logo`, the large image in every state.
- online.png, roadtrip.png, mod.png: small badges for the corner of the large image (Discord
  shows them as a circle): an online match, a Road Trip challenge, a mod running.

All of it is the project's own art; none of the game's. Needs Pillow.
Run from anywhere: python tools/make_discord_art.py
"""
import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_icon  # noqa: E402

REPO = make_icon.REPO
OUT = os.path.join(REPO, "docs", "discord")
N = make_icon.N
SS = 2  # badges are drawn at twice the size and scaled down, for smooth edges

LOGO_SCALE = 0.86  # room around the flames, so a circle crop keeps their tips


def logo():
    """The icon's flames and ball, a little smaller and centred, on its tile gradient edge to edge."""
    square = make_icon.vertical_gradient((N, N), make_icon.TILE_STOPS)
    art = make_icon.draw(tile=False)
    box = art.getchannel("A").point([0] * 25 + [255] * 231).getbbox()  # past the faintest glow
    art = art.crop(box)
    size = (round(art.width * LOGO_SCALE), round(art.height * LOGO_SCALE))
    art = art.resize(size, Image.Resampling.LANCZOS)
    square.alpha_composite(art, ((N - size[0]) // 2, (N - size[1]) // 2))
    return square


def badge(top, bottom, glyph):
    """A filled circle with a white glyph. glyph(draw, n) draws in white on an L image of size n."""
    n = N * SS
    img = make_icon.vertical_gradient((n, n), [(0, top), (1, bottom)])
    mark = Image.new("L", (n, n), 0)
    glyph(ImageDraw.Draw(mark), n)
    white = Image.new("RGBA", (n, n), (255, 255, 255, 255))
    img.paste(white, (0, 0), mark)
    circle = Image.new("L", (n, n), 0)
    ImageDraw.Draw(circle).ellipse((0, 0, n - 1, n - 1), fill=255)
    img.putalpha(ImageChops.multiply(img.getchannel("A"), circle))
    return img.resize((N, N), Image.Resampling.LANCZOS)


def online_glyph(d, n):
    """A broadcast mark: a dot with three arcs over it."""
    cx, cy = n * 0.5, n * 0.64
    r = n * 0.065
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=255)
    w = round(n * 0.062)
    for k in (0.19, 0.31, 0.43):
        R = n * k
        d.arc((cx - R, cy - R, cx + R, cy + R), 225, 315, fill=255, width=w)
    # round the arcs' ends
    for k in (0.19, 0.31, 0.43):
        R = n * k - w / 2
        for a in (225, 315):
            x = cx + R * math.cos(math.radians(a))
            y = cy + R * math.sin(math.radians(a))
            d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=255)


def roadtrip_glyph(d, n):
    """A map pin."""
    cx, cy, R = n * 0.5, n * 0.42, n * 0.2
    tip = n * 0.8
    # the pin's sides meet the circle where tangents from the tip touch it
    dist = tip - cy
    a = math.asin(R / dist)
    tx = R * math.cos(a)
    ty = R * math.sin(a)
    d.ellipse((cx - R, cy - R, cx + R, cy + R), fill=255)
    d.polygon([(cx - tx, cy + ty), (cx + tx, cy + ty), (cx, tip)], fill=255)
    hole = R * 0.42
    d.ellipse((cx - hole, cy - hole, cx + hole, cy + hole), fill=0)


def mod_glyph(d, n):
    """A puzzle piece: a square with a knob on top and on the right, a notch on the left."""
    s = n * 0.36
    x0, y0 = n * 0.5 - s / 2 - n * 0.03, n * 0.5 - s / 2 + n * 0.05
    d.rounded_rectangle((x0, y0, x0 + s, y0 + s), radius=n * 0.03, fill=255)
    k = n * 0.075
    d.ellipse((x0 + s / 2 - k, y0 - k * 1.55, x0 + s / 2 + k, y0 + k * 0.45), fill=255)
    d.ellipse((x0 + s - k * 0.45, y0 + s / 2 - k, x0 + s + k * 1.55, y0 + s / 2 + k), fill=255)
    d.ellipse((x0 - k * 0.45, y0 + s / 2 - k * 0.9, x0 + k * 1.35, y0 + s / 2 + k * 0.9), fill=0)


def main():
    os.makedirs(OUT, exist_ok=True)
    art = {
        "logo": logo(),
        "online": badge((60, 200, 120, 255), (20, 130, 80, 255), online_glyph),
        "roadtrip": badge((255, 170, 50, 255), (220, 90, 20, 255), roadtrip_glyph),
        "mod": badge((150, 100, 255, 255), (90, 50, 200, 255), mod_glyph),
    }
    for key, img in art.items():
        path = os.path.join(OUT, key + ".png")
        img.save(path, optimize=True)
        print("wrote", path)


if __name__ == "__main__":
    main()
