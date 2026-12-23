// ui_gfx.h - the dashboard's 2D drawing layer on the GPU (pgl, served by the host).
//
// Everything is a textured, vertex-coloured quad in screen pixels (origin
// top-left), alpha-blended: one atlas (ui_atlas.c: glyphs, icons, shapes)
// covers text, icons, rounded panels (9-sliced disk) and glows (soft disk),
// so most of a frame is one batch. Images (game art, wallpaper) are their
// own textures. A frame is ugfx_begin() ... ugfx_end(); ugfx_end() submits
// the GPU job and presents the result as the HVS main plane.
//
// SPDX-License-Identifier: MIT
#ifndef UI_GFX_H
#define UI_GFX_H

#include <stdint.h>
#include "ui_atlas.h"

typedef uint32_t ucol;                       // 0xAARRGGBB

void ugfx_layout(int w, int h); /* logical size, independent of PGL output */
int  ugfx_init(int w, int h);                // 0 = ok (pgl + atlas up)
void ugfx_shutdown(void);                    // free everything (before a game)
int  ugfx_ok(void);
int  ugfx_w(void);
int  ugfx_h(void);

void ugfx_begin(void);
void ugfx_end(void);                         // submit + present (waits for vblank)

// Global opacity multiplier (0..1) applied to every colour (fades).
void  ugfx_set_alpha(float a);
float ugfx_alpha(void);

void ugfx_rect(float x, float y, float w, float h, ucol c);
void ugfx_rect_grad(float x, float y, float w, float h, ucol top, ucol bottom);
void ugfx_rect_hgrad(float x, float y, float w, float h, ucol left, ucol right);
void ugfx_rrect(float x, float y, float w, float h, float r, ucol c);
// Rounded outline of thickness t (drawn as a ring of quads; inside left untouched).
void ugfx_rrect_line(float x, float y, float w, float h, float r, float t, ucol c);
// Soft glow / shadow around the rect, `spread` px wide outside it.
void ugfx_glow(float x, float y, float w, float h, float r, float spread, ucol c);
// Glow only outside the rect (full for `spread` px, fading over `blur` px):
// safe to draw over everything (the focus overlay).
void ugfx_glow_ring(float x, float y, float w, float h, float r, float spread, float blur, ucol c);
void ugfx_circle(float cx, float cy, float r, ucol c);

// Text. `font` is a UI_FONT_* style (ui_atlas.h): each is pre-rasterised
// at its token size and weight, so text is drawn 1:1 (crisp). y is the top
// of the style's line box (CSS line-height). UTF-8: ASCII, Latin-1, curly
// quotes, dashes, bullet, ellipsis and arrows. Returns the advance width.
float ugfx_text(int font, float x, float y, ucol c, const char *s);
float ugfx_text_w(int font, const char *s);
float ugfx_line(int font);                   // line-box height (token line height)
// Draw clipped to max_w with a trailing ellipsis if it does not fit.
float ugfx_text_fit(int font, float x, float y, ucol c, const char *s, float max_w);
// Word-wrapped paragraph (line advance = the style's line height); returns
// the number of lines drawn (at most max_lines, the last one ellipsised).
int   ugfx_text_wrap(int font, float x, float y, ucol c, const char *s, float max_w, int max_lines);
int   ugfx_text_lines(int font, const char *s, float max_w, int max_lines);  // measure only
// Tabular figures (fixed-width digits) on/off for the text drawn after it.
void  ugfx_tnum(int on);

// Icons from the design-system set, drawn from the nearest pre-rasterised
// size (UI_ICON_SIZES) at `size` px.
void ugfx_icon(int icon, float x, float y, float size, ucol c);
void ugfx_icon_rot(int icon, float cx, float cy, float size, float angle, ucol c);

// The master logos, pre-scaled at build time (ui_logos.h); drawn 1:1.
void ugfx_logo(int logo, float x, float y, float alpha);
int  ugfx_logo_w(int logo);
int  ugfx_logo_h(int logo);

// Scale everything drawn until ugfx_pop() by s around (cx, cy) (focus scale).
void ugfx_push_scale(float cx, float cy, float s);
void ugfx_pop(void);

// Rounded rect with a vertical three-stop gradient (top, mid at `mid` 0..1, bottom).
void ugfx_rrect_grad(float x, float y, float w, float h, float r, ucol top, ucol mid, float at, ucol bottom);

