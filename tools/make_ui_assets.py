#!/usr/bin/env python3
"""make_ui_assets.py - the dashboard's GPU assets, from the pinstant design system.

Generates (do not edit the outputs; run this script):
  src/ui/ui_atlas.c / .h   one alpha atlas, uploaded once as a mipmapped
                            texture and tinted by vertex colour:
      - Plus Jakarta Sans (src/ui/fonts, OFL) pre-rasterised at every size of
        the token type scale (tokens.json), with the token weight; italic 800
        for the wordmark; tabular figures as extra glyphs
      - the design-system icon set (components/bundle.js, 24px grid, 2.4px
        stroke, round caps/joins) rasterised at the sizes the UI uses
      - shapes: an anti-aliased disk (rounded corners, 9-sliced), a soft disk
        (glows, shadows) and a solid block
  src/ui/ui_logos.c / .h   the master logos (assets/Logos), pre-scaled with
                            a high-quality filter to the sizes the UI shows
                            them at (never stretched, never recoloured), RGBA

Needs Pillow + fontTools; node to read the icon set from bundle.js.
    python tools/make_ui_assets.py

SPDX-License-Identifier: MIT
"""
import io, json, math, os, re, subprocess, sys
from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
DS = os.path.join(ROOT, 'design', 'pinstant-ds')
FONT_DIR = os.path.join(ROOT, 'src', 'ui', 'fonts')
FONT_UPRIGHT = os.path.join(FONT_DIR, 'PlusJakartaSans[wght].ttf')
FONT_ITALIC = os.path.join(FONT_DIR, 'PlusJakartaSans-Italic[wght].ttf')
OUT_C = os.path.join(ROOT, 'src', 'ui', 'ui_atlas.c')
OUT_H = os.path.join(ROOT, 'src', 'ui', 'ui_atlas.h')
LOGO_C = os.path.join(ROOT, 'src', 'ui', 'ui_logos.c')
LOGO_H = os.path.join(ROOT, 'src', 'ui', 'ui_logos.h')
ATLAS_W = 2048
PAD = 3                      # around every cell (bilinear + a few mip levels)

# ---------------------------------------------------------------- characters
# glyph index: 0..94 = ASCII 32..126, 95..190 = Latin-1 0xA0..0xFF, then the
# extras below, then the ten tabular digits (TNUM0 + d).
EXTRAS = [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x2190, 0x2192, 0x2191, 0x2193, 0x00D7]
EXTRAS = [c for c in EXTRAS if not (0xA0 <= c <= 0xFF)]
CHARS = list(range(32, 127)) + list(range(0xA0, 0x100)) + EXTRAS
TNUM0 = len(CHARS)
NGLYPH = TNUM0 + 10
PUA = 0xF0000                # where the tabular digits are mapped for rendering

# ---------------------------------------------------------------- faces
tokens = json.load(open(os.path.join(DS, 'tokens.json'), encoding='utf-8'))
STYLE = {s['name']: s for g in tokens['type']['groups'] for s in g['styles']}


def tok(name):
    s = STYLE[name]
    size = int(float(s['fontSize'].replace('px', '')))
    lh = s['lineHeight']
    line = int(float(lh.replace('px', ''))) if lh.endswith('px') else int(round(float(lh) * size))
    track = s.get('letterSpacing', '0')
    track = int(round(float(track.replace('em', '')) * 1000)) if track.endswith('em') else 0
    return size, line, int(s['fontWeight']), s.get('fontStyle') == 'italic', track


# (C name, size, line, weight, italic, tracking 1/1000 em, charset)
FACES = []
for cname_, style, cs in [('WORDMARK', 'wordmark', 'wordmark'), ('DISPLAY', 'display', 'ascii'),
                          ('TITLE_1', 'title-1', 'full'), ('TITLE_2', 'title-2', 'full'),
                          ('TITLE_3', 'title-3', 'full'), ('BODY_LG', 'body-lg', 'full'),
                          ('LABEL', 'label', 'full'), ('BODY', 'body', 'full'),
                          ('CAPTION', 'caption', 'full')]:
    FACES.append((cname_,) + tok(style) + (cs,))
