#!/usr/bin/env python3
"""Draws docs/discord/invite.png: the Rich Presence Invite Image in Discord's Developer Portal.

Discord shows it as the banner on chat invites; the portal takes exactly 1024 x 576 (16:9), PNG,
under 10 MB. A night arena with spotlights and crowd lights, a glossy court in perspective, and
the logo (docs/discord/logo.png) over centre court, its fire glowing on the scene. The arena and
court are drawn here at 2x and scaled down; seeded, so it comes out the same every run.
Needs Pillow and NumPy. Run from anywhere: python tools/make_discord_invite.py
"""
import math
import os

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

W, H = 2048, 1152
HORIZON = 780
LS, LY = 1060, 40  # the logo: size and top, centred across
BX, BY = 1024, 620  # the logo's ball, where the glow and the court's centre circle go
rng = np.random.default_rng(23)
LOGO = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "docs", "discord",
                    "logo.png")
YY, XX = np.mgrid[0:H, 0:W].astype(np.float32)


def arr(img):
    return np.asarray(img.convert("RGB"), dtype=np.float32) / 255.0


def mask_arr(img):
    return np.asarray(img, dtype=np.float32) / 255.0


def to_img(a):
    return Image.fromarray((np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8))


def col(rgb):
    return np.array(rgb, np.float32) / 255.0


def ramp(t, stops):
    out = np.zeros(t.shape + (3,), np.float32)
    for c in range(3):
        out[..., c] = np.interp(t, [s[0] for s in stops], [s[1][c] / 255 for s in stops])
    return out


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0, 1)
    return t * t * (3 - 2 * t)


def radial(cx, cy, rx, ry, power=2.0):
    d = np.sqrt(((XX - cx) / rx) ** 2 + ((YY - cy) / ry) ** 2)
    return np.clip(1 - d, 0, 1) ** power


def add(img, m, color, amount):
    return img + m[..., None] * col(color) * amount


def drawn(draw_fn, blur=0, size=(W, H)):
    m = Image.new("L", size, 0)
    draw_fn(ImageDraw.Draw(m))
    if blur:
        m = m.filter(ImageFilter.GaussianBlur(blur))
    return mask_arr(m)


def noise(cells_x, cells_y, size=(W, H)):
    """Smooth value noise, -1..1: a random grid scaled up bicubically."""
    g = rng.normal(0, 1, (cells_y, cells_x)).astype(np.float32)
    return np.asarray(Image.fromarray(g).resize(size, Image.Resampling.BICUBIC)) / 1.2


def fbm(base_x, base_y, octaves=5, size=(W, H)):
    out = np.zeros((size[1], size[0]), np.float32)
    amp, total = 1.0, 0.0
    for o in range(octaves):
        out += amp * noise(int(base_x * 2 ** o) + 2, int(base_y * 2 ** o) + 2, size)
        total += amp
        amp *= 0.55
    return out / total


def perspective_coeffs(dst, src):
    a = []
    for (x, y), (u, v) in zip(dst, src):
        a.append([x, y, 1, 0, 0, 0, -u * x, -u * y])
        a.append([0, 0, 0, x, y, 1, -v * x, -v * y])
    b = np.array([c for p in src for c in p], np.float64)
    return np.linalg.solve(np.array(a, np.float64), b).tolist()


# --- the arena ---------------------------------------------------------------------------------

def background():
    ys = YY[:, :1] / H
    img = ramp(np.broadcast_to(ys, (H, W)),
               [(0, (6, 6, 18)), (0.42, (16, 10, 26)), (HORIZON / H, (44, 16, 18)), (1, (20, 8, 8))])
    img = add(img, radial(330, 60, 1150, 760, 1.5), (50, 90, 220), 0.40)   # cool roof light
    img = add(img, radial(BX, BY, 1250, 900, 1.7), (255, 70, 20), 0.42)    # the fire's glow
    img = add(img, radial(BX, BY + 40, 560, 520, 2.0), (255, 160, 60), 0.35)

    for x_top, x_bot, half, amt in ((560, 260, 120, 0.09), (930, 1080, 150, 0.10),
                                    (1460, 1530, 190, 0.15), (1900, 2200, 130, 0.08)):
        beam = drawn(lambda d: d.polygon([(x_top - 12, -20), (x_top + 12, -20),
                                         (x_bot + half, HORIZON), (x_bot - half, HORIZON)],
                                        fill=255), 34)
        img = add(img, beam * np.linspace(1.0, 0.2, H)[:, None], (255, 228, 196), amt)

    for count, rmin, rmax, blur, amt in ((80, 12, 28, 10, 0.26), (170, 4, 10, 3, 0.40)):
        layer = Image.new("RGB", (W, H), 0)
        d = ImageDraw.Draw(layer)
        for _ in range(count):
            x, y = rng.uniform(-40, W + 40), rng.uniform(250, HORIZON - 40)
            r = rng.uniform(rmin, rmax)
            warm = rng.random()
            c = (255, int(150 + 90 * warm), int(60 + 150 * warm)) if rng.random() < 0.72 else (120, 165, 255)
            k = rng.uniform(0.3, 1.0)
            d.ellipse((x - r, y - r, x + r, y + r), fill=tuple(int(v * k) for v in c))
        img = img + arr(layer.filter(ImageFilter.GaussianBlur(blur))) * amt
    img = add(img, np.clip(1 - np.abs(YY - HORIZON) / 110.0, 0, 1) ** 2, (255, 120, 60), 0.16)
    return img