// Images.
typedef struct { unsigned id; int w, h; float op0, op1; int opaque; } utex;   // id 0 = none; op0..op1: rows (0..1) known fully opaque; opaque: every texel
// From ARGB8888 pixels (0xAARRGGBB). The texture is resampled to a power of
// two <= max_side with a full mip chain. round_px > 0 bakes rounded corners
// (radius in source pixels) into the alpha.
int  ugfx_tex_argb(utex *t, const uint32_t *argb, int w, int h, int stride,
                   float round_px, int max_side);
/* Ready-to-upload RGBA thumbnail; caller frees pixels. */
uint32_t *ugfx_prepare_thumb(const uint32_t *argb, int w, int h, int stride,
                             float round_px, int max_side, int *out_w, int *out_h);
int ugfx_tex_prepared(utex *t, const uint32_t *px, int tw, int th, int w, int h, int mipmaps);
int ugfx_stream_name(utex *t, int w, int h);
#if UI_STUB_DATA
void ugfx_mock_texture(unsigned texture, const uint32_t *rgba, int w, int h);
#endif
void ugfx_tex_free(utex *t);
void ugfx_image(const utex *t, float x, float y, float w, float h, ucol tint);
// Source sub-rectangle in 0..1 texture coordinates.
void ugfx_image_uv(const utex *t, float x, float y, float w, float h,
                   float u0, float v0, float u1, float v1, ucol tint);
// Fill (x,y,w,h) keeping the image's aspect (crop the overflow), src_aspect = w/h.
void ugfx_image_cover(const utex *t, float x, float y, float w, float h, float src_aspect, ucol tint);
// The same, keeping the part of the source at (ax, ay) when it overflows: 0 left/top, 1 right/bottom.
void ugfx_image_cover_at(const utex *t, float x, float y, float w, float h, float src_aspect, float ax, float ay, ucol tint);
// Called (once) just before the frame's first draw: the UI defers its
// background so an opaque hero drawn first can leave out what it covers.
extern void (*ugfx_pre_draw)(void);
void ugfx_clear_color(ucol c);                // ugfx_begin clears to this (default the dark void)
int  ugfx_any_drawn(void);                   // something drawn this frame yet
int  ugfx_plain(void);                       // no scale, clip or fade in effect: drawn where asked

// A window through this plane (the live-view morph, ui_morph.h). ugfx_hole
// makes the whole frame opaque, then lets the rounded rect through: alpha 0
// inside it, antialiased at the edge, colour untouched. Presented with
// per-pixel alpha, what lies under the plane shows there. ugfx_hole_image
// draws an image only where the window is (the still, when nothing lies
// under the plane); ugfx_hole_end makes the frame opaque again.
void ugfx_hole(float x, float y, float w, float h, float r);
void ugfx_hole_image(const utex *t, float x, float y, float w, float h);
void ugfx_hole_end(void);

// Clip everything drawn after this to the rect (screen px); ugfx_noclip() ends it.
void ugfx_clip(int x, int y, int w, int h);
void ugfx_noclip(void);

