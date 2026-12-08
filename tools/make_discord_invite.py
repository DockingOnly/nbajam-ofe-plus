#!/usr/bin/env python3
"""Draws docs/discord/invite.png: the Rich Presence Invite Image in Discord's Developer Portal.

Discord shows it as the banner on chat invites; the portal takes exactly 1024 x 576 (16:9), PNG,
under 10 MB. A night arena with spotlights and crowd lights, a glossy court in perspective, the
ball on fire over centre court, and the title. All drawn here (the project's own art, none of
the game's); drawn at 2x and scaled down. Seeded, so it comes out the same every run.
Needs Pillow and NumPy. Run from anywhere: python tools/make_discord_invite.py
"""
import math

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

W, H = 2048, 1152
HORIZON = 780
BX, BY, BR = 1530, 500, 232  # the ball: centre and radius
FONTS = "C:/Windows/Fonts/"
rng = np.random.default_rng(23)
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


# --- the ball on fire --------------------------------------------------------------------------

def fire_field():
    """Flame intensity 0..1 around the ball: tongues rising and leaning back (the ball flies right)."""
    u = (XX - BX) / BR
    v = (BY - YY) / BR                     # up is positive
    lean = 0.22
    warp = fbm(9, 4, octaves=3)
    us = u + lean * np.clip(v, 0, None) + 0.24 * warp * np.clip(v + 0.3, 0, None)  # lean and lick
    top = 2.7
    width = np.where(v > 0, 1.32 * np.clip(1 - v / top, 0, 1) ** 0.6,
                     np.sqrt(np.clip(1 - (v / 1.1) ** 2, 0, 1)) * 1.14)
    env = np.clip(1 - (us / np.maximum(width, 1e-3)) ** 2, 0, 1)
    env *= smoothstep(-0.9, -0.05, v)      # nothing under the ball
    # turbulence stretched upward: big tongues plus flicker
    n1 = fbm(24, 4)
    n2 = fbm(56, 10, octaves=3)
    n3 = fbm(110, 22, octaves=2)
    turb = 0.5 * n1 + 0.32 * n2 + 0.18 * n3
    heat = env ** 0.9 * (0.78 + 1.05 * turb) - 0.05 * np.clip(v, 0, None)
    # a hot core hugging the top of the ball
    shell = np.sqrt(u * u + (v * 0.95) ** 2)
    heat += 0.24 * smoothstep(1.3, 1.0, shell) * smoothstep(0.0, 0.6, v)
    return smoothstep(0.28, 0.98, heat)


FIRE_RAMP = [(0, (0, 0, 0)), (0.18, (110, 8, 4)), (0.42, (225, 55, 10)), (0.65, (255, 140, 25)),
             (0.85, (255, 215, 100)), (1, (255, 250, 225))]


def ball(img):
    dx, dy = (XX - BX) / BR, (YY - BY) / BR
    rr = dx * dx + dy * dy
    inside = smoothstep(1.0, 0.985, np.sqrt(rr))    # anti-aliased edge
    nz = np.sqrt(np.clip(1 - rr, 0, 1))
    n = np.stack([dx, dy, nz], -1)

    # the ball's own orientation, so the seams sit at a lively 3/4 angle
    def rot(ax, ay, az):
        cx, sx, cy, sy, cz, sz = (math.cos(ax), math.sin(ax), math.cos(ay), math.sin(ay),
                                  math.cos(az), math.sin(az))
        rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
        ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
        rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
        return (rz @ ry @ rx).astype(np.float32)

    m = rot(math.radians(-24), math.radians(38), math.radians(-28))
    p = n @ m                               # surface point in the ball's own frame
    w = 0.024
    d_seam = np.minimum.reduce([np.abs(p[..., 1]), np.abs(p[..., 0]),
                                np.abs(np.abs(p[..., 0]) - 0.64) / 0.77])
    seam = smoothstep(w, w * 0.45, d_seam)
    groove = smoothstep(w * 3.2, w, d_seam) * (1 - seam)

    # pebbled leather
    peb = noise(700, 394) * 0.5 + noise(1400, 788) * 0.5
    key = np.array([-0.55, -0.62, 0.56], np.float32)
    key /= np.linalg.norm(key)
    diffuse = np.clip(n @ key, 0, 1)
    half = key + np.array([0, 0, 1], np.float32)
    half /= np.linalg.norm(half)
    spec = np.clip(n @ half, 0, 1) ** 28 * 0.35
    rim = (1 - nz) ** 2.6
    fire_side = np.clip(-dy * 0.8 - dx * 0.35 + 0.4, 0, 1)   # the flames light it from above-left

    leather = ramp(diffuse, [(0, (52, 15, 5)), (0.45, (156, 52, 14)), (0.8, (214, 92, 28)), (1, (246, 132, 58))])
    leather *= (1 + 0.05 * peb)[..., None]
    leather += spec[..., None] * col((255, 230, 200)) * (1 + 0.5 * peb[..., None])
    leather *= (1 - 0.35 * groove)[..., None]
    leather = leather * (1 - seam[..., None]) + col((30, 12, 6)) * seam[..., None]
    leather += (rim * (0.30 + 0.9 * fire_side))[..., None] * col((255, 140, 45)) * 0.75
    leather += (0.15 * fire_side * diffuse)[..., None] * col((255, 120, 40)) * 0.35
    return img * (1 - inside[..., None]) + leather * inside[..., None], inside


