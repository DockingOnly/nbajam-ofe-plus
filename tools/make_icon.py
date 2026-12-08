#!/usr/bin/env python3
"""Draws launcher/launcher.ico: a basketball on fire, on a dark rounded tile.

Drawn at 1024 px and scaled down for each icon size, so the small sizes stay smooth.
Needs Pillow. Run from anywhere: python tools/make_icon.py
"""
import math
import os

from PIL import Image, ImageChops, ImageDraw, ImageFilter

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
N = 1024


def lerp(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def vertical_gradient(size, stops):
    """stops: [(offset, (r, g, b, a)), ...] top to bottom."""
    w, h = size
    img = Image.new("RGBA", size)
    px = img.load()
    assert px is not None
    for y in range(h):
        t = y / (h - 1)
        c = stops[-1][1]
        for i in range(len(stops) - 1):
            (o0, c0), (o1, c1) = stops[i], stops[i + 1]
            if o0 <= t <= o1:
                c = lerp(c0, c1, (t - o0) / (o1 - o0) if o1 > o0 else 0)
                break
        for x in range(w):
            px[x, y] = c
    return img


def flame_mask():
    """Three tongues of flame rising from behind the ball."""
    m = Image.new("L", (N, N), 0)
    d = ImageDraw.Draw(m)
    for cx, top, half in ((330, 120, 150), (520, 30, 190), (720, 150, 150)):
        pts = []
        for i in range(41):
            t = i / 40
            y = top + t * (640 - top)
            # a flame tongue: narrow tip, full belly, with a sideways flick
            width = half * math.sin(math.pi * min(1.0, t * 1.15)) ** 0.8
            flick = 40 * math.sin(t * math.pi * 1.5) * (1 - t)
            pts.append((cx + flick - width, y))
        for i in range(40, -1, -1):
            t = i / 40
            y = top + t * (640 - top)
            width = half * math.sin(math.pi * min(1.0, t * 1.15)) ** 0.8
            flick = 40 * math.sin(t * math.pi * 1.5) * (1 - t)
            pts.append((cx + flick + width, y))
        d.polygon(pts, fill=255)
    return m.filter(ImageFilter.GaussianBlur(6))


TILE_STOPS = [(0, (58, 22, 16, 255)), (0.55, (24, 12, 16, 255)), (1, (10, 8, 14, 255))]


def draw(tile=True):
    """The icon at N px. tile=False leaves out the tile: the flames and ball on transparent."""
    img = Image.new("RGBA", (N, N), (0, 0, 0, 0))

    # Tile: arena-at-night, warm at the top
    tile_mask = Image.new("L", (N, N), 0)
    ImageDraw.Draw(tile_mask).rounded_rectangle((0, 0, N - 1, N - 1), radius=220, fill=255)
    if tile:
        img.paste(vertical_gradient((N, N), TILE_STOPS), (0, 0), tile_mask)

    # Flames, with a glow
    flames = flame_mask()
    fire = vertical_gradient((N, N), [(0, (255, 226, 130, 255)), (0.35, (255, 150, 30, 255)),
                                      (0.65, (232, 52, 28, 255)), (1, (180, 20, 20, 255))])
    glow = Image.new("RGBA", (N, N), (255, 110, 30, 0))
    glow.putalpha(flames.filter(ImageFilter.GaussianBlur(40)).point(lambda v: v * 0.7))
    img = Image.alpha_composite(img, glow)
    fire_layer = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    fire_layer.paste(fire, (0, 0), flames)
    img = Image.alpha_composite(img, fire_layer)

    # The ball
    cx, cy, r = 512, 600, 300
    ball_mask = Image.new("L", (N, N), 0)
    ImageDraw.Draw(ball_mask).ellipse((cx - r, cy - r, cx + r, cy + r), fill=255)
    ball = Image.new("RGBA", (N, N))
    bp = ball.load()
    assert bp is not None
    lx, ly = cx - 110, cy - 130   # light from the upper left
    for y in range(cy - r, cy + r + 1):
        for x in range(cx - r, cx + r + 1):
            dist = math.hypot(x - lx, y - ly) / (r * 1.6)
            bp[x, y] = lerp((255, 168, 92, 255), (170, 52, 14, 255), min(1.0, dist))
    shadow = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    ImageDraw.Draw(shadow).ellipse((cx - r + 10, cy - r + 24, cx + r + 10, cy + r + 24), fill=(0, 0, 0, 150))
    img = Image.alpha_composite(img, shadow.filter(ImageFilter.GaussianBlur(24)))
    ball_layer = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    ball_layer.paste(ball, (0, 0), ball_mask)

    # Seams, clipped to the ball
    seams = Image.new("L", (N, N), 0)
    sd = ImageDraw.Draw(seams)
    w = 22
    sd.line((cx, cy - r, cx, cy + r), fill=255, width=w)
    sd.line((cx - r, cy, cx + r, cy), fill=255, width=w)
    sd.arc((cx - r - 330, cy - r, cx - r + 230, cy + r), -54, 54, fill=255, width=w)
    sd.arc((cx + r - 230, cy - r, cx + r + 330, cy + r), 126, 234, fill=255, width=w)
    seams = ImageChops.multiply(seams, ball_mask)
    seam_layer = Image.new("RGBA", (N, N), (52, 18, 6, 255))
    seam_layer.putalpha(seams)
    ball_layer = Image.alpha_composite(ball_layer, seam_layer)
    img = Image.alpha_composite(img, ball_layer)

    # Keep everything inside the tile
    if tile:
        img.putalpha(ImageChops.multiply(img.getchannel("A"), tile_mask))
    return img


def main():
    big = draw()
    sizes = [256, 128, 64, 48, 32, 24, 16]
    out = os.path.join(REPO, "launcher", "launcher.ico")
    big.resize((256, 256), Image.Resampling.LANCZOS).save(out, sizes=[(s, s) for s in sizes])
    print("wrote", out)


if __name__ == "__main__":
    main()