# Component variants from components/bundle.css that use a scale size with
# another weight or the wordmark at its top-bar size:
_, _, _, _, wm_track = tok('wordmark')
FACES.append(('WORDMARK_BAR', 34, 41, 800, True, wm_track, 'wordmark'))   # .ps-wordmark (top bar lockup)
cs_ = tok('caption')
FACES.append(('CAPTION_BOLD', cs_[0], cs_[1], 700, False, 0, 'full'))      # .ps-badge, .ps-key
bd_ = tok('body')
FACES.append(('BODY_BOLD', bd_[0], bd_[1], 700, False, 0, 'full'))         # rows, legends
FACES.append(('TAB', 26, 26, 700, False, 0, 'full'))                       # .ps-tab, .ps-tile-meta b
FACES.append(('TILE', 28, 34, 700, False, 0, 'full'))                      # .ps-tile-title, .ps-clock
FACES.append(('SHELF', 34, 40, 700, False, 0, 'full'))                     # .ps-shelf-h
FACES.append(('META', 20, 26, 500, False, 0, 'full'))                      # .ps-tile-meta span, .ps-row small, legends
FACES.append(('META_BOLD', 20, 26, 700, False, 0, 'full'))                 # .ps-stars, avatar initials
FACES.append(('KEY', 16, 16, 700, False, 0, 'full'))                       # .ps-key
FACES.append(('DIALOG', 48, 56, 700, False, 0, 'full'))                    # .ps-dialog h2
FACES.append(('ROW', 24, 32, 500, False, 0, 'full'))                       # .ps-row, details text
FACES.append(('STEP', 28, 36, 500, False, 0, 'full'))                      # sign-in steps (SignIn screen)
FACES.append(('CODE', 128, 140, 700, False, 80, 'code'))                   # sign-in code (SignIn screen)

CHARSETS = {
    'wordmark': set(map(ord, 'pinstant')) | {32},
    'ascii': set(range(32, 127)) | {0x2019, 0x2026},
    'code': set(map(ord, '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ- ')),
    'full': set(CHARS),
}

_font_cache = {}


def instance(italic, weight):
    """Static instance of the variable font at this weight; digits 0-9 also
    mapped (as PUA + d) to their tabular ('tnum') forms."""
    key = (italic, weight)
    if key in _font_cache:
        return _font_cache[key]
    vf = TTFont(FONT_ITALIC if italic else FONT_UPRIGHT)
    f = instancer.instantiateVariableFont(vf, {'wght': weight})
    cmap = f.getBestCmap()
    tn = {}
    gsub = f['GSUB'].table
    for fr in gsub.FeatureList.FeatureRecord:
        if fr.FeatureTag != 'tnum':
            continue
        for li in fr.Feature.LookupListIndex:
            for st in gsub.LookupList.Lookup[li].SubTable:
                m = getattr(st, 'mapping', None)
                if m is None and hasattr(st, 'ExtSubTable'):
                    m = getattr(st.ExtSubTable, 'mapping', None)
                if m:
                    tn.update(m)
    for t in f['cmap'].tables:
        if t.isUnicode() and t.format == 12:
            for d in range(10):
                g = cmap[ord('0') + d]
                t.cmap[PUA + d] = tn.get(g, g)
    if not any(t.format == 12 for t in f['cmap'].tables):
        from fontTools.ttLib.tables._c_m_a_p import CmapSubtable
        t12 = CmapSubtable.newSubtable(12)
        t12.platformID, t12.platEncID, t12.language = 3, 10, 0
        t12.cmap = dict(cmap)
        for d in range(10):
            g = cmap[ord('0') + d]
            t12.cmap[PUA + d] = tn.get(g, g)
        f['cmap'].tables.append(t12)
    buf = io.BytesIO()
    f.save(buf)
    data = buf.getvalue()
    _font_cache[key] = data
    return data


