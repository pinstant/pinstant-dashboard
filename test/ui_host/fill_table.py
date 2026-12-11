#!/usr/bin/env python3
"""fill_table.py - what each screen costs to draw, by category (a prediction).

    python test/ui_host/fill_table.py path/to/ui_host[.exe] [tour]

Runs the host preview over fill_tour.txt with UI_HOST_STATS=1: the software
rasteriser (test/support/pgl/pgl_soft.c) counts the pixels shaded per
category of drawing (src/ui/ui_gfx.c names them, UGFX_STATS builds) and
prices them at the rates measured on a Pi 400 (SDK docs/graphics-pgl.md:
0.65 ms per million pixels plain colour, 1.16 textured, 1.70 glass, 3.68 and
6.16 the blur steps, 7.17 the smoke ring) plus 1.6 ms for an empty frame.
Each look is run with the drawing cuts off (UI_HOST_NOCUTS=1) and on.

It is a prediction: it leaves out what a job costs beyond its pixels (the
blurred copies run the frame's triangles again; measured, two copies cost
about 4 ms where this says 2). test/pi_bench measures the same screens on
the console. "hidden" is shading that an opaque pixel drawn later covers:
what perfect hidden-surface removal could still save.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
LOOKS = [('plain', '{"mode": "dark", "glass": "off", "highlight": "outline"}'),
         ('default', '{"mode": "dark", "glass": "simple", "highlight": "smoke"}'),
         ('full_bal', '{"mode": "dark", "glass": "blur", "highlight": "smoke", "effects": "balanced"}'),
         ('full_high', '{"mode": "dark", "glass": "blur", "highlight": "smoke", "effects": "high"}')]
CATS = ['hero_art', 'tile_art', 'scrims', 'fills', 'shadows', 'text_icons', 'glass', 'ring', 'copies', 'bar', 'hints']


def run(exe, tour, theme, cuts):
    env = dict(os.environ, UI_HOST_STATS='1', UI_HOST_THEME=theme)
    if not cuts:
        env['UI_HOST_NOCUTS'] = '1'
    with tempfile.TemporaryDirectory() as out:
        text = subprocess.run([os.path.abspath(exe), out, tour], env=env, capture_output=True, text=True).stdout
    rows = []
    for line in text.splitlines():
        if not line.startswith('STATS '):
            continue
        d = {a: (float(b), float(c)) for a, b, c in re.findall(r'(\w+)=([\d.]+)Mpx/([\d.]+)ms', line)}
        m = re.search(r'copies_n=(\d+) .*total=([\d.]+)Mpx overdraw=([\d.]+) predicted_gpu_ms=([\d.]+)', line)
        rows.append((line.split()[1].rstrip(':'), d, int(m.group(1)), float(m.group(2)), float(m.group(3)), float(m.group(4))))
    return rows


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    tour = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, 'fill_tour.txt')
    for look, theme in LOOKS:
        for cuts in (0, 1):
            print('\n%s, cuts %s: million pixels shaded per category; total; overdraw; predicted GPU ms' % (look, 'on' if cuts else 'off'))
            print('%-15s' % 'screen' + ''.join('%8s' % c[:7] for c in CATS) + '%8s%8s%7s%7s%7s' % ('hidden', 'copies#', 'Mpx', 'x', 'ms'))
            for name, d, ncopy, total, over, ms in run(sys.argv[1], tour, theme, cuts):
                print('%-15s' % name + ''.join('%8.2f' % d.get(c, (0, 0))[0] for c in CATS) +
                      '%8.2f%8d%7.2f%7.2f%7.2f' % (d.get('hidden', (0, 0))[0], ncopy, total, over, ms))


if __name__ == '__main__':
    main()
