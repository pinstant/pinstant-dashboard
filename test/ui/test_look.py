#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Glass and highlight settings: the restart guard, the generated tokens, the
host copy of pgl, and (with UI_HOST=<path to the built host preview>) the
settings rows and what they save.

The restart guard is compiled from the production source: a GPU fault
restarts the console without telling the dashboard, so effects are "on
trial" for their first frames and a dashboard that starts inside a trial
falls back to Simple glass and the outline."""
from pathlib import Path
import os, subprocess, sys, tempfile
root = Path(__file__).resolve().parents[2]
s = (root / 'src/ui/ui.c').read_text(encoding='utf-8')
def section(a, b): return s[s.index(a):s.index(b, s.index(a))]

code = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { UGLASS_OFF, UGLASS_SIMPLE, UGLASS_BLUR };
enum { URING_OUTLINE, URING_SMOKE };
static int look_glass, look_ring, look_blur, used, checks;
enum { HL_OUTLINE, HL_SMOKE };
static int look_hl;
static void hl_set(int style) { look_hl = style; look_ring = style == HL_SMOKE ? URING_SMOKE : URING_OUTLINE; }
#define pf_store_read rd
static char file[8]; static int file_len = -1, writes;
static int rd(const char *name, char *buf, int cap) { (void)name; if (file_len < 0) return -1; memcpy(buf, file, (size_t)(file_len < cap ? file_len : cap)); return file_len; }
static int wr(const char *name, const char *buf, int len) { if (strcmp(name, "fx_trial")) exit(2); memcpy(file, buf, (size_t)len); file_len = len; writes++; return len; }
static int (*ui_store_read)(const char *, char *, int) = rd;
static int (*ui_store_write)(const char *, const char *, int) = wr;
static int ugfx_fx_used(void) { return used; }
"""
code += section('#define FX_TRIAL_FRAMES 300', '// system/config/theme.json, shared with the kernel')
code += r"""
static void check(int ok, const char *why) { checks++; if (!ok) { fprintf(stderr, "FAIL: %s\n", why); exit(1); } }
static void reset(int glass, int ring, const char *marker)
{
    look_glass = glass; hl_set(ring == URING_SMOKE ? HL_SMOKE : HL_OUTLINE); used = 0; fx_trial = fx_trial_left = fx_tripped = fx_idle = fx_proven = 0; writes = 0;
    file_len = marker ? 1 : -1; if (marker) file[0] = marker[0];
}
int main(void)
{
    // no effects chosen: nothing is ever written
    reset(UGLASS_SIMPLE, URING_OUTLINE, 0); fx_trial_check();
    for (int i = 0; i < 2000; i++) fx_trial_frame();
    check(!writes && !fx_trial && !fx_tripped, "no effects, no marker");
    // effects chosen: marked before the first frame, cleared after FX_TRIAL_FRAMES frames that used them
    reset(UGLASS_BLUR, URING_OUTLINE, 0); fx_trial_check();
    check(fx_trial && file[0] == '1' && writes == 1, "marked before the first frame");
    used = 1;
    for (int i = 0; i < FX_TRIAL_FRAMES - 1; i++) fx_trial_frame();
    check(file[0] == '1', "still on trial one frame before the end");
    fx_trial_frame();
    check(file[0] == '0' && !fx_trial && writes == 2, "cleared after the trial");
    for (int i = 0; i < 5000; i++) fx_trial_frame();
    fx_trial_arm();                                   // back from a game: one trial per run is enough
    check(writes == 2 && fx_proven, "no further writes");
    // a start inside a trial: effects fall back, the marker is cleared, the user is told once
    reset(UGLASS_BLUR, URING_SMOKE, "1"); fx_trial_check();
    check(look_glass == UGLASS_SIMPLE && look_ring == URING_OUTLINE && fx_tripped && file[0] == '0' && !fx_trial, "restart inside a trial falls back");
    // ... and with only the ring on
    reset(UGLASS_OFF, URING_SMOKE, "1"); fx_trial_check();
    check(look_glass == UGLASS_OFF && look_ring == URING_OUTLINE && fx_tripped, "ring alone falls back, glass choice kept");
    // a stale marker with effects already off changes nothing and tells nobody
    reset(UGLASS_SIMPLE, URING_OUTLINE, "1"); fx_trial_check();
    check(look_glass == UGLASS_SIMPLE && !fx_tripped && file[0] == '0', "stale marker cleared quietly");
    // a marker of 0 is a clean start
    reset(UGLASS_BLUR, URING_SMOKE, "0"); fx_trial_check();
    check(look_glass == UGLASS_BLUR && look_ring == URING_SMOKE && !fx_tripped && file[0] == '1', "clean start goes on trial again");
    // switching effects on in Settings starts a trial; switching them off ends it at the next frame
    reset(UGLASS_SIMPLE, URING_OUTLINE, 0); fx_trial_check();
    look_ring = URING_SMOKE; fx_trial_arm();
    check(file[0] == '1' && fx_trial_left == FX_TRIAL_FRAMES, "Settings starts a trial");
    look_ring = URING_OUTLINE; fx_trial_frame();
    check(file[0] == '0', "effects off ends the trial");
    // chosen and wanted but nothing drew with them for a while: the marker does not stay behind
    reset(UGLASS_BLUR, URING_OUTLINE, 0); fx_trial_check(); used = 0;
    for (int i = 0; i < FX_IDLE_FRAMES - 1; i++) fx_trial_frame();
    check(file[0] == '1', "a few frames without effects keep the trial");
    fx_trial_frame();
    check(file[0] == '0' && !fx_proven, "an idle trial is dropped, not passed");
    printf("look: restart guard, %d checks\n", checks);
    return 0;
}
"""
tmp = Path(tempfile.mkdtemp(prefix='look'))
c = tmp / 'guard.c'; c.write_text(code, encoding='utf-8')
exe = tmp / ('guard.exe' if os.name == 'nt' else 'guard')
subprocess.run(['clang', '-std=c11', '-Wall', '-Wno-unused-function', '-D_CRT_SECURE_NO_WARNINGS', str(c), '-o', str(exe)], check=True)
subprocess.run([str(exe)], check=True)