# ---------------------------------------------------------------- SVG icons
def bundle_icons():
    js = os.path.join(DS, 'components', 'bundle.js')
    code = ("global.window={};global.document={readyState:'loading',addEventListener(){}};"
            "require(process.argv[1]);process.stdout.write(JSON.stringify(window.Pinstant.icons));")
    out = subprocess.run(['node', '-e', code, js], capture_output=True, text=True, check=True).stdout
    return json.loads(out)


NUM = r'-?(?:\d+\.?\d*|\.\d+)(?:e-?\d+)?'


def path_subpaths(d):
    """SVG path data -> list of (points, closed) in user units (flattened)."""
    toks = re.findall(r'[A-Za-z]|' + NUM, d)
    i = 0
    subs = []
    cur = []
    x = y = sx = sy = 0.0
    lcx = lcy = None
    cmd = None

    def num():
        nonlocal i
        v = float(toks[i]); i += 1
        return v

    def flush(closed):
        nonlocal cur
        if len(cur) > 1:
            subs.append((cur, closed))
        cur = []

    while i < len(toks):
        if re.fullmatch(r'[A-Za-z]', toks[i]):
            cmd = toks[i]; i += 1
            if cmd in 'zZ':
                if cur:
                    cur.append((sx, sy))
                flush(True)
                x, y = sx, sy
                cur = [(x, y)]
                lcx = None
                continue
        rel = cmd.islower()
        c = cmd.upper()
        if c == 'M':
            nx, ny = num(), num()
            if rel: nx += x; ny += y
            if len(cur) > 1:
                flush(False)
            x, y = sx, sy = nx, ny
            cur = [(x, y)]
            cmd = 'l' if rel else 'L'
            lcx = None
        elif c == 'L':
            nx, ny = num(), num()
            if rel: nx += x; ny += y
            x, y = nx, ny; cur.append((x, y)); lcx = None
        elif c == 'H':
            nx = num(); x = nx + x if rel else nx; cur.append((x, y)); lcx = None
        elif c == 'V':
            ny = num(); y = ny + y if rel else ny; cur.append((x, y)); lcx = None
        elif c in 'CS':
            if c == 'C':
                x1, y1 = num(), num()
                if rel: x1 += x; y1 += y
            else:
                x1, y1 = (2 * x - lcx, 2 * y - lcy) if lcx is not None else (x, y)
            x2, y2, nx, ny = num(), num(), num(), num()
            if rel: x2 += x; y2 += y; nx += x; ny += y
            for k in range(1, 17):
                t = k / 16.0; u = 1 - t
                cur.append((u**3 * x + 3*u*u*t * x1 + 3*u*t*t * x2 + t**3 * nx,
                            u**3 * y + 3*u*u*t * y1 + 3*u*t*t * y2 + t**3 * ny))
            lcx, lcy = x2, y2
            x, y = nx, ny
        elif c == 'A':
            rx, ry, rot, large, sweep, nx, ny = num(), num(), num(), num(), num(), num(), num()
            if rel: nx += x; ny += y
            cur.extend(arc_points(x, y, rx, ry, rot, int(large), int(sweep), nx, ny))
            x, y = nx, ny; lcx = None
        else:
            raise SystemExit('unsupported path command ' + cmd)
    flush(False)
    return subs