def fire_and_ball(img):
    f = fire_field()
    fire_rgb = ramp(f, FIRE_RAMP)
    glow = to_img(f).filter(ImageFilter.GaussianBlur(55))
    img = add(img, mask_arr(glow), (255, 90, 25), 0.75)                    # light thrown around
    img = img + fire_rgb * 1.0                                                # flames behind
    img, inside = ball(img)
    # flames licking over the ball's top edge
    edge = (smoothstep(0.70, 0.99, np.sqrt(((XX - BX) / BR) ** 2 + ((YY - BY) / BR) ** 2))
            * smoothstep(BY + BR * 0.35, BY - BR * 0.25, YY))
    img = img + fire_rgb * (inside * edge * 0.6)[..., None]
    # embers rising off the flames
    layer = Image.new("RGB", (W, H), 0)
    d = ImageDraw.Draw(layer)
    for _ in range(85):
        a = math.radians(rng.uniform(70, 215))
        dist = BR * rng.uniform(1.05, 2.5)
        x = BX + math.cos(a) * dist - 0.3 * BR * rng.uniform(0, 2) + rng.normal(0, 25)
        y = BY - abs(math.sin(a)) * dist * 1.05 - rng.uniform(0, 90)
        r = rng.uniform(1.8, 5.5) * (1.3 - dist / (BR * 3.2))
        c = (255, int(rng.uniform(150, 235)), int(rng.uniform(40, 110)))
        d.ellipse((x - r, y - r * 2.2, x + r, y + r * 2.2), fill=c)
    img = img + arr(layer.filter(ImageFilter.GaussianBlur(6))) * 1.3 + arr(layer.filter(ImageFilter.GaussianBlur(1.2)))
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


# --- the title ---------------------------------------------------------------------------------

def text_mask(text, font, xy, stroke=0):
    m = Image.new("L", (W, H), 0)
    ImageDraw.Draw(m).text(xy, text, font=font, fill=255, stroke_width=stroke, stroke_fill=255)
    return m


def gradient_into(img, m, top, bottom, stops):
    t = np.clip((YY - top) / (bottom - top), 0, 1)
    m = mask_arr(m)[..., None]
    return img * (1 - m) + ramp(t, stops) * m


def word(img, text, font, xy, stops, depth=16):
    box = ImageDraw.Draw(Image.new("L", (1, 1))).textbbox(xy, text, font=font)
    outline = text_mask(text, font, xy, stroke=11)
    fill = text_mask(text, font, xy)
    img = add(img, mask_arr(outline.filter(ImageFilter.GaussianBlur(46))), (255, 85, 20), 0.5)
    shadow = ImageChops.offset(outline, depth + 8, depth + 14).filter(ImageFilter.GaussianBlur(12))
    img = img * (1 - 0.8 * mask_arr(shadow))[..., None]
    # extruded sides, dark red fading to near black
    for i in range(depth, 0, -1):
        m = mask_arr(ImageChops.offset(outline, i, i))
        c = col((120, 22, 10)) * (0.35 + 0.65 * (1 - i / depth))
        img = img * (1 - m[..., None]) + c * m[..., None]
    o = mask_arr(outline)[..., None]
    img = img * (1 - o) + col((22, 8, 6)) * o
    return gradient_into(img, fill, box[1], box[3], stops)


def tracked(img, text, font, x, y, tracking, color):
    d = ImageDraw.Draw(Image.new("L", (1, 1)))
    m = Image.new("L", (W, H), 0)
    dm = ImageDraw.Draw(m)
    for ch in text:
        dm.text((x, y), ch, font=font, fill=255)
        x += d.textlength(ch, font=font) + tracking
    s = mask_arr(ImageChops.offset(m, 4, 6).filter(ImageFilter.GaussianBlur(5)))
    img = img * (1 - 0.75 * s)[..., None]
    mm = mask_arr(m)[..., None]
    return img * (1 - mm) + col(color) * mm, x


def title(img):
    x0 = 140
    img = word(img, "NBA JAM", ImageFont.truetype(FONTS + "seguibli.ttf", 205), (x0, 280),
               [(0, (255, 255, 255)), (0.55, (255, 246, 222)), (1, (255, 200, 135))], depth=12)
    img = word(img, "OFE+", ImageFont.truetype(FONTS + "seguibli.ttf", 300), (x0 + 6, 455),
               [(0, (255, 240, 150)), (0.38, (255, 165, 35)), (0.72, (242, 72, 20)), (1, (185, 24, 14))],
               depth=18)
    tag = ImageFont.truetype(FONTS + "bahnschrift.ttf", 60)
    try:
        tag.set_variation_by_name("Bold Condensed")
    except Exception:
        pass
    y = 870
    rule = drawn(lambda d: d.rectangle((x0 + 20, y - 30, x0 + 250, y - 21), fill=255))
    img = img * (1 - rule)[..., None] + rule[..., None] * col((255, 135, 35))
    img, _ = tracked(img, "GET IN THE GAME", tag, x0 + 20, y, 12, (255, 238, 214))
    return img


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
    img = fire_and_ball(img)
    img = floor(img)
    img = title(img)
    finish(img).resize((1024, 576), Image.Resampling.LANCZOS).save(out, optimize=True)
    print("wrote", out)


if __name__ == "__main__":
    main()
