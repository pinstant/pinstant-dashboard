// ui_morph.h - the maths of the live-view morph: a suspended game's picture
// grows from its 16:9 card to the whole screen when it resumes, and shrinks
// back into the card when the player comes back to the dashboard. Pure (no
// drawing, no shell calls) so the host test covers every frame.
//
// Who draws what is decided in ui.c: with a game frozen in memory and a
// kernel that can place its picture (PLV1 place) the rectangle is a hole in
// the dashboard's plane and the game's own frame shows through it; otherwise
// the 640x360 still is drawn into the same rectangle.
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef UI_MORPH_H
#define UI_MORPH_H

#define UI_MORPH_MS       360     // card <-> screen
#define UI_MORPH_HOLD_MS  80      // full screen before the game takes over (open) / before shrinking (close)

typedef struct { float x, y, w, h; } ui_mrect_t;

// cubic-bezier(.2,.8,.2,1), the dashboard's focus motion, solved for x = t.
static inline float ui_morph_ease(float t)
{
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    float lo = 0, hi = 1, u = t;
    for (int i = 0; i < 24; i++) {
        u = (lo + hi) / 2;
        float x = 3 * (1 - u) * (1 - u) * u * 0.2f + 3 * (1 - u) * u * u * 0.2f + u * u * u;
        if (x < t) lo = u; else hi = u;
    }
    return 3 * (1 - u) * (1 - u) * u * 0.8f + 3 * (1 - u) * u * u + u * u * u;
}

// How far open (0 = the card, 1 = the whole screen) at `ms` since the start.
// dir > 0 opens, dir < 0 closes (after UI_MORPH_HOLD_MS at full screen).
// reduce: no movement, the end state at once.
static inline float ui_morph_open(long ms, int dir, int reduce)
{
    if (reduce) return dir > 0 ? 1 : 0;
    if (dir > 0) return ui_morph_ease((float)ms / UI_MORPH_MS);
    return 1 - ui_morph_ease((float)(ms - UI_MORPH_HOLD_MS) / UI_MORPH_MS);
}

// 1 when the morph is over (open: the game may take the screen; close: the
// card is the card again).
static inline int ui_morph_done(long ms, int dir, int reduce)
{
    if (reduce) return 1;
    return ms >= UI_MORPH_MS + UI_MORPH_HOLD_MS;
}

// The rectangle at openness k, between the card and the screen (sw x sh).
// Whole pixels, even width and height (a display plane's destination), never
// outside the screen, never smaller than min_w x min_h (the smallest the
// kernel can scale the game's planes to; 0 = no limit) around the card's centre.
static inline ui_mrect_t ui_morph_rect(ui_mrect_t card, int sw, int sh, float k, int min_w, int min_h)
{
    if (k < 0) k = 0;
    if (k > 1) k = 1;
    float x0 = card.x + (0 - card.x) * k, y0 = card.y + (0 - card.y) * k;
    float x1 = card.x + card.w + ((float)sw - (card.x + card.w)) * k;
    float y1 = card.y + card.h + ((float)sh - (card.y + card.h)) * k;
    if (x1 - x0 < (float)min_w) { float c = (x0 + x1) / 2; x0 = c - min_w / 2.0f; x1 = x0 + min_w; }
    if (y1 - y0 < (float)min_h) { float c = (y0 + y1) / 2; y0 = c - min_h / 2.0f; y1 = y0 + min_h; }
    int ix0 = (int)(x0 + 0.5f), iy0 = (int)(y0 + 0.5f), ix1 = (int)(x1 + 0.5f), iy1 = (int)(y1 + 0.5f);
    int w = (ix1 - ix0) & ~1, h = (iy1 - iy0) & ~1;
    if (w > sw) w = sw & ~1;
    if (h > sh) h = sh & ~1;
    if (w < 2) w = 2;
    if (h < 2) h = 2;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix0 + w > sw) ix0 = sw - w;
    if (iy0 + h > sh) iy0 = sh - h;
    if (k >= 1) { ix0 = 0; iy0 = 0; w = sw; h = sh; }
    return (ui_mrect_t){ (float)ix0, (float)iy0, (float)w, (float)h };
}

// Corner radius at openness k: the card's radius down to square at full screen.
static inline float ui_morph_radius(float card_r, float k)
{
    if (k < 0) k = 0;
    if (k > 1) k = 1;
    return card_r * (1 - k);
}

// How much the dashboard behind dims at openness k (0..1 of a void scrim).
static inline float ui_morph_dim(float k)
{
    if (k < 0) k = 0;
    if (k > 1) k = 1;
    return 0.55f * k;
}
#endif
