#!/usr/bin/env python3
# make_media.py - the dashboard's store art (media/*.png, PLATFORM_PLAN 4a
# sizes), derived from the pinstant brand master artwork in the console
# project (design/pinstant-ds/assets/Logos, used unmodified: only scaled and
# placed on the design-system colours) and its type face (src/ui/fonts,
# Plus Jakarta Sans, OFL).
#   python art/make_media.py [path/to/Pi400ConsoleProject]
# The output is committed; pin build does not run this.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
import sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)
CONSOLE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else APP)
LOGOS = os.path.join(CONSOLE, 'design', 'pinstant-ds', 'assets', 'Logos')
FONT = os.path.join(CONSOLE, 'src', 'ui', 'fonts', 'PlusJakartaSans[wght].ttf')
OUT = os.path.join(APP, 'media')

VOID = (0x0D, 0x0B, 0x10)          # tokens: void, carbon, raspberry light/core/deep
CARBON = (0x17, 0x14, 0x1C)
R_LIGHT = (0xC5, 0x5A, 0x81)
R_CORE = (0xA3, 0x22, 0x58)
R_DEEP = (0x69, 0x15, 0x36)


def font(size, weight=800):
    f = ImageFont.truetype(FONT, size)
    try:
        f.set_variation_by_axes([weight])
    except Exception:
        pass
    return f


def vgrad(w, h, stops):
    """Vertical gradient through (pos 0..1, rgb) stops."""
    img = Image.new('RGB', (w, h))
    px = img.load()
    for y in range(h):
        t = y / max(1, h - 1)
        for i in range(len(stops) - 1):
            p0, c0 = stops[i]
            p1, c1 = stops[i + 1]
            if p0 <= t <= p1:
                k = (t - p0) / (p1 - p0) if p1 > p0 else 0
                c = tuple(int(c0[j] + (c1[j] - c0[j]) * k) for j in range(3))
                break
        for x in range(w):
            px[x, y] = c
    return img


def glow(w, h, cx, cy, r, color, alpha):
    """Soft raspberry glow layer (RGBA)."""
    layer = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=color + (alpha,))
    return layer.filter(ImageFilter.GaussianBlur(r * 0.45))


def fit(img, box):
    """Scale img to fit inside box (w, h), keeping the aspect."""
    k = min(box[0] / img.width, box[1] / img.height)
    return img.resize((max(1, round(img.width * k)), max(1, round(img.height * k))), Image.LANCZOS)


def dark_canvas(w, h, gx, gy, gr):
    img = Image.new('RGBA', (w, h), VOID + (255,))
    img.alpha_composite(glow(w, h, gx, gy, gr, R_CORE, 150))
    img.alpha_composite(glow(w, h, gx, gy, gr * 0.45, R_LIGHT, 70))
    return img


def save(img, name):
    os.makedirs(OUT, exist_ok=True)
    p = os.path.join(OUT, name)
    img.save(p, optimize=True)
    print(f'  {name} {img.width}x{img.height} {img.mode}')


def main():
    icon = Image.open(os.path.join(LOGOS, 'pinstant-icon.png')).convert('RGBA')
    sym = Image.open(os.path.join(LOGOS, 'pinstant-symbol-white.png')).convert('RGBA')

    # icon 512x512, opaque (the UI rounds the corners): the brand gradient
    # full bleed with the white symbol, 20% clear space.
    ic = vgrad(512, 512, [(0, R_LIGHT), (0.45, R_CORE), (1, R_DEEP)]).convert('RGBA')
    s = fit(sym, (int(512 * 0.6), int(512 * 0.6)))
    ic.alpha_composite(s, ((512 - s.width) // 2, (512 - s.height) // 2))
    save(ic.convert('RGB'), 'icon.png')

    # hero 1920x620, opaque, no logo or text: void with a raspberry glow in
    # the right two-thirds.
    he = dark_canvas(1920, 620, 1380, 330, 520)
    he.alpha_composite(glow(1920, 620, 1700, 80, 260, R_LIGHT, 60))
    save(he.convert('RGB'), 'hero.png')

    # logo (transparent, trimmed): white symbol + "Dashboard" wordmark.
    f = font(200)
    text = 'Dashboard'
    tb = f.getbbox(text)
    s = fit(sym, (1000, 260))
    gap = 60
    w = s.width + gap + (tb[2] - tb[0])
    h = max(s.height, tb[3] - tb[1])
    lo = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    lo.alpha_composite(s, (0, (h - s.height) // 2))
    ImageDraw.Draw(lo).text((s.width + gap - tb[0], (h - (tb[3] - tb[1])) // 2 - tb[1]), text, font=f, fill=(255, 255, 255, 255))
    lo = lo.crop(lo.getbbox())
    if lo.width > 1280 or lo.height > 400:
        lo = fit(lo, (1280, 400))
    save(lo, 'logo.png')

    # card 1280x720: the icon over the glow, with the title.
    ca = dark_canvas(1280, 720, 640, 300, 420)
    i = fit(icon, (300, 300))
    ca.alpha_composite(i, ((1280 - i.width) // 2, 130))
    d = ImageDraw.Draw(ca)
    f = font(64)
    t = 'Pinstant Dashboard'
    tw = d.textlength(t, font=f)
    d.text(((1280 - tw) / 2, 500), t, font=f, fill=(255, 255, 255))
    save(ca.convert('RGB'), 'card.png')

    # cover 600x900.
    co = dark_canvas(600, 900, 300, 360, 380)
    i = fit(icon, (300, 300))
    co.alpha_composite(i, ((600 - i.width) // 2, 200))
    d = ImageDraw.Draw(co)
    for txt, size, y, col in (('Pinstant', 64, 580, (255, 255, 255)), ('Dashboard', 44, 660, R_LIGHT)):
        f = font(size)
        tw = d.textlength(txt, font=f)
        d.text(((600 - tw) / 2, y), txt, font=f, fill=col)
    save(co.convert('RGB'), 'cover.png')


if __name__ == '__main__':
    main()