# --- the court ---------------------------------------------------------------------------------

def floor_texture():
    tw, th = 2400, 2400
    pw = 42
    planks = np.zeros((th, tw, 3), np.float32)
    base = col((196, 120, 60))
    for i in range(tw // pw + 1):
        tone, hue = rng.uniform(0.84, 1.08), rng.uniform(-0.035, 0.035)
        planks[:, i * pw:(i + 1) * pw] = base * tone + np.array([hue, hue * 0.5, -hue], np.float32)
    grain = rng.normal(0, 1, (th // 50, tw)).astype(np.float32)
    grain = np.asarray(Image.fromarray(grain).resize((tw, th), Image.Resampling.BICUBIC))
    planks *= (1 + 0.06 * grain)[..., None]
    planks[:, ::pw] *= 0.6
    tex = to_img(planks)
    lines = Image.new("L", (tw, th), 0)
    d = ImageDraw.Draw(lines)
    cx, cy = tw / 2, th * 0.36
    for r in (330, 120):
        d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=255, width=20)
    d.line((0, cy, tw, cy), fill=255, width=20)
    tex.paste(Image.new("RGB", (tw, th), (245, 236, 220)), (0, 0), lines.point(lambda v: v * 0.9))
    return tex


def floor(img):
    tex = floor_texture()
    tw, th = tex.size
    shift = BX - W / 2 - 60   # the centre circle under the ball
    dst = [(-650 + shift, HORIZON), (W + 650 + shift, HORIZON), (W + 2700 + shift, H), (-2700 + shift, H)]
    warped = tex.transform((W, H), Image.Transform.PERSPECTIVE,
                           perspective_coeffs(dst, [(0, 0), (tw, 0), (tw, th), (0, th)]),
                           Image.Resampling.BICUBIC)
    f = arr(warped)
    depth = np.clip((YY[:, :1] - HORIZON) / (H - HORIZON), 0, 1)
    light = 0.20 + 1.0 * radial(BX - 60, 900, 1050, 300, 1.2) + 0.2 * depth
    f = f * light[..., None] * (0.3 + 0.7 * depth ** 0.6)[..., None]
    # varnish: the scene above, mirrored and softened
    refl = np.zeros_like(img)
    refl[HORIZON:] = img[2 * HORIZON - H:HORIZON][::-1]
    refl = arr(to_img(refl).filter(ImageFilter.GaussianBlur(9)))
    f = f + refl * (0.62 * (1 - depth) ** 1.4)[..., None]
    # the ball's shadow, soft: it's in the air
    shade = drawn(lambda d: d.ellipse((BX - 230, 910, BX + 170, 966), fill=255), 26)
    f = f * (1 - 0.62 * shade)[..., None]
    soft = np.clip((YY - HORIZON) / 5.0, 0, 1)[..., None]
    return img * (1 - soft) + f * soft


# --- the logo ----------------------------------------------------------------------------------

def logo(img):
    """docs/discord/logo.png over the arena. The logo sits on black: its ball, banner and OFE+
    go on solid, and everything else (the flames and embers) is screened in, so the black drops
    out and the fire glows over the scene."""
    src = Image.open(LOGO).convert("RGB").resize((LS, LS), Image.Resampling.LANCZOS)
    fg = np.zeros_like(img)
    x0, y0 = (W - LS) // 2, LY
    fg[y0:y0 + LS, x0:x0 + LS] = arr(src)
    k = LS / 1024  # the shapes below are measured on the 1024 px logo

    def solid(d):
        d.ellipse((x0 + 205 * k, y0 + 255 * k, x0 + 820 * k, y0 + 870 * k), fill=255)   # the ball
        d.polygon([(x0 + x * k, y0 + y * k) for x, y in                                # the banner,
                   ((66, 478), (250, 428), (512, 400), (774, 428), (958, 478),          # arched on top
                    (958, 700), (66, 700))], fill=255)
        d.rectangle((x0 + 270 * k, y0 + 712 * k, x0 + 760 * k, y0 + 835 * k), fill=255)  # OFE+
    core = drawn(solid, 10)[..., None]
    under = img * (1 - core)             # the arena, cut away under the solid parts
    return 1 - (1 - under) * (1 - fg)    # screen: black adds nothing



def finish(img):
    v = radial(W * 0.52, H * 0.46, W * 0.80, H * 0.98, 0.85)
    img = img * (0.40 + 0.60 * v)[..., None]
    img = 1 - np.exp(-img * 1.4)
    img = img / (1 - math.exp(-1.4))
    img = img + rng.normal(0, 0.011, img.shape).astype(np.float32)
    return to_img(img)


def main():
    import os
    out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "docs", "discord",
                       "invite.png")
    img = background()
    img = floor(img)
    img = logo(img)
    finish(img).resize((1024, 576), Image.Resampling.LANCZOS).save(out, optimize=True)
    print("wrote", out)


if __name__ == "__main__":
    main()