# ---- tokens: the committed outputs are what the generator makes
outs = [root / 'src/ui/ui_tokens.h', root / 'design/pinstant-ds/tokens.css']
before = [p.read_bytes() for p in outs]
subprocess.run([sys.executable, str(root / 'tools/gen_tokens.py')], check=True, capture_output=True)
after = [p.read_bytes() for p in outs]
for p, b in zip(outs, before): p.write_bytes(b)
assert all(a.replace(b'\r\n', b'\n') == b.replace(b'\r\n', b'\n') for a, b in zip(after, before)), 'ui_tokens.h / tokens.css are not what tools/gen_tokens.py generates'
h = (root / 'src/ui/ui_tokens.h').read_text()
for t in ('TK_GLASS_RIM', 'TK_GLASS_EDGE', 'TK_GLASS_PANEL', 'TK_RASPBERRY_LIT', 'TK_LIGHT_GLASS_RIM', 'TK_LIGHT_RASPBERRY_LIT',
          'TK_GLASS_KEEP', 'TK_GLASS_KEEP_BAR', 'TK_GLASS_KEEP_BAR_LIGHT', 'TK_MOTION_RING_TRAVEL', 'TK_MOTION_RING_REFORM'):
    assert '#define ' + t in h, t
print('look: tokens are what the generator makes')

# ---- the host copy of pgl is the SDK's (when the SDK beside this repo has effects)
sdk = os.environ.get('PINSTANT_SDK', str(root.parent / 'sdk'))
r = subprocess.run([sys.executable, str(root / 'tools/sync_pgl_host.py'), '--check', sdk], capture_output=True, text=True)
assert r.returncode == 0, r.stdout
print('look: host pgl snapshot matches the SDK' if 'nothing to compare' not in r.stdout else 'look: ' + r.stdout.strip())

# ---- settings rows and what they save (needs the built host preview)
host = os.environ.get('UI_HOST')
if not host:
    print('look: UI_HOST not set, settings rows not exercised')
    sys.exit(0)
tour = tmp / 'set.txt'
tour.write_text('W:300\nE:dashboard.settings.theme\nW:300\nF:1560\nW:300\nK:RIGHT\nW:200\nF:1561\nW:200\nK:RIGHT\nW:200\n'
                'F:1562\nW:200\nK:RIGHT\nW:200\nF:1560\nW:100\nK:LEFT\nK:LEFT\nW:200\n')
env = dict(os.environ, UI_HOST_STORE_LOG='1', UI_HOST_THEME='{"mode": "dark", "highlight": "outline"}')
out = subprocess.run([host, str(tmp), str(tour)], env=env, capture_output=True, text=True, check=True).stdout
saves = [l for l in out.splitlines() if '"glass"' in l]
# The defaults are Blurred and High, and each row wraps: Glass Blurred -> Off, Highlight
# Outline -> Smoke ring, Effect quality High -> Balanced, then Glass back to On and Off.
want = [('off', 'outline', 'high'), ('off', 'smoke', 'high'), ('off', 'smoke', 'balanced'),
        ('blur', 'smoke', 'balanced'), ('off', 'smoke', 'balanced')]
import json
def settings(line):
    row = json.loads("{" + line.strip().rstrip(",") + "}")
    return row["glass"], row["highlight"], row["effects"]
got = [settings(l) for l in saves]
assert got == want, got
assert 'STORE fx_trial 1' in out, 'choosing an effect must start a trial'
assert '0 nav failure' in out
# a theme.json from before these settings: Blurred glass, the smoke ring, High
env['UI_HOST_THEME'] = '{"mode": "dark"}'
out = subprocess.run([host, str(tmp), str(tour)], env=env, capture_output=True, text=True, check=True).stdout
first = [l for l in out.splitlines() if '"glass"' in l][0]
assert settings(first) == ('off', 'smoke', 'high'), first   # Glass moved one step from Blurred (it wraps to Off); the ring's and the quality's defaults
print('look: settings rows save glass / highlight / effects (%d saves)' % len(saves))
