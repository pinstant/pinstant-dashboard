// morph_test.c - host test of the live-view morph maths (src/ui/ui_morph.h):
// every frame's rectangle is a legal display-plane destination and the
// motion goes one way from the card to the screen (and back).
//   cc -O2 -Wall -o /tmp/morph_test test/ui_host/morph_test.c -lm && /tmp/morph_test
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdio.h>
#include <math.h>
#include "../../src/ui/ui_morph.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void run(ui_mrect_t card, int sw, int sh, int min_w, int min_h, const char *name)
{
    for (int dir = -1; dir <= 1; dir += 2) {
        float pk = dir > 0 ? -1 : 2, pw = dir > 0 ? 0 : 1e9f;
        for (long ms = 0; ms <= UI_MORPH_MS + UI_MORPH_HOLD_MS + 50; ms++) {
            float k = ui_morph_open(ms, dir, 0);
            CHECK(k >= 0 && k <= 1, "%s: k %f out of range at %ld", name, k, ms);
            CHECK(dir > 0 ? k >= pk - 1e-4f : k <= pk + 1e-4f, "%s: dir %d not one way at %ld (%f after %f)", name, dir, ms, k, pk);
            ui_mrect_t r = ui_morph_rect(card, sw, sh, k, min_w, min_h);
            CHECK(r.x >= 0 && r.y >= 0 && r.x + r.w <= sw && r.y + r.h <= sh, "%s: off screen at %ld: %.0f,%.0f %.0fx%.0f", name, ms, r.x, r.y, r.w, r.h);
            CHECK(r.x == floorf(r.x) && r.y == floorf(r.y) && !((int)r.w & 1) && !((int)r.h & 1), "%s: not whole even pixels at %ld", name, ms);
            CHECK(r.w >= (min_w ? (min_w & ~1) : 2) && r.h >= (min_h ? (min_h & ~1) : 2), "%s: smaller than the minimum at %ld: %.0fx%.0f", name, ms, r.w, r.h);
            CHECK(dir > 0 ? r.w >= pw - 2 : r.w <= pw + 2, "%s: width not one way at %ld", name, ms);
            float rad = ui_morph_radius(20, k);
            CHECK(rad >= 0 && rad <= 20, "%s: radius %f", name, rad);
            CHECK(ui_morph_dim(k) >= 0 && ui_morph_dim(k) <= 0.56f, "%s: dim", name);
            pk = k; pw = r.w;
        }
        // the ends: the card (when it is a legal rectangle) and the whole screen
        ui_mrect_t full = ui_morph_rect(card, sw, sh, 1, min_w, min_h);
        CHECK(full.x == 0 && full.y == 0 && full.w == sw && full.h == sh, "%s: full screen is %.0f,%.0f %.0fx%.0f", name, full.x, full.y, full.w, full.h);
        CHECK(ui_morph_open(0, 1, 0) == 0 && ui_morph_open(UI_MORPH_MS, 1, 0) == 1, "%s: open ends", name);
        CHECK(ui_morph_open(0, -1, 0) == 1 && ui_morph_open(UI_MORPH_HOLD_MS, -1, 0) == 1 && ui_morph_open(UI_MORPH_MS + UI_MORPH_HOLD_MS, -1, 0) == 0, "%s: close ends", name);
        CHECK(!ui_morph_done(UI_MORPH_MS, dir, 0) && ui_morph_done(UI_MORPH_MS + UI_MORPH_HOLD_MS, dir, 0), "%s: done", name);
    }
}

int main(void)
{
    run((ui_mrect_t){ 96, 652, 384, 216 }, 1920, 1080, 151, 86, "home shelf");
    run((ui_mrect_t){ 96, 652, 384, 216 }, 1920, 1080, 0, 0, "home shelf, still");
    run((ui_mrect_t){ 1500.5f, 100.25f, 288, 162 }, 1920, 1080, 151, 86, "odd position");
    run((ui_mrect_t){ -120, 700, 384, 216 }, 1920, 1080, 151, 86, "card partly off the left");
    run((ui_mrect_t){ 1800, 1000, 384, 216 }, 1920, 1080, 151, 86, "card partly off the corner");
    run((ui_mrect_t){ 500, 500, 100, 56 }, 1920, 1080, 151, 86, "card smaller than the minimum");
    run((ui_mrect_t){ 96, 500, 216, 122 }, 1920, 1080, 151, 86, "cover view");
    // the card itself at k = 0
    ui_mrect_t c = ui_morph_rect((ui_mrect_t){ 96, 652, 384, 216 }, 1920, 1080, 0, 151, 86);
    CHECK(c.x == 96 && c.y == 652 && c.w == 384 && c.h == 216, "k 0 is the card: %.0f,%.0f %.0fx%.0f", c.x, c.y, c.w, c.h);
    // reduce motion: no movement
    CHECK(ui_morph_open(10, 1, 1) == 1 && ui_morph_open(10, -1, 1) == 0 && ui_morph_done(0, 1, 1), "reduce motion");
    // easing: starts fast, ends slow (the dashboard's focus curve)
    CHECK(ui_morph_ease(0.25f) > 0.5f && ui_morph_ease(0.5f) > 0.85f && ui_morph_ease(1) == 1, "ease %f %f", ui_morph_ease(0.25f), ui_morph_ease(0.5f));
    printf("morph_test: %s\n", fails ? "FAIL" : "PASS");
    return fails != 0;
}