def arc_points(x1, y1, rx, ry, phi, fa, fs, x2, y2):
    """SVG endpoint arc -> points (excluding the start)."""
    if rx == 0 or ry == 0 or (x1 == x2 and y1 == y2):
        return [(x2, y2)]
    cp, sp = math.cos(math.radians(phi)), math.sin(math.radians(phi))
    dx, dy = (x1 - x2) / 2, (y1 - y2) / 2
    x1p, y1p = cp * dx + sp * dy, -sp * dx + cp * dy
    rx, ry = abs(rx), abs(ry)
    lam = x1p**2 / rx**2 + y1p**2 / ry**2
    if lam > 1:
        rx *= math.sqrt(lam); ry *= math.sqrt(lam)
    num_ = rx*rx*ry*ry - rx*rx*y1p*y1p - ry*ry*x1p*x1p
    den = rx*rx*y1p*y1p + ry*ry*x1p*x1p
    co = math.sqrt(max(0.0, num_ / den)) * (-1 if fa == fs else 1)
    cxp, cyp = co * rx * y1p / ry, -co * ry * x1p / rx
    cx = cp * cxp - sp * cyp + (x1 + x2) / 2
    cy = sp * cxp + cp * cyp + (y1 + y2) / 2

    def ang(ux, uy, vx, vy):
        a = math.atan2(ux * vy - uy * vx, ux * vx + uy * vy)
        return a
    t1 = ang(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry)
    dt = ang((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry)
    if not fs and dt > 0: dt -= 2 * math.pi
    if fs and dt < 0: dt += 2 * math.pi
    n = max(4, int(abs(dt) / (math.pi / 24)))
    pts = []
    for k in range(1, n + 1):
        t = t1 + dt * k / n
        px_, py_ = rx * math.cos(t), ry * math.sin(t)
        pts.append((cp * px_ - sp * py_ + cx, sp * px_ + cp * py_ + cy))
    return pts


def render_icon(svg, size, stroke):
    """24-unit SVG body -> L image size x size. 8x supersampled."""
    SS = 8
    S = size * SS
    k = S / 24.0
    im = Image.new('L', (S, S), 0)
    d = ImageDraw.Draw(im)
    w = stroke * k
    for el in re.finditer(r'<(path|circle)([^>]*)/?>', svg):
        tag, attrs = el.group(1), el.group(2)
        fill = 'class="fill"' in attrs
        if tag == 'circle':
            cx = float(re.search(r'cx="([^"]+)"', attrs).group(1))
            cy = float(re.search(r'cy="([^"]+)"', attrs).group(1))
            r = float(re.search(r' r="([^"]+)"', attrs).group(1))
            subs = [([(cx + r * math.cos(t * math.pi / 48), cy + r * math.sin(t * math.pi / 48)) for t in range(97)], True)]
        else:
            subs = path_subpaths(re.search(r'd="([^"]+)"', attrs).group(1))
        for pts, closed in subs:
            sp = [(px_ * k, py_ * k) for px_, py_ in pts]
            if fill:
                d.polygon(sp, fill=255)
                continue
            # round caps + joins: thick segments plus a disk at every vertex
            for a, b in zip(sp, sp[1:]):
                d.line([a, b], fill=255, width=max(1, int(round(w))))
            for p in sp:
                d.ellipse([p[0] - w / 2, p[1] - w / 2, p[0] + w / 2, p[1] + w / 2], fill=255)
    return im.reduce(SS)


# The sizes icons are drawn at (README: 28 top bar, 18 badges, 44-48
# dialogs; plus hint keys, buttons and empty states).
ICON_SIZES = [18, 24, 28, 36, 48, 72]


# ---------------------------------------------------------------- shapes
def shape_disk(n, soft):
    im = Image.new('L', (n, n), 0)
    px = im.load()
    r = n / 2.0
    for y in range(n):
        for x in range(n):
            dd = math.hypot(x + 0.5 - r, y + 0.5 - r)
            if soft:   # gaussian-like falloff (glows, shadows)
                t = max(0.0, 1.0 - dd / r)
                a = t * t * (3 - 2 * t)
            else:
                a = min(1.0, max(0.0, r - dd + 0.5))
            px[x, y] = int(a * 255 + 0.5)
    return im


# ---------------------------------------------------------------- build
class Packer:
    def __init__(self, w):
        self.w = w; self.x = PAD; self.y = PAD; self.row = 0
    def place(self, w, h):
        if self.x + w + PAD > self.w:
            self.x = PAD; self.y += self.row + PAD; self.row = 0
        p = (self.x, self.y)
        self.x += w + PAD
        self.row = max(self.row, h)
        return p
    def height(self):
        return self.y + self.row + PAD


def main():
    cells = []                    # (key, image)
    # shapes
    shapes = [('DISK', shape_disk(128, False)), ('SOFT', shape_disk(128, True)), ('SOLID', Image.new('L', (16, 16), 255))]
    for n, im in shapes:
        cells.append((('shape', n), im))
    # icons
    icons = bundle_icons()
    icon_names = list(icons.keys())
    for name in icon_names:
        for sz in ICON_SIZES:
            stroke = 2.8 if sz <= 18 else 2.4          # .ps-badge .ps-ico { stroke-width: 2.8 }
            cells.append((('icon', name, sz), render_icon(icons[name], sz, stroke)))
    # glyphs
    faces_out = []
    for (cn, size, line, weight, italic, track, cs) in FACES:
        font = ImageFont.truetype(io.BytesIO(instance(italic, weight)), size)
        asc, desc = font.getmetrics()
        glyphs = []
        for gi in range(NGLYPH):
            c = CHARS[gi] if gi < TNUM0 else PUA + (gi - TNUM0)
            want = (c in CHARSETS[cs]) if gi < TNUM0 else cs == 'full'
            if not want:
                glyphs.append(None); continue
            ch = chr(c)
            adv = font.getlength(ch)
            bb = font.getbbox(ch, anchor='ls')
            if bb[2] <= bb[0] or bb[3] <= bb[1]:
                glyphs.append((None, 0, 0, 0, 0, adv)); continue
            gw, gh = bb[2] - bb[0], bb[3] - bb[1]
            im = Image.new('L', (gw, gh), 0)
            ImageDraw.Draw(im).text((-bb[0], -bb[1]), ch, font=font, fill=255, anchor='ls')
            key = ('glyph', cn, gi)
            cells.append((key, im))
            glyphs.append((key, gw, gh, bb[0], bb[1], adv))
        faces_out.append((cn, size, line, asc, desc, track, glyphs))
    # pack, tallest first
    pk = Packer(ATLAS_W)
    order = sorted(range(len(cells)), key=lambda i: (-cells[i][1].height, -cells[i][1].width))
    pos = {}
    for i in order:
        im = cells[i][1]
        pos[cells[i][0]] = pk.place(im.width, im.height)
    h = 1
    while h < pk.height(): h *= 2
    atlas = Image.new('L', (ATLAS_W, h), 0)
    for key, im in cells:
        atlas.paste(im, pos[key])
    print('atlas %dx%d (%d used), %d cells' % (ATLAS_W, h, pk.height(), len(cells)))

    # ---- emit atlas
    data = atlas.tobytes()
    rle = bytearray()
    i, n = 0, len(data)
    while i < n:
        v = data[i]; j = i + 1
        while j < n and data[j] == v and j - i < 256: j += 1
        rle += bytes((j - i - 1, v)); i = j
    hd = ['/* ui_atlas.h - generated by tools/make_ui_assets.py, do not edit.',
          ' * Fonts: Plus Jakarta Sans (OFL-1.1, src/ui/fonts/OFL.txt); icons: the',
          ' * pinstant design-system set. SPDX-License-Identifier: MIT */',
          '#ifndef UI_ATLAS_H_INCLUDED', '#define UI_ATLAS_H_INCLUDED', '',
          '#define UI_ATLAS_W %d' % ATLAS_W, '#define UI_ATLAS_H %d' % h, '',
          'typedef struct { unsigned short x, y; unsigned char w, h; signed char ox, oy; unsigned short adv64; } ui_glyph_t;',
          '/* size/line px; ascent/descent px; track = letter spacing in 1/1000 em */',
          'typedef struct { const ui_glyph_t *g; int size, line, ascent, descent, track; } ui_font_t;',
          '/* glyph index: ui_glyph_index(codepoint); tabular digit d = UI_GLYPH_TNUM0 + d */',
          '#define UI_GLYPHS %d' % NGLYPH, '#define UI_GLYPH_TNUM0 %d' % TNUM0,
          'int ui_glyph_index(unsigned cp);', '',
          'enum {']
    for f in faces_out:
        hd.append('    UI_FONT_%s,' % f[0])
    hd += ['    UI_FONT_COUNT', '};', 'extern const ui_font_t ui_fonts[UI_FONT_COUNT];', '',
           '/* icons: ui_icon_xy[icon][size index] = atlas x, y; sizes in UI_ICON_SIZES */',
           '#define UI_ICON_NSIZES %d' % len(ICON_SIZES),
           '#define UI_ICON_SIZES { %s }' % ', '.join(map(str, ICON_SIZES)), 'enum {']
    for nm in icon_names:
        hd.append('    UI_ICON_%s,' % cname(nm))
    hd += ['    UI_ICON_COUNT', '};',
           'extern const unsigned short ui_icon_xy[UI_ICON_COUNT][UI_ICON_NSIZES][2];', '']
    for nm, im in shapes:
        x, y = pos[('shape', nm)]
        hd += ['#define UI_SHAPE_%s_X %d' % (nm, x), '#define UI_SHAPE_%s_Y %d' % (nm, y), '#define UI_SHAPE_%s_N %d' % (nm, im.width)]
    hd += ['', 'extern const unsigned char ui_atlas_rle[];', 'extern const unsigned int ui_atlas_rle_len;', '', '#endif', '']
    open(OUT_H, 'w', newline='\n').write('\n'.join(hd))

    cc = ['/* ui_atlas.c - generated by tools/make_ui_assets.py, do not edit.',
          ' * Glyphs: Plus Jakarta Sans, Copyright 2020 The Plus Jakarta Sans Project',
          ' * Authors, SIL Open Font License 1.1 (src/ui/fonts/OFL.txt). Icons: the',
          ' * pinstant design system. SPDX-License-Identifier: MIT (this file\'s code) */',
          '#include "ui_atlas.h"', '',
          'int ui_glyph_index(unsigned cp)', '{',
          '    if (cp >= 32 && cp < 127) return (int)cp - 32;',
          '    if (cp >= 0xA0 && cp <= 0xFF) return (int)cp - 0xA0 + 95;', '    switch (cp) {']
    for k, c in enumerate(EXTRAS):
        cc.append('    case 0x%04X: return %d;' % (c, 191 + k))
    cc += ['    }', '    return -1;', '}', '']
    for (cn, size, line, asc, desc, track, glyphs) in faces_out:
        cc.append('static const ui_glyph_t g_%s[UI_GLYPHS] = {' % cn.lower())
        for g in glyphs:
            if g is None:
                cc.append('    {0,0,0,0,0,0,0},')
            elif g[0] is None:
                cc.append('    {0,0,0,0,0,0,%d},' % int(round(g[5] * 64)))
            else:
                x, y = pos[g[0]]
                cc.append('    {%d,%d,%d,%d,%d,%d,%d},' % (x, y, g[1], g[2], g[3], g[4], int(round(g[5] * 64))))
        cc.append('};')
    cc.append('const ui_font_t ui_fonts[UI_FONT_COUNT] = {')
    for (cn, size, line, asc, desc, track, glyphs) in faces_out:
        cc.append('    { g_%s, %d, %d, %d, %d, %d },' % (cn.lower(), size, line, asc, desc, track))
    cc.append('};')
    cc.append('const unsigned short ui_icon_xy[UI_ICON_COUNT][UI_ICON_NSIZES][2] = {')
    for nm in icon_names:
        cc.append('    { %s },  /* %s */' % (', '.join('{%d,%d}' % pos[('icon', nm, s)] for s in ICON_SIZES), nm))
    cc.append('};')
    cc.append('const unsigned int ui_atlas_rle_len = %d;' % len(rle))
    cc.append('const unsigned char ui_atlas_rle[] = {')
    for k in range(0, len(rle), 40):
        cc.append('    ' + ','.join(str(b) for b in rle[k:k + 40]) + ',')
    cc.append('};')
    open(OUT_C, 'w', newline='\n').write('\n'.join(cc) + '\n')
    os.makedirs(os.path.join(ROOT, 'build'), exist_ok=True)
    atlas.save(os.path.join(ROOT, 'build', 'ui_atlas_preview.png'))
    print('rle', len(rle), 'bytes')
    make_logos()


def cname(s):
    return re.sub(r'[^A-Za-z0-9]', '_', s).upper()


# ---------------------------------------------------------------- logos
# (C name, file, height px). Width follows the master's aspect ratio.
LOGOS = [
    ('ICON_44', 'pinstant-icon.png', 44),             # top bar lockup (README: 44px)
    ('ICON_96', 'pinstant-icon.png', 96),             # settings > about
    ('ICON_192', 'pinstant-icon.png', 192),           # boot splash (gradient icon)
    ('SYMBOL_WHITE_192', 'pinstant-symbol-white.png', 192),   # boot splash (symbol on void)
]


def scale_premul(im, w, h):
    """High-quality downscale without dark fringes: premultiply, Lanczos,
    un-premultiply."""
    im = im.convert('RGBA')
    r, g, b, a = [c for c in im.split()]
    pm = Image.merge('RGBA', [Image.composite(c, Image.new('L', im.size, 0), a) for c in (r, g, b)] + [a])
    pm = Image.frombytes('RGBA', im.size, bytes(
        v for p in zip(*(iter(im.tobytes()),) * 4) for v in (p[0] * p[3] // 255, p[1] * p[3] // 255, p[2] * p[3] // 255, p[3])))
    s = pm.resize((w, h), Image.LANCZOS)
    out = bytearray()
    for p in zip(*(iter(s.tobytes()),) * 4):
        a = p[3]
        if a:
            out += bytes((min(255, p[0] * 255 // a), min(255, p[1] * 255 // a), min(255, p[2] * 255 // a), a))
        else:
            out += b'\0\0\0\0'
    return Image.frombytes('RGBA', (w, h), bytes(out))


def make_logos():
    hd = ['/* ui_logos.h - generated by tools/make_ui_assets.py, do not edit.',
          ' * The pinstant master logos (design/pinstant-ds/assets/Logos), pre-scaled',
          ' * for the sizes the UI shows them at. ARGB8888 (0xAARRGGBB), RLE.',
          ' * SPDX-License-Identifier: MIT (code); the artwork is the pinstant brand. */',
          '#ifndef UI_LOGOS_H', '#define UI_LOGOS_H', '',
          'typedef struct { int w, h; const unsigned int *rle; unsigned int rle_len; } ui_logo_t;', 'enum {']
    cc = ['/* ui_logos.c - generated by tools/make_ui_assets.py, do not edit. */', '#include "ui_logos.h"', '']
    for nm, f, hgt in LOGOS:
        hd.append('    UI_LOGO_%s,' % nm)
    hd += ['    UI_LOGO_COUNT', '};', 'extern const ui_logo_t ui_logos[UI_LOGO_COUNT];', '',
           '/* RLE: pairs of (run length, 0xAARRGGBB) */', '#endif', '']
    for nm, f, hgt in LOGOS:
        src = Image.open(os.path.join(DS, 'assets', 'Logos', f))
        w = int(round(hgt * src.width / src.height))
        im = scale_premul(src, w, hgt)
        px = [(p[3] << 24) | (p[0] << 16) | (p[1] << 8) | p[2] for p in zip(*(iter(im.tobytes()),) * 4)]
        rle = []
        i = 0
        while i < len(px):
            j = i + 1
            while j < len(px) and px[j] == px[i]: j += 1
            rle += [j - i, px[i]]; i = j
        cc.append('static const unsigned int l_%s[] = {' % nm.lower())
        for k in range(0, len(rle), 12):
            cc.append('    ' + ','.join('0x%X' % v for v in rle[k:k + 12]) + ',')
        cc.append('};')
        LOG_SIZES[nm] = (w, hgt, len(rle))
    cc.append('const ui_logo_t ui_logos[UI_LOGO_COUNT] = {')
    for nm, f, hgt in LOGOS:
        w, h, n = LOG_SIZES[nm]
        cc.append('    { %d, %d, l_%s, %d },' % (w, h, nm.lower(), n))
    cc.append('};')
    open(LOGO_H, 'w', newline='\n').write('\n'.join(hd))
    open(LOGO_C, 'w', newline='\n').write('\n'.join(cc) + '\n')
    print('logos', LOG_SIZES)


LOG_SIZES = {}

if __name__ == '__main__':
    main()