// ---- look (Settings > Theme): glass surfaces and the focus highlight.
// Glass: OFF draws the classic flat fills. SIMPLE gives the agreed surfaces a
// see-through tint and a 1px rim. BLUR also shows the blurred screen behind
// the small ones (tab bar, status, buttons, chips, fields, dialogs, toasts);
// panels and rows are never blurred. Highlight: the classic outline or the
// smoke ring. BLUR and SMOKE need pgl's effect programs (pgl/pgl_fx.h): when
// those are missing, switched off or have failed, ugfx_glass()/ugfx_ring()
// report (and everything draws) the next level down.
enum { UGLASS_OFF, UGLASS_SIMPLE, UGLASS_BLUR };
enum { URING_OUTLINE, URING_SMOKE };
enum { UQUALITY_HIGH, UQUALITY_BALANCED };            // BALANCED: off-screen passes every second frame, ring at half size
typedef struct {
    int glass, ring, quality;                         // what the user chose
    int light, still;                                 // light theme; no motion (Reduce motion)
    ucol fill, rim, edge, panel, lit;                 // glass, glass-rim, glass-edge, glass-panel, raspberry-lit
    ucol accent, tint;                                // accent; what blurred glass is tinted with
    float keep, keep_bar;                             // share of the blurred backdrop a blurred surface keeps; the tab bar and status pill
    float blur;                                       // BLUR: how far it spreads, 0..1 (Glass blur; 1 = pgl's full blur)
    // the smoke ring: colour at the outline and of the far wisps, how much it covers what is
    // under it, strength and whiteness of the thin line on the outline, brightness, body
    // thickness and wisp length (px), and whether the solid accent rim is drawn with it
    struct { ucol near_, far_; float opacity, core, core_white, intensity, thick, wisp; int rim; } smoke;
} ugfx_look_t;
void ugfx_set_look(const ugfx_look_t *l);             // before ugfx_begin(); copied
int  ugfx_fx(void);                                   // 1 = effect programs usable now
int  ugfx_fx_possible(void);                          // 1 = this build and GPU have them and they have not failed
void ugfx_test_cuts(int on);                         // tests: 0 = draw everything the long way (to compare)
int  ugfx_fx_fault(void);                             // 1 = they failed this run (stay off until restart)
int  ugfx_fx_used(void);                              // 1 = the last frame drew with them
int  ugfx_glass(void);                                // UGLASS_* in effect
int  ugfx_ring(void);                                 // URING_* in effect
enum { USURF_BAR, USURF_BUTTON, USURF_CHIP, USURF_FIELD, USURF_DIALOG, USURF_TOAST,   // small: may blur
       USURF_PANEL, USURF_ROW,                                                          // large: tint + rim only
       USURF_CARD,                                                                      // a game card: faint frosted white + rim
       USURF_LIT };                                                                     // the selected tab / section
// A surface of `kind`. `classic` is its flat fill (what UGLASS_OFF draws).
void ugfx_surface(float x, float y, float w, float h, float r, int kind, ucol classic);
// The next ugfx_surface leaves out (x0,y0)-(x1,y1): whole pixels that opaque
// art drawn straight after it covers (its fill only; rims are drawn whole).
void ugfx_surface_hole(float x0, float y0, float x1, float y1);
void ugfx_rrect_hole(float x, float y, float w, float h, float r, ucol c, const float *hole);
// What is behind the next blurred surface has changed since the last one
// (the top bar over scrolled content, a dialog over the screen).
void ugfx_backdrop_stale(void);
void ugfx_art_backdrop(void);    // after the full-screen hero and scrim, before foreground cards
void ugfx_bar_strip(int enabled);  // limit the top bar copy when no overlay needs it
void ugfx_blur_bg(const utex *t);    // the blurred background card glass shows (0: none)
void ugfx_backdrop_dim(ucol shade);  // a flat full-screen shade was drawn: glass that reuses the older copy shades it itself
int  ugfx_frost_screen_tint(float a, ucol tint);   // the same with a flat tint over it in one pass; 0: not drawn
// Called at the frame's start when a full-strength dialog frost is coming: until
// the frost, draws only go into the backdrop it is made from (the opaque frost
// covers them), when the last frame's frost came out whole.
void ugfx_hide_until_frost(void);
// Called at the frame's start while a dialog fades in over a screen that holds
// still: the screen goes into a full-resolution layer kept while it stays the
// same (drawn back at the first blurred copy, the frost, or ugfx_freeze_end).
void ugfx_freeze_begin(void);
void ugfx_freeze_end(void);
void ugfx_frost_screen(float a);  // a dialog's scrim: the screen behind, blurred (Glass blur on), faded in by a
void ugfx_backdrop_now(void);    // take the blurred copy of the screen as it is now (blurred glass only)
// The smoke ring round a focused widget; call last in the frame. `id` names
// the widget and `group` its screen: the ring glides to a near neighbour in
// the same group and thins out and gathers again otherwise. k = 0..1 focus
// amount, now_ms the UI clock. Returns 0 if the ring is unavailable (draw
// the outline).
int  ugfx_smoke_ring(float x, float y, float w, float h, float r, float k, int id, int group, long now_ms);

// Colour helpers.
static inline ucol ucol_a(ucol c, float a)    // scale alpha
{
    float na = (float)(c >> 24) * a;
    if (na < 0) na = 0;
    if (na > 255) na = 255;
    return (c & 0xFFFFFFu) | ((ucol)(na + 0.5f) << 24);
}
ucol ucol_mix(ucol a, ucol b, float t);

#endif
