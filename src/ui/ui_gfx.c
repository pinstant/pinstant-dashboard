// ui_gfx.c - the dashboard's 2D drawing layer on pgl (whatever GPU the host
// serves pgl with, or the software reference rasteriser in the host preview). See ui_gfx.h.
// SPDX-License-Identifier: MIT

#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "ui_gfx.h"
#include "ui_logos.h"
#include "ui_tokens.h"
// pgl's effect programs, when the SDK this is built with has them.
#if defined(__has_include)
#if !defined(UI_NO_FX) && __has_include(<pgl/pgl_fx.h>)
#include <pgl/pgl_fx.h>
#define UGFX_FX 1
#endif
#endif
#ifndef UGFX_FX
#define UGFX_FX 0
#endif

void pgl_init(int width, int height);
void pgl_swap(void);
void pgl_shutdown(void);

#define NOISE_ID   13999                 // the smoke ring's noise
#define ATLAS_ID   14000                 // pgl texture names owned by the UI
#define IMG_ID0    14001
#define IMG_IDS    1999

static int ok, W, H, raster_w, raster_h;
void ugfx_layout(int w, int h) { W = w; H = h; }
static int device_x(int x) { return (x * raster_w + W/2) / W; }
static int device_y(int y) { return (y * raster_h + H/2) / H; }
static float galpha = 1.0f;
void ugfx_parents_reset(void);
static unsigned bound = 0xFFFFFFFFu;
static unsigned char img_used[IMG_IDS];
static utex logo_tex[UI_LOGO_COUNT];
static void load_logos(void);
static ugfx_look_t look = { .fill = 0xC217141Cu, .panel = 0xE017141Cu };
static int fx_on, glass_now, ring_now;   // this frame: effect programs usable, levels in effect
// Zero selects the cached wallpaper. A hero overrides it for this frame,
// even if its GPU blur is unavailable (never show unrelated wallpaper).
static int has_art;
static unsigned art_blur;
#if UI_STUB_DATA
int ugfx_test_art_blur(void) { return has_art ? (art_blur ? 1 : -1) : 0; }
#endif
static unsigned bd_tex;                  // the blurred backdrop glass shows
static int bd_n, bd_stale, noise_ok;
static int bar_strip, bd_height;
void ugfx_bar_strip(int enabled) { bar_strip = enabled; }
// Fill accounting in host previews (test/support/pgl/pgl_soft.c): name what is being drawn.
#ifdef UGFX_STATS
extern int pgl_soft_stat_cat;
enum { ST_OTHER, ST_HERO, ST_TILE, ST_SCRIM, ST_FILL, ST_SHADOW, ST_TEXT, ST_GLASS, ST_RING };
static int st_hold;
#define STAT0(c) do { if (!st_hold && pgl_soft_stat_cat != (c)) { glFinish(); pgl_soft_stat_cat = (c); } } while (0)
#define STAT_HOLD(on) (st_hold = (on))
#else
#define STAT0(c) do { } while (0)
#define STAT_HOLD(on) do { } while (0)
#endif
// Every drawing call starts with STAT: a shadow held back for the art over it
// (shadow_flush) goes out first, and the frame is no longer empty.
static int drawn, cuts = 1;
static struct { int on; float x, y, w, h, r, spread; ucol c; } shp;     // the shadow held back (ugfx_glow)
static void shadow_flush(void);
void (*ugfx_pre_draw)(void);
static int hiding, frost_ok, frost_drawn;             // ugfx_hide_until_frost
static void hiding_off(void);
enum { FRZ_SLOT = 1 };                                   // ugfx_freeze_begin's layer (slot 0: the smoke ring's half-size one)
static int frz_open, frz_used, frz_held;               // ugfx_freeze_begin: open now; used this frame; slot has memory
static void freeze_end_(void);
// The deferred background binds its own texture: the caller's (bound just
// before STAT, e.g. the atlas for text) is bound again after it, or the first
// draw of a frame samples the background (the "Storage" label as a strip).
static void bind(unsigned id);
static void pre_draw(void)
{
    void (*f)(void) = ugfx_pre_draw;
    unsigned was = bound;
    ugfx_pre_draw = 0;
    f();
    if (was != 0xFFFFFFFFu) bind(was);
}
#define STAT(c) do { if (ugfx_pre_draw) pre_draw(); shadow_flush(); drawn = 1; STAT0(c); } while (0)
void ugfx_test_cuts(int on) { cuts = on; }
static ucol bd_dim;                      // a full-screen shade drawn since the last copy of the screen was taken
static struct { float cx, cy, s; } xf[8];// ugfx_push_scale stack (glass needs screen positions)
static int nxf;

int ugfx_ok(void) { return ok; }
int ugfx_any_drawn(void) { return drawn; }
static ucol clear_col = TK_VOID;
void ugfx_clear_color(ucol c) { clear_col = c; }   // the frame starts this colour (the clear is free on the GPU's tiles)
int ugfx_w(void) { return W; }
int ugfx_h(void) { return H; }
void ugfx_set_alpha(float a) { shadow_flush(); galpha = a < 0 ? 0 : a > 1 ? 1 : a; }
float ugfx_alpha(void) { return galpha; }

ucol ucol_mix(ucol a, ucol b, float t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    ucol r = 0;
    for (int s = 0; s < 32; s += 8) {
        float ca = (float)((a >> s) & 255), cb = (float)((b >> s) & 255);
        r |= (ucol)(ca + (cb - ca) * t + 0.5f) << s;
    }
    return r;
}

static inline void col(ucol c)
{
    glColor4f((float)((c >> 16) & 255) * (1.0f / 255), (float)((c >> 8) & 255) * (1.0f / 255),
              (float)(c & 255) * (1.0f / 255), (float)(c >> 24) * (1.0f / 255) * galpha);
}

static void bind(unsigned id)
{
    if (bound == id) return;
    glBindTexture(GL_TEXTURE_2D, id);
    bound = id;
}

// ------------------------------------------------------------------ textures
// Nearest power of two (in ratio terms), at most max: 1920 -> 2048,
// 620 -> 512, 720 -> 512, 900 -> 1024.
static int pot_floor(int v, int max)
{
    int p = 1;
    while (p * 2 <= v && p * 2 <= max) p *= 2;
    if (p * 2 <= max && (float)v / p > (float)(p * 2) / v) p *= 2;
    return p;
}

// Upload level 0 (RGBA, byte 0 = R) and a box-filtered mip chain.
static void upload_mips(uint32_t *px, int w, int h)
{
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    int level = 0;
    uint32_t *src = px;
    while (w > 1 || h > 1) {
        int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
        uint32_t *dst = malloc((size_t)nw * nh * 4);
        if (!dst) break;
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                int x0 = x * 2 < w ? x * 2 : w - 1, x1 = x * 2 + 1 < w ? x * 2 + 1 : w - 1;
                int y0 = y * 2 < h ? y * 2 : h - 1, y1 = y * 2 + 1 < h ? y * 2 + 1 : h - 1;
                uint32_t p[4] = { src[y0 * w + x0], src[y0 * w + x1], src[y1 * w + x0], src[y1 * w + x1] };
                uint32_t o = 0;
                for (int s = 0; s < 32; s += 8) {
                    unsigned sum = 0;
                    for (int k = 0; k < 4; k++) sum += (p[k] >> s) & 255;
                    o |= (uint32_t)((sum + 2) / 4) << s;
                }
                dst[y * nw + x] = o;
            }
        level++;
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, nw, nh, 0, GL_RGBA, GL_UNSIGNED_BYTE, dst);
        if (src != px) free(src);
        src = dst; w = nw; h = nh;
    }
    if (src != px) free(src);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static int load_atlas(void)
{
    uint32_t *px = malloc((size_t)UI_ATLAS_W * UI_ATLAS_H * 4);
    if (!px) return -1;
    unsigned n = 0, total = UI_ATLAS_W * UI_ATLAS_H;
    for (unsigned i = 0; i + 1 < ui_atlas_rle_len && n < total; i += 2) {
        unsigned run = ui_atlas_rle[i] + 1u;
        uint32_t v = 0x00FFFFFFu | ((uint32_t)ui_atlas_rle[i + 1] << 24);
        while (run-- && n < total) px[n++] = v;
    }
    while (n < total) px[n++] = 0x00FFFFFFu;
    bind(ATLAS_ID);
    upload_mips(px, UI_ATLAS_W, UI_ATLAS_H);
    free(px);
    return 0;
}

// Prepare once in CPU memory. Fit the whole image to the requested long
// side before rounding dimensions to powers of two: portrait art no longer
// wastes a square 512x512 allocation.
uint32_t *ugfx_prepare_thumb(const uint32_t *argb, int w, int h, int stride,
                             float round_px, int max_side, int *out_w, int *out_h)
{
    if (!argb || w <= 0 || h <= 0 || max_side <= 0) return 0;
    if (stride <= 0) stride = w;
    int side = w > h ? w : h;
    float scale = side > max_side ? (float)max_side / side : 1;
    int tw = pot_floor((int)(w * scale + 0.5f), max_side);
    int th = pot_floor((int)(h * scale + 0.5f), max_side);
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    uint32_t *px = malloc((size_t)tw * th * 4);
    if (!px) return 0;
    // bilinear resample (box-ish when shrinking a lot: 4 taps per pixel)
    for (int y = 0; y < th; y++) {
        for (int x = 0; x < tw; x++) {
            unsigned acc[4] = { 0, 0, 0, 0 };
            for (int k = 0; k < 4; k++) {
                float fx = ((float)x + 0.25f + 0.5f * (k & 1)) * w / tw;
                float fy = ((float)y + 0.25f + 0.5f * (k >> 1)) * h / th;
                int sx = (int)fx, sy = (int)fy;
                if (sx >= w) sx = w - 1;
                if (sy >= h) sy = h - 1;
                uint32_t p = argb[(size_t)sy * stride + sx];
                acc[0] += (p >> 16) & 255; acc[1] += (p >> 8) & 255; acc[2] += p & 255; acc[3] += p >> 24;
            }
            uint32_t a = (acc[3] + 2) / 4;
            if (round_px > 0) {
                // distance from the nearest corner centre, in source pixels
                float sx = ((float)x + 0.5f) * w / tw, sy = ((float)y + 0.5f) * h / th;
                float cx = sx < round_px ? round_px : (sx > w - round_px ? w - round_px : sx);
                float cy = sy < round_px ? round_px : (sy > h - round_px ? h - round_px : sy);
                float dx = sx - cx, dy = sy - cy;
                float d = sqrtf(dx * dx + dy * dy);
                float cov = round_px - d + 0.5f * w / tw;       // ~1 texel AA band
                cov = cov < 0 ? 0 : cov > 1 ? 1 : cov;
                a = (uint32_t)(a * cov + 0.5f);
            }
            px[y * tw + x] = ((acc[0] + 2) / 4) | ((acc[1] + 2) / 4) << 8 | ((acc[2] + 2) / 4) << 16 | a << 24;
        }
    }
    *out_w=tw; *out_h=th;
    return px;
}

int ugfx_stream_name(utex *t, int w, int h)
{
    if (!ok || w<=0 || h<=0) return -1;
    int id=-1;
    for (int i=0; i<IMG_IDS; i++) if (!img_used[i]) { id=i; break; }
    if (id<0) return -1;
    img_used[id]=1; t->id=IMG_ID0+id; t->w=w; t->h=h;
    return 0;
}

int ugfx_tex_prepared(utex *t, const uint32_t *px, int tw, int th, int w, int h, int mipmaps)
{
    t->id=0;
    if (!px || tw<=0 || th<=0 || ugfx_stream_name(t,w,h)) return -1;
    // The rows around the middle that are opaque from edge to edge (art with rounded
    // corners: all but the corner rows), less two texels for filtering: a shadow
    // under them cannot show (ugfx_image_uv).
    int r0=th/2, r1=th/2-1;
    for (int up=1; up>=0; up--)
        for (int y=up?th/2-1:th/2; y>=0 && y<th; y+=up?-1:1) {
            const uint32_t *row=px+(size_t)y*tw; int x=0;
            while (x<tw && (row[x]>>24)==255) x++;
            if (x<tw) break;
            if (up) r0=y; else r1=y;
        }
    t->op0=t->op1=0;
    t->opaque=r0==0 && r1==th-1;
    if (r1-r0>=8) { t->op0=(float)(r0+2)/th; t->op1=(float)(r1-1)/th; }
    bind(t->id);
    if (mipmaps) upload_mips((uint32_t *)px,tw,th);
    else {
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,tw,th,0,GL_RGBA,GL_UNSIGNED_BYTE,px);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    }
    return 0;
}

int ugfx_tex_argb(utex *t, const uint32_t *argb, int w, int h, int stride,
                  float round_px, int max_side)
{
    t->id=0;
    int tw,th;
    uint32_t *px=ugfx_prepare_thumb(argb,w,h,stride,round_px,max_side,&tw,&th);
    if (!px) return -1;
    int result=ugfx_tex_prepared(t,px,tw,th,w,h,1);
    free(px);
    return result;
}

#if UI_STUB_DATA
void ugfx_mock_texture(unsigned texture, const uint32_t *rgba, int w, int h)
{
    bind(texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}
#endif

void ugfx_tex_free(utex *t)
{
    if (!t || !t->id) return;
    GLuint id = t->id;
    if (ok) glDeleteTextures(1, &id);
    if (id >= IMG_ID0 && id < IMG_ID0 + IMG_IDS) img_used[id - IMG_ID0] = 0;
    if (bound == id) bound = 0xFFFFFFFFu;
    t->id = 0;
}

// ------------------------------------------------------------------ frame
int ugfx_init(int w, int h)
{
    if (ok) return 0;
    W = w; H = h;
#ifdef UI_RASTER_W
    raster_w = UI_RASTER_W; raster_h = UI_RASTER_H;
#else
    raster_w = w; raster_h = h;
#endif
    pgl_init(raster_w, raster_h);
    memset(img_used, 0, sizeof img_used);
    bound = 0xFFFFFFFFu;
    ok = 1;
    if (load_atlas()) { ok = 0; return -1; }
    load_logos();
    return 0;
}

void ugfx_shutdown(void)
{
    if (!ok) return;
    pgl_shutdown();                      // frees every texture + GPU buffers
    memset(img_used, 0, sizeof img_used);
    memset(logo_tex, 0, sizeof logo_tex);
    ok = 0;
    bound = 0xFFFFFFFFu;
    noise_ok = 0;
}

void ugfx_set_look(const ugfx_look_t *l) { if (l) look = *l; }
int ugfx_fx(void)
{
#if UGFX_FX
    return ok && pgl_fx_status() == PGL_FX_OK;
#else
    return 0;
#endif
}
int ugfx_fx_possible(void)
{
#if UGFX_FX
    return ok && (pgl_fx_status() == PGL_FX_OK || pgl_fx_status() == PGL_FX_OFF);
#else
    return 0;
#endif
}
static int fx_used, fx_used_last;
int ugfx_fx_used(void) { return fx_used_last; }
int ugfx_fx_fault(void)
{
#if UGFX_FX
    return ok && (pgl_fx_status() == PGL_FX_FAULT || pgl_fx_status() == PGL_FX_NOMEM);
#else
    return 0;
#endif
}
int ugfx_glass(void) { return glass_now; }
int ugfx_ring(void) { return ring_now; }

static int clip_on;
int ugfx_plain(void) { return !nxf && !clip_on && galpha >= 1; }   // no scale, clip or fade in effect
void ugfx_begin(void)
{
    glViewport(0, 0, raster_w, raster_h);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, W, H, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glClearColor(((clear_col >> 16) & 255) / 255.0f, ((clear_col >> 8) & 255) / 255.0f, (clear_col & 255) / 255.0f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    clip_on = 0;
    galpha = 1;
    nxf = 0;
    drawn = 0; shp.on = 0;
    has_art = 0; art_blur = 0;
    bar_strip = 0; bd_height = H;
    bd_tex = 0; bd_n = 0; bd_stale = 0; bd_dim = 0;
    ugfx_parents_reset();
    fx_used_last = fx_used; fx_used = 0;
#if UGFX_FX
    int want = look.glass == UGLASS_BLUR || look.ring == URING_SMOKE;
    pgl_fx_set_level(!want ? PGL_FX_SIMPLE : look.quality == UQUALITY_HIGH ? PGL_FX_HIGH : PGL_FX_MEDIUM);
#ifdef PGL_FX_HAS_BLUR_SPREAD
    // bar and dialog glass: Glass blur scales pgl's spread (this process only; read as each
    // frame's blurred copy is taken, so a change shows on the next frame)
#ifdef PGL_FX_FINE_BLUR
    pgl_fx_blur_spread = look.blur;
#else
    pgl_fx_blur_spread = look.blur > 0 ? look.blur * 0.30f : 1.0f;
#endif
#endif
#endif
    fx_on = ugfx_fx();
    glass_now = look.glass == UGLASS_BLUR && !fx_on ? UGLASS_SIMPLE : look.glass;
    ring_now = look.ring == URING_SMOKE && fx_on ? URING_SMOKE : URING_OUTLINE;
}

void ugfx_end(void)
{
    if (ugfx_pre_draw) pre_draw();                        // nothing drawn after it: still the background
    shadow_flush();
#if UGFX_FX
    freeze_end_();
#if defined(PGL_FX_HAS_FULL_LAYER)
    if (frz_held && !frz_used) { pgl_fx_layer_free(FRZ_SLOT); frz_held = 0; }   // not in use any more: its memory back
#endif
    frz_used = 0;
    if (hiding) hiding_off();                             // no frost came (the dialog went): not again until one does
    if (!frost_drawn) frost_ok = 0;
    frost_drawn = 0;
#endif
    pgl_swap();
}

void ugfx_clip(int x, int y, int w, int h)
{
    shadow_flush();
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0) { x = y = 0; w = h = 1; }
    int left = device_x(x), bottom = device_y(H-y-h);
    glViewport(left, bottom, device_x(x+w)-left, device_y(H-y)-bottom);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(x, x + w, y + h, y, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    clip_on = 1;
}

void ugfx_noclip(void)
{
    shadow_flush();
    if (!clip_on) return;
    glViewport(0, 0, raster_w, raster_h);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, W, H, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    clip_on = 0;
}

// ------------------------------------------------------------------ primitives
#define AU(x) ((float)(x) * (1.0f / UI_ATLAS_W))
#define AV(y) ((float)(y) * (1.0f / UI_ATLAS_H))

static inline void vq(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1)
{
    glTexCoord2f(u0, v0); glVertex2f(x0, y0);
    glTexCoord2f(u1, v0); glVertex2f(x1, y0);
    glTexCoord2f(u1, v1); glVertex2f(x1, y1);
    glTexCoord2f(u0, v1); glVertex2f(x0, y1);
}

// centre of the solid block (a texel that is opaque in every mip level used)
#define SOLID_U AU(UI_SHAPE_SOLID_X + UI_SHAPE_SOLID_N / 2)
#define SOLID_V AV(UI_SHAPE_SOLID_Y + UI_SHAPE_SOLID_N / 2)

// Large flat fills go without the texture (the solid atlas texel times the
// colour is the colour): the plain-colour shader costs about half as much per pixel.
#define FLAT_MIN 16384.0f
void ugfx_rect(float x, float y, float w, float h, ucol c)
{
    // The first thing in a frame, the whole screen in the colour it was cleared to: nothing to draw.
    if (cuts && !drawn && !clip_on && !nxf && c == (0xFF000000u | (TK_VOID & 0xFFFFFFu)) && galpha == 1 &&
        x <= 0 && y <= 0 && x + w >= W && y + h >= H) return;
    STAT(w * h >= 0.1f * W * H ? ST_SCRIM : ST_FILL);
    if (w <= 0 || h <= 0 || !(c >> 24)) return;
    int flat = cuts && w * h >= FLAT_MIN;
    if (flat) glDisable(GL_TEXTURE_2D); else bind(ATLAS_ID);
    glBegin(GL_QUADS);
    col(c);
    vq(x, y, x + w, y + h, SOLID_U, SOLID_V, SOLID_U, SOLID_V);
    glEnd();
    if (flat) glEnable(GL_TEXTURE_2D);
}

void ugfx_rect_grad(float x, float y, float w, float h, ucol top, ucol bottom)
{
    STAT(w * h >= 0.1f * W * H ? ST_SCRIM : ST_FILL);
    if (w <= 0 || h <= 0) return;
    int flat = cuts && w * h >= FLAT_MIN;
    if (flat) glDisable(GL_TEXTURE_2D); else bind(ATLAS_ID);
    glBegin(GL_QUADS);
    glTexCoord2f(SOLID_U, SOLID_V);
    col(top);    glVertex2f(x, y); glVertex2f(x + w, y);
    col(bottom); glVertex2f(x + w, y + h); glVertex2f(x, y + h);
    glEnd();
    if (flat) glEnable(GL_TEXTURE_2D);
}

void ugfx_rect_hgrad(float x, float y, float w, float h, ucol left, ucol right)
{
    STAT(w * h >= 0.1f * W * H ? ST_SCRIM : ST_FILL);
    if (w <= 0 || h <= 0) return;
    int flat = cuts && w * h >= FLAT_MIN;
    if (flat) glDisable(GL_TEXTURE_2D); else bind(ATLAS_ID);
    glBegin(GL_QUADS);
    glTexCoord2f(SOLID_U, SOLID_V);
    col(left);  glVertex2f(x, y);
    col(right); glVertex2f(x + w, y); glVertex2f(x + w, y + h);
    col(left);  glVertex2f(x, y + h);
    glEnd();
    if (flat) glEnable(GL_TEXTURE_2D);
}

// 9-slice of a disk-shaped atlas cell (sx,sy,n) over the rect with corner r.
// One cell of a 9-slice, less the part inside the rect `hole` (x0, y0, x1, y1).
static void cell_cut(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const float *hole)
{
    float hx0 = hole[0] > x0 ? hole[0] : x0, hy0 = hole[1] > y0 ? hole[1] : y0;
    float hx1 = hole[2] < x1 ? hole[2] : x1, hy1 = hole[3] < y1 ? hole[3] : y1;
    if (hx0 >= hx1 || hy0 >= hy1) { vq(x0, y0, x1, y1, u0, v0, u1, v1); return; }
#define CU(x) (u0 + (u1 - u0) * ((x) - x0) / (x1 - x0))
#define CV(y) (v0 + (v1 - v0) * ((y) - y0) / (y1 - y0))
    if (hy0 > y0) vq(x0, y0, x1, hy0, u0, v0, u1, CV(hy0));
    if (hy1 < y1) vq(x0, hy1, x1, y1, u0, CV(hy1), u1, v1);
    if (hx0 > x0) vq(x0, hy0, hx0, hy1, u0, CV(hy0), CU(hx0), CV(hy1));
    if (hx1 < x1) vq(hx1, hy0, x1, hy1, CU(hx1), CV(hy0), u1, CV(hy1));
#undef CU
#undef CV
}
static const float *nine_hole;
static void nine(float x, float y, float w, float h, float r, int sx, int sy, int n, ucol c)
{
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    float xs[4] = { x, x + r, x + w - r, x + w };
    float ys[4] = { y, y + r, y + h - r, y + h };
    float us[4] = { AU(sx), AU(sx + n / 2.0f), AU(sx + n / 2.0f), AU(sx + n) };
    float vs[4] = { AV(sy), AV(sy + n / 2.0f), AV(sy + n / 2.0f), AV(sy + n) };
    bind(ATLAS_ID);
    glBegin(GL_QUADS);
    col(c);
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++) {
            if (xs[i + 1] <= xs[i] || ys[j + 1] <= ys[j]) continue;
            if (nine_hole) cell_cut(xs[i], ys[j], xs[i + 1], ys[j + 1], us[i], vs[j], us[i + 1], vs[j + 1], nine_hole);
            else vq(xs[i], ys[j], xs[i + 1], ys[j + 1], us[i], vs[j], us[i + 1], vs[j + 1]);
        }
    glEnd();
}

// A rounded rect less a hole (whole pixels of opaque art drawn over it next).
void ugfx_rrect_hole(float x, float y, float w, float h, float r, ucol c, const float *hole)
{
    if (!hole) { ugfx_rrect(x, y, w, h, r, c); return; }
    STAT(ST_FILL);
    if (w <= 0 || h <= 0 || !(c >> 24)) return;
    nine_hole = hole;
    nine(x, y, w, h, r < 0.5f ? 0.5f : r, UI_SHAPE_DISK_X, UI_SHAPE_DISK_Y, UI_SHAPE_DISK_N, c);
    nine_hole = 0;
}
void ugfx_rrect(float x, float y, float w, float h, float r, ucol c)
{
    STAT(ST_FILL);
    if (w <= 0 || h <= 0 || !(c >> 24)) return;
    if (r < 0.5f) { ugfx_rect(x, y, w, h, c); return; }
    nine(x, y, w, h, r, UI_SHAPE_DISK_X, UI_SHAPE_DISK_Y, UI_SHAPE_DISK_N, c);
}

void ugfx_glow(float x, float y, float w, float h, float r, float spread, ucol c)
{
    STAT(ST_SHADOW);
    if (spread <= 0 || !(c >> 24)) return;
    // Held back until the next drawing call: if that is opaque art (a tile over its
    // shadow), the shadow is drawn without the part the art hides.
    if (cuts && !nxf && galpha == 1) { shp.on = 1; shp.x = x; shp.y = y; shp.w = w; shp.h = h; shp.r = r; shp.spread = spread; shp.c = c; return; }
    float R = r + spread;
    nine(x - spread, y - spread, w + 2 * spread, h + 2 * spread, R,
         UI_SHAPE_SOFT_X, UI_SHAPE_SOFT_Y, UI_SHAPE_SOFT_N, c);
}
static void shadow_out(const float *hole)
{
    shp.on = 0;
    STAT0(ST_SHADOW);
    nine_hole = hole;
    nine(shp.x - shp.spread, shp.y - shp.spread, shp.w + 2 * shp.spread, shp.h + 2 * shp.spread, shp.r + shp.spread,
         UI_SHAPE_SOFT_X, UI_SHAPE_SOFT_Y, UI_SHAPE_SOFT_N, shp.c);
    nine_hole = 0;
}
static void shadow_flush(void) { if (shp.on) shadow_out(0); }

// A glow that lies only outside the rounded rect (nothing over the rect
// itself), so it can be drawn after everything else: the focus overlay. Full
// strength for `spread` px, then fading out over `blur` px.
void ugfx_glow_ring(float x, float y, float w, float h, float r, float spread, float blur, ucol c)
{
    STAT(ST_SHADOW);
    if (w <= 0 || h <= 0 || !(c >> 24)) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < 0) r = 0;
    enum { SEG = 8, NP = 4 * (SEG + 1), NB = 5 };
    static const float fd[NB + 1] = { 0, 0, 0.25f, 0.5f, 0.75f, 1 };       // band edges: spread + fd * blur
    static const float fa[NB + 1] = { 1, 1, 0.55f, 0.25f, 0.08f, 0 };       // alpha there (soft disk falloff)
    float px[NP], py[NP], nx[NP], ny[NP];
    float ccx[4] = { x + r, x + w - r, x + w - r, x + r }, ccy[4] = { y + r, y + r, y + h - r, y + h - r };
    for (int k = 0, n = 0; k < 4; k++)
        for (int i = 0; i <= SEG; i++, n++) {
            float a = (float)M_PI * (1.0f + 0.5f * k) + (float)M_PI * 0.5f * i / SEG;
            nx[n] = cosf(a); ny[n] = sinf(a);
            px[n] = ccx[k] + r * nx[n]; py[n] = ccy[k] + r * ny[n];
        }
    bind(ATLAS_ID);
    glBegin(GL_QUADS);
    glTexCoord2f(SOLID_U, SOLID_V);
    for (int b = 0; b < NB; b++) {
        float d0 = (b ? spread : 0) + fd[b] * blur, d1 = spread + fd[b + 1] * blur;
        if (b == 0) d1 = spread;
        ucol c0 = ucol_a(c, fa[b]), c1 = ucol_a(c, fa[b + 1]);
        for (int i = 0; i < NP; i++) {
            int j = (i + 1) % NP;
            col(c0); glVertex2f(px[i] + nx[i] * d0, py[i] + ny[i] * d0); glVertex2f(px[j] + nx[j] * d0, py[j] + ny[j] * d0);
            col(c1); glVertex2f(px[j] + nx[j] * d1, py[j] + ny[j] * d1); glVertex2f(px[i] + nx[i] * d1, py[i] + ny[i] * d1);
        }
    }
    glEnd();
}

void ugfx_circle(float cx, float cy, float r, ucol c)
{
    STAT(ST_FILL);
    ugfx_rrect(cx - r, cy - r, 2 * r, 2 * r, r, c);
}

// Rounded outline: straight edges as quads, corners as annulus strips.
void ugfx_rrect_line(float x, float y, float w, float h, float r, float t, ucol c)
{
    STAT(ST_FILL);
    if (w <= 0 || h <= 0 || t <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < t) r = t;
    ugfx_rect(x + r, y, w - 2 * r, t, c);
    ugfx_rect(x + r, y + h - t, w - 2 * r, t, c);
    ugfx_rect(x, y + r, t, h - 2 * r, c);
    ugfx_rect(x + w - t, y + r, t, h - 2 * r, c);
    float cxs[4] = { x + r, x + w - r, x + w - r, x + r };
    float cys[4] = { y + r, y + r, y + h - r, y + h - r };
    float a0s[4] = { (float)M_PI, 1.5f * (float)M_PI, 0, 0.5f * (float)M_PI };
    const int seg = 10;
    bind(ATLAS_ID);
    glBegin(GL_QUADS);
    col(c);
    glTexCoord2f(SOLID_U, SOLID_V);
    for (int k = 0; k < 4; k++)
        for (int i = 0; i < seg; i++) {
            float a = a0s[k] + (float)M_PI * 0.5f * i / seg;
            float b = a0s[k] + (float)M_PI * 0.5f * (i + 1) / seg;
            float ca = cosf(a), sa = sinf(a), cb = cosf(b), sb = sinf(b);
            glVertex2f(cxs[k] + ca * r, cys[k] + sa * r);
            glVertex2f(cxs[k] + cb * r, cys[k] + sb * r);
            glVertex2f(cxs[k] + cb * (r - t), cys[k] + sb * (r - t));
            glVertex2f(cxs[k] + ca * (r - t), cys[k] + sa * (r - t));
        }
    glEnd();
}


static ucol grad3(float f, ucol top, ucol mid, float at, ucol bottom)
{
    if (f <= at) return ucol_mix(top, mid, at > 0 ? f / at : 1);
    return ucol_mix(mid, bottom, at < 1 ? (f - at) / (1 - at) : 1);
}

// Rounded rect with a vertical three-stop gradient (top -> mid at `at` -> bottom).
void ugfx_rrect_grad(float x, float y, float w, float h, float r, ucol top, ucol mid, float at, ucol bottom)
{
    STAT(ST_FILL);
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int sx = UI_SHAPE_DISK_X, sy = UI_SHAPE_DISK_Y, n = UI_SHAPE_DISK_N;
    float xs[4] = { x, x + r, x + w - r, x + w };
    float us[4] = { AU(sx), AU(sx + n / 2.0f), AU(sx + n / 2.0f), AU(sx + n) };
    float ys[5], vs[5];
    int ny = 0;
    float ym = y + at * h;
    ys[ny] = y; vs[ny++] = AV(sy);
    if (ym > y && ym < y + r) { ys[ny] = ym; vs[ny++] = AV(sy + n / 2.0f * (ym - y) / r); }
    ys[ny] = y + r; vs[ny++] = AV(sy + n / 2.0f);
    if (ym > y + r && ym < y + h - r) { ys[ny] = ym; vs[ny++] = AV(sy + n / 2.0f); }
    ys[ny] = y + h - r; vs[ny++] = AV(sy + n / 2.0f);
    ys[ny] = y + h; vs[ny++] = AV(sy + n);
    bind(ATLAS_ID);
    glBegin(GL_QUADS);
    for (int j = 0; j + 1 < ny; j++) {
        if (ys[j + 1] <= ys[j]) continue;
        ucol c0 = grad3((ys[j] - y) / h, top, mid, at, bottom), c1 = grad3((ys[j + 1] - y) / h, top, mid, at, bottom);
        for (int i = 0; i < 3; i++) {
            if (xs[i + 1] <= xs[i]) continue;
            col(c0); glTexCoord2f(us[i], vs[j]);         glVertex2f(xs[i], ys[j]);
                     glTexCoord2f(us[i + 1], vs[j]);     glVertex2f(xs[i + 1], ys[j]);
            col(c1); glTexCoord2f(us[i + 1], vs[j + 1]); glVertex2f(xs[i + 1], ys[j + 1]);
                     glTexCoord2f(us[i], vs[j + 1]);     glVertex2f(xs[i], ys[j + 1]);
        }
    }
    glEnd();
}

// ------------------------------------------------------------------ text
static int tnum;
void ugfx_tnum(int on) { tnum = on; }

static unsigned next_cp(const char **ps)
{
    const unsigned char *s = (const unsigned char *)*ps;
    unsigned c = *s++;
    if (c >= 0xC0 && c < 0xE0 && (s[0] & 0xC0) == 0x80) { c = ((c & 31) << 6) | (s[0] & 63); s++; }
    else if (c >= 0xE0 && c < 0xF0 && (s[0] & 0xC0) == 0x80 && (s[1] & 0xC0) == 0x80) {
        c = ((c & 15) << 12) | ((s[0] & 63) << 6) | (s[1] & 63); s += 2;
    } else if (c >= 0xF0) { while ((*s & 0xC0) == 0x80) s++; c = '?'; }
    *ps = (const char *)s;
    return c;
}

static const ui_glyph_t *glyph(const ui_font_t *f, unsigned c)
{
    int i = (tnum && c >= '0' && c <= '9') ? UI_GLYPH_TNUM0 + (int)(c - '0') : ui_glyph_index(c);
    if (i < 0) i = '?' - 32;
    const ui_glyph_t *g = &f->g[i];
    if (!g->adv64 && c != ' ') g = &f->g['?' - 32];
    return g;
}

static inline float adv(const ui_font_t *f, const ui_glyph_t *g)
{
    return g->adv64 / 64.0f + (float)f->track * f->size / 1000.0f;
}

float ugfx_line(int font) { return (float)ui_fonts[font].line; }

float ugfx_text_w(int font, const char *s)
{
    const ui_font_t *f = &ui_fonts[font];
    float w = 0;
    while (s && *s) w += adv(f, glyph(f, next_cp(&s)));
    return w;
}

// Baseline: the em box is centred in the line box (CSS half-leading).
static float base_y(const ui_font_t *f, float y)
{
    return floorf(y + (f->line - (f->ascent + f->descent)) / 2.0f + f->ascent + 0.5f);
}

static float draw_run(const ui_font_t *f, float x, float y, const char *s, const char *end)
{
    float base = base_y(f, y);
    while (*s && (!end || s < end)) {
        const ui_glyph_t *g = glyph(f, next_cp(&s));
        if (g->w) {
            float x0 = floorf(x + 0.5f) + g->ox, y0 = base + g->oy;
            vq(x0, y0, x0 + g->w, y0 + g->h, AU(g->x), AV(g->y), AU(g->x + g->w), AV(g->y + g->h));
        }
        x += adv(f, g);
    }
    return x;
}

float ugfx_text(int font, float x, float y, ucol c, const char *s)
{
    if (!s || !*s) return 0;
    // STAT may draw the deferred picture background and bind its texture.
    STAT(ST_TEXT);
    bind(ATLAS_ID);
    glBegin(GL_QUADS);
    col(c);
    float e = draw_run(&ui_fonts[font], x, y, s, 0);
    glEnd();
    return e - x;
}

#define ELLIPSIS "\xE2\x80\xA6"
float ugfx_text_fit(int font, float x, float y, ucol c, const char *s, float max_w)
{
    if (!s) return 0;
    if (ugfx_text_w(font, s) <= max_w) return ugfx_text(font, x, y, c, s);
    const ui_font_t *f = &ui_fonts[font];
    float dots = ugfx_text_w(font, ELLIPSIS);
    const char *p = s, *cut = s;
    float acc = 0;
    while (*p) {
        const char *q = p;
        float a = adv(f, glyph(f, next_cp(&q)));
        if (acc + a + dots > max_w) break;
        acc += a;
        p = q;
        if (*p != ' ') cut = p;
    }
    STAT(ST_TEXT);
    bind(ATLAS_ID);
    glBegin(GL_QUADS);
    col(c);
    float e = draw_run(f, x, y, s, cut);
    e = draw_run(f, e, y, ELLIPSIS, 0);
    glEnd();
    return e - x;
}

// Next line break: returns the end of the line starting at s.
static const char *wrap_line(const ui_font_t *f, const char *s, float max_w)
{
    const char *p = s, *brk = 0;
    float w = 0;
    while (*p && *p != '\n') {
        const char *q = p;
        unsigned cp = next_cp(&q);
        float a = adv(f, glyph(f, cp));
        if (w + a > max_w && p > s) break;
        w += a;
        p = q;
        if (cp == ' ') brk = p;
    }
    if (!*p || *p == '\n') return p;
    return brk ? brk : p;
}

static int wrap(int font, float x, float y, ucol c, const char *s, float max_w, int max_lines, int draw)
{
    if (!s) return 0;
    const ui_font_t *f = &ui_fonts[font];
    int lines = 0;
    while (*s && lines < max_lines) {
        const char *end = wrap_line(f, s, max_w);
        if (draw) {
            if (lines == max_lines - 1 && *end && *end != '\n') {
                char tmp[512];
                int n = 0;
                while (s[n] && s[n] != '\n' && n < 511) { tmp[n] = s[n]; n++; }
                tmp[n] = 0;
                ugfx_text_fit(font, x, y + lines * f->line, c, tmp, max_w);
                return lines + 1;
            }
            STAT(ST_TEXT);
            bind(ATLAS_ID);
            glBegin(GL_QUADS);
            col(c);
            draw_run(f, x, y + lines * f->line, s, end);
            glEnd();
        }
        lines++;
        s = end;
        while (*s == ' ') s++;
        if (*s == '\n') s++;
    }
    return lines;
}

int ugfx_text_wrap(int font, float x, float y, ucol c, const char *s, float max_w, int max_lines)
{
    return wrap(font, x, y, c, s, max_w, max_lines, 1);
}
int ugfx_text_lines(int font, const char *s, float max_w, int max_lines)
{
    return wrap(font, 0, 0, 0, s, max_w, max_lines, 0);
}

// ------------------------------------------------------------------ icons, logos, transforms
static const int icon_sizes[UI_ICON_NSIZES] = UI_ICON_SIZES;
static int icon_level(float size)
{
    for (int i = 0; i < UI_ICON_NSIZES; i++) if (icon_sizes[i] >= size - 0.5f) return i;
    return UI_ICON_NSIZES - 1;
}

void ugfx_icon(int icon, float x, float y, float size, ucol c)
{
    STAT(ST_TEXT);
    if (icon < 0 || icon >= UI_ICON_COUNT) return;
    int l = icon_level(size), n = icon_sizes[l];
    int ix = ui_icon_xy[icon][l][0], iy = ui_icon_xy[icon][l][1];
    if (n == (int)size) { x = floorf(x + 0.5f); y = floorf(y + 0.5f); }
    bind(ATLAS_ID);
    glBegin(GL_QUADS);
    col(c);
    vq(x, y, x + size, y + size, AU(ix), AV(iy), AU(ix + n), AV(iy + n));
    glEnd();
}

void ugfx_icon_rot(int icon, float cx, float cy, float size, float angle, ucol c)
{
    STAT(ST_TEXT);
    if (icon < 0 || icon >= UI_ICON_COUNT) return;
    int l = icon_level(size), n = icon_sizes[l];
    int ix = ui_icon_xy[icon][l][0], iy = ui_icon_xy[icon][l][1];
    float h = size / 2, ca = cosf(angle) * h, sa = sinf(angle) * h;
    bind(ATLAS_ID);
    glBegin(GL_QUADS);
    col(c);
    glTexCoord2f(AU(ix), AV(iy));         glVertex2f(cx - ca + sa, cy - sa - ca);
    glTexCoord2f(AU(ix + n), AV(iy));     glVertex2f(cx + ca + sa, cy + sa - ca);
    glTexCoord2f(AU(ix + n), AV(iy + n)); glVertex2f(cx + ca - sa, cy + sa + ca);
    glTexCoord2f(AU(ix), AV(iy + n));     glVertex2f(cx - ca - sa, cy - sa + ca);
    glEnd();
}

// Logos: each in its own power-of-two texture, top-left, drawn 1:1.
static int logo_pot[UI_LOGO_COUNT][2];
static void load_logos(void)
{
    for (int k = 0; k < UI_LOGO_COUNT; k++) {
        const ui_logo_t *L = &ui_logos[k];
        int tw = 1, th = 1;
        while (tw < L->w) tw *= 2;
        while (th < L->h) th *= 2;
        uint32_t *px = calloc((size_t)tw * th, 4);
        if (!px) continue;
        unsigned n = 0;
        for (unsigned i = 0; i + 1 < L->rle_len; i += 2)
            for (unsigned r = 0; r < L->rle[i] && n < (unsigned)(L->w * L->h); r++, n++) {
                uint32_t v = L->rle[i + 1];          // ARGB -> RGBA bytes (R first)
                px[(n / L->w) * tw + n % L->w] = (v & 0xFF00FF00u) | ((v >> 16) & 255) | ((v & 255) << 16);
            }
        int id = -1;
        for (int i = 0; i < IMG_IDS; i++) if (!img_used[i]) { id = i; break; }
        if (id >= 0) {
            img_used[id] = 1;
            logo_tex[k].id = IMG_ID0 + id; logo_tex[k].w = L->w; logo_tex[k].h = L->h;
            logo_pot[k][0] = tw; logo_pot[k][1] = th;
            bind(logo_tex[k].id);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        free(px);
    }
}

int ugfx_logo_w(int k) { return k >= 0 && k < UI_LOGO_COUNT ? ui_logos[k].w : 0; }
int ugfx_logo_h(int k) { return k >= 0 && k < UI_LOGO_COUNT ? ui_logos[k].h : 0; }
void ugfx_logo(int k, float x, float y, float a)
{
    STAT(ST_TEXT);
    if (k < 0 || k >= UI_LOGO_COUNT || !logo_tex[k].id) return;
    x = floorf(x + 0.5f); y = floorf(y + 0.5f);
    ugfx_image_uv(&logo_tex[k], x, y, (float)ui_logos[k].w, (float)ui_logos[k].h, 0, 0,
                  (float)ui_logos[k].w / logo_pot[k][0], (float)ui_logos[k].h / logo_pot[k][1],
                  ucol_a(0xFFFFFFFFu, a));
}

void ugfx_push_scale(float cx, float cy, float s)
{
    shadow_flush();
    if (nxf < 8) { xf[nxf].cx = cx; xf[nxf].cy = cy; xf[nxf].s = s; }
    nxf++;
    glPushMatrix();
    glTranslatef(cx, cy, 0);
    glScalef(s, s, 1);
    glTranslatef(-cx, -cy, 0);
}
void ugfx_pop(void) { shadow_flush(); glPopMatrix(); if (nxf > 0) nxf--; }

// ------------------------------------------------------------------ glass
// Where a point lands on the screen under the ugfx_push_scale stack.
static void to_screen(float *x, float *y)
{
    for (int i = (nxf < 8 ? nxf : 8) - 1; i >= 0; i--) {
        *x = xf[i].cx + (*x - xf[i].cx) * xf[i].s;
        *y = xf[i].cy + (*y - xf[i].cy) * xf[i].s;
    }
}

void ugfx_backdrop_stale(void) { bd_stale = 1; }
void ugfx_backdrop_dim(ucol shade) { bd_dim = shade; }

#if UGFX_FX
// The blurred screen so far (a new one after ugfx_backdrop_stale(), while
// pgl has slots left), or 0.
static unsigned backdrop(void)
{
    if (ugfx_pre_draw) pre_draw();                        // the copy must have the background in it
    shadow_flush();
    // A fixed slot keeps the strip allocation stable. 160 includes padding
    // below the pills for the filter. Never stretch a strip over a dialog.
    int height = bar_strip ? 160 : H;
    if ((!bd_tex || bd_stale || bd_height != height) && bd_n < PGL_FX_BACKDROPS - 1) {
        unsigned flags = 0;
#ifdef PGL_FX_IF_SAME
        if (cuts) flags |= PGL_FX_IF_SAME;
#endif
#ifdef PGL_FX_FINE_BLUR
        flags |= PGL_FX_FINE_BLUR;
#endif
        int slot = bar_strip ? PGL_FX_BACKDROPS - 1 : bd_n;
        unsigned t = pgl_fx_backdrop(slot, 0, 0, raster_w, device_y(height), flags);
        bound = 0xFFFFFFFFu;
        if (t) {
            bd_tex = t; bd_height = height; bd_dim = 0;
            if (!bar_strip) bd_n++;
        }
    }
    if (height != bd_height) return 0;
    bd_stale = 0;
    return bd_tex;
}
void ugfx_backdrop_now(void) { if (glass_now) { bd_stale = 1; backdrop(); } }
#else
void ugfx_backdrop_now(void) {}
#endif
#if UGFX_FX
static int glass_blur_over(float x, float y, float w, float h, float r, float keep, ucol over);
static int glass_blur(float x, float y, float w, float h, float r, float keep) { return glass_blur_over(x, y, w, h, r, keep, 0); }
#endif
// Draws hidden until the frost (ugfx_hide_until_frost): on while hiding; the
// last frame's frost came out whole (so this frame's will: it is opaque).
// The screen frozen under a dialog that is fading in: everything up to the first
// blurred copy (or the frost) is drawn into a full-resolution layer, and the layer
// onto the frame. pgl keeps the layer while those draws stay the same
// (PGL_FX_IF_SAME), so a still screen is drawn once and then costs one quad a
// frame. The layer (about 8 MB at 1080p) is freed at the end of the first frame
// that does not use it.
void ugfx_freeze_begin(void)
{
#if UGFX_FX && defined(PGL_FX_HAS_FULL_LAYER)
    if (!fx_on || frz_open || ugfx_any_drawn() || nxf || clip_on) return;
    if (pgl_fx_layer_begin(FRZ_SLOT, 0, 0, raster_w, raster_h, PGL_FX_LAYER_FULL | PGL_FX_IF_SAME)) frz_open = frz_used = frz_held = 1;
#endif
}
static void freeze_end_(void)
{
#if UGFX_FX && defined(PGL_FX_HAS_FULL_LAYER)
    if (!frz_open) return;
    if (ugfx_pre_draw) pre_draw();                        // (the background belongs in it)
    shadow_flush();
    frz_open = 0;
    unsigned t = pgl_fx_layer_end();
    if (!t) return;
    bind(t);                                             // opaque content, 1:1: copied, not blended
    glDisable(GL_BLEND);
    glBegin(GL_QUADS);
    glColor4f(1, 1, 1, 1);
    vq(0, 0, (float)W, (float)H, 0, 0, 1, 1);
    glEnd();
    glEnable(GL_BLEND);
#endif
}
void ugfx_freeze_end(void) { freeze_end_(); }
void ugfx_hide_until_frost(void)
{
#if UGFX_FX && defined(PGL_FX_HAS_UNSEEN)
    if (glass_now == UGLASS_BLUR && fx_on && frost_ok && !hiding) { pgl_fx_unseen(1); hiding = 1; }
#endif
}
static void hiding_off(void)
{
#if UGFX_FX && defined(PGL_FX_HAS_UNSEEN)
    if (hiding) { shadow_flush(); pgl_fx_unseen(0); hiding = 0; }
#endif
}
// A dialog's scrim with Glass blur on: the whole screen as it is now, blurred, faded in by a,
// with the scrim's tint (colour and alpha) over it in the same pass. One more blurred copy
// while it shows; a still screen pays once. 0: not drawn (draw the scrim plainly).
int ugfx_frost_screen_tint(float a, ucol tint)
{
#if UGFX_FX
    int was = hiding;
    freeze_end_();
    if (ugfx_pre_draw) pre_draw();                        // (still hidden: the copy needs it, the frost covers it)
    hiding_off();
    int ok = 0;
    if (glass_now == UGLASS_BLUR && fx_on && a > 0.01f) {
        float ga = galpha;
        galpha = a;                                      // (the frame's copy so far: a new one costs a frame at 30 fps)
        ok = glass_blur_over(0, 0, (float)W, (float)H, 0, 1.0f, tint);
        galpha = ga;
    }
    // Opaque and whole: what was drawn before it may be hidden next frame (it covers all of it).
    frost_ok = ok && a >= 1 && !nxf && !clip_on;
    frost_drawn = 1;
    if (was && !frost_ok) ugfx_rect(0, 0, (float)W, (float)H, TK_VOID);   // (one frame without it: a plain backdrop)
    return ok;
#else
    (void)a; (void)tint;
    return 0;
#endif
}
void ugfx_frost_screen(float a) { ugfx_frost_screen_tint(a, 0); }
#if UGFX_FX

// The rounded rect as blurred glass: the disk 9-slice as the shape, the
// backdrop behind each vertex, lighter towards the top.
static int glass_blur_over(float x, float y, float w, float h, float r, float keep, ucol over)
{
    STAT(ST_GLASS);
    unsigned bd = backdrop();
    if (!bd) return 0;
    float mix = 1 - keep;
    float p[4] = { (float)((look.tint >> 16) & 255) / 255 * mix, (float)((look.tint >> 8) & 255) / 255 * mix,
                   (float)(look.tint & 255) / 255 * mix, keep };
    if (bd_dim >> 24) {                                  // the copy is older than a flat shade drawn since: shade it here
        float a = (float)(bd_dim >> 24) / 255;
        p[0] += (float)((bd_dim >> 16) & 255) / 255 * a * keep;
        p[1] += (float)((bd_dim >> 8) & 255) / 255 * a * keep;
        p[2] += (float)(bd_dim & 255) / 255 * a * keep;
        p[3] = keep * (1 - a);
    }
    // A flat colour `over` (alpha s) drawn over this glass, folded in: one pass. The glass at
    // opacity a then the colour leave (1-s)(1-a) of what was there: opacity k = 1 - that, and
    // the glass colour G becomes (s*S + (1-s)*a*G) / k.
    float op = galpha, lscale = 1;
    if (over >> 24) {
        float s = (float)(over >> 24) / 255, k = 1 - (1 - s) * (1 - galpha);
        float g = (1 - s) * galpha / k;
        p[0] = p[0] * g + (float)((over >> 16) & 255) / 255 * s / k;
        p[1] = p[1] * g + (float)((over >> 8) & 255) / 255 * s / k;
        p[2] = p[2] * g + (float)(over & 255) / 255 * s / k;
        p[3] *= g;
        lscale = g; op = k;
    }
    if (!pgl_fx_begin(PGL_FX_GLASS, p, 4)) return 0;
    fx_used = 1;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int sx = UI_SHAPE_DISK_X, sy = UI_SHAPE_DISK_Y, n = UI_SHAPE_DISK_N;
    if (r < 0.5f) { sx = UI_SHAPE_SOLID_X; sy = UI_SHAPE_SOLID_Y; n = UI_SHAPE_SOLID_N; r = 0; }
    float xs[4] = { x, x + r, x + w - r, x + w }, ys[4] = { y, y + r, y + h - r, y + h };
    float us[4] = { AU(sx), AU(sx + n / 2.0f), AU(sx + n / 2.0f), AU(sx + n) };
    float vs[4] = { AV(sy), AV(sy + n / 2.0f), AV(sy + n / 2.0f), AV(sy + n) };
    float lift = look.light ? 0.0f : 0.035f;
    bind(ATLAS_ID);
    pgl_fx_tex2(bd);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);         // the programs give premultiplied colour
    glBegin(GL_QUADS);
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++) {
            if (xs[i + 1] <= xs[i] || ys[j + 1] <= ys[j]) continue;
            for (int k = 0; k < 4; k++) {
                int ii = i + (k == 1 || k == 2), jj = j + (k >= 2);
                float px = xs[ii], py = ys[jj];
                to_screen(&px, &py);
                glColor4f(px / (float)W, py / (float)bd_height, op, lift * lscale * (1 - (ys[jj] - y) / h));
                glTexCoord2f(us[ii], vs[jj]);
                glVertex2f(xs[ii], ys[jj]);
            }
        }
    glEnd();
    pgl_fx_end();
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    return 1;
}
#endif

// The background picture, heavily blurred, once per background (ui.c bakes
// it small, so it costs one tiny texture): card glass samples it at its own
// screen position, so a card is frosted over a blurred copy of what is
// behind it without blurring the screen every frame. Plain quads (bands that
// follow the corners), so no GPU effect is involved.
// The complete background is now in the command list, including both
// sides of any crossfade. Use one full-screen slot for all card interiors.
// Other surfaces can capture a later layer without changing this texture.
void ugfx_art_backdrop(void)
{
    has_art = 1;
    art_blur = 0;
#if UGFX_FX
    if (glass_now != UGLASS_BLUR || !fx_on || bd_n >= PGL_FX_BACKDROPS - 1) return;
    if (ugfx_pre_draw) pre_draw();
    shadow_flush();
    unsigned flags = PGL_FX_IF_SAME;
#ifdef PGL_FX_FINE_BLUR
    flags |= PGL_FX_FINE_BLUR;
#endif
    art_blur = pgl_fx_backdrop(bd_n, 0, 0, raster_w, raster_h, flags);
    if (art_blur) bd_n++;
    bound = 0xFFFFFFFFu;
    ugfx_backdrop_stale();
#endif
}

static const utex *blur_bg;
void ugfx_blur_bg(const utex *t) { blur_bg = t && t->id ? t : 0; }
// The next surface's hole (ugfx_surface_hole): opaque art drawn over it next.
static float surf_hole[4];
static int surf_hole_on;
void ugfx_surface_hole(float x0, float y0, float x1, float y1)
{
    surf_hole[0] = x0; surf_hole[1] = y0; surf_hole[2] = x1; surf_hole[3] = y1;
    surf_hole_on = x1 > x0 && y1 > y0;
}
static void bf_vertex(float px, float py)
{
    float sx = px, sy = py;
    to_screen(&sx, &sy);
    glTexCoord2f(sx / (float)W, sy / (float)H);
    glVertex2f(px, py);
}
static void blur_fill_hole(float x, float y, float w, float h, float r, const float *hole);
static void blur_fill(float x, float y, float w, float h, float r) { blur_fill_hole(x, y, w, h, r, 0); }
static void blur_fill_hole(float x, float y, float w, float h, float r, const float *hole)
{
    unsigned source = has_art ? art_blur : blur_bg ? blur_bg->id : 0;
    if (!source) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    enum { SEG = 6 };
    float ys[2 * SEG + 2], in[2 * SEG + 2];
    int n = 0;
    for (int i = 0; i <= SEG; i++) {                      // the top corners' bands, then the bottom's
        float a = (float)i / SEG * 1.5707963f;
        ys[n] = y + r - r * cosf(a); in[n++] = r - r * sinf(a);
    }
    for (int i = 0; i <= SEG; i++) {
        float a = (float)i / SEG * 1.5707963f;
        ys[n] = y + h - r + r * sinf(a); in[n++] = r - r * cosf(a);
    }
    bind(source);
    glBegin(GL_QUADS);
    col(0xFFFFFFFFu);
    for (int k = 0; k + 1 < n; k++) {
        if (ys[k + 1] <= ys[k]) continue;
        float px[4] = { x + in[k], x + w - in[k], x + w - in[k + 1], x + in[k + 1] };
        float py[4] = { ys[k], ys[k], ys[k + 1], ys[k + 1] };
        float lmax = fmaxf(px[0], px[3]), rmin = fminf(px[1], px[2]);
        if (hole && hole[0] > lmax && hole[2] < rmin && hole[1] < py[2] && hole[3] > py[0]) {
            // the band around the hole: above and below it whole, beside it in two pieces
            float t0 = fmaxf(hole[1], py[0]), t1 = fminf(hole[3], py[2]);
            float k0 = (t0 - py[0]) / (py[2] - py[0]), k1 = (t1 - py[0]) / (py[2] - py[0]);
            float l0 = px[0] + (px[3] - px[0]) * k0, l1 = px[0] + (px[3] - px[0]) * k1;
            float r0 = px[1] + (px[2] - px[1]) * k0, r1 = px[1] + (px[2] - px[1]) * k1;
            if (t0 > py[0]) { bf_vertex(px[0], py[0]); bf_vertex(px[1], py[0]); bf_vertex(r0, t0); bf_vertex(l0, t0); }
            bf_vertex(l0, t0); bf_vertex(hole[0], t0); bf_vertex(hole[0], t1); bf_vertex(l1, t1);
            bf_vertex(hole[2], t0); bf_vertex(r0, t0); bf_vertex(r1, t1); bf_vertex(hole[2], t1);
            if (t1 < py[2]) { bf_vertex(l1, t1); bf_vertex(r1, t1); bf_vertex(px[2], py[2]); bf_vertex(px[3], py[2]); }
            continue;
        }
        for (int v = 0; v < 4; v++) bf_vertex(px[v], py[v]);
    }
    glEnd();
}

// Surfaces drawn this frame that a panel or row may sit on (panels, cards, dialogs, toasts):
// one inside them shows what they show, not the background picture again.
static struct { float x, y, w, h; } parent[16];
static int nparent;
void ugfx_parents_reset(void) { nparent = 0; }
static int in_parent(float x, float y, float w, float h)
{
    for (int i = 0; i < nparent; i++)
        if (x >= parent[i].x - 1 && y >= parent[i].y - 1 && x + w <= parent[i].x + parent[i].w + 1 && y + h <= parent[i].y + parent[i].h + 1) return 1;
    return 0;
}
void ugfx_surface(float x, float y, float w, float h, float r, int kind, ucol classic)
{
    if (w <= 0 || h <= 0) return;
    int inside = (kind == USURF_PANEL || kind == USURF_ROW) && in_parent(x, y, w, h);
    if ((kind == USURF_PANEL || kind == USURF_CARD || kind == USURF_DIALOG || kind == USURF_TOAST) && nparent < 16) {
        parent[nparent].x = x; parent[nparent].y = y; parent[nparent].w = w; parent[nparent].h = h; nparent++;
    }
    if (kind == USURF_LIT) {                             // selected tab / section: a lit pill, no underline
        ugfx_rrect(x, y, w, h, r, look.lit);
        if (!look.light) ugfx_rrect_line(x, y, w, h, r, 1, look.rim);
        return;
    }
    const float *hole = surf_hole_on && !nxf ? surf_hole : 0;   // opaque art comes next over this part
    surf_hole_on = 0;
    if (kind == USURF_CARD) {                            // barely there: lifts, never dims, what is behind
        if (glass_now == UGLASS_OFF) { ugfx_rrect_hole(x, y, w, h, r, ucol_a(classic, 0.45f), hole); return; }
        blur_fill_hole(x, y, w, h, r, hole);             // frosted: the blurred background behind it
        ugfx_rrect_hole(x, y, w, h, r, ucol_a(TK_WHITE, look.light ? 0.30f : 0.07f), hole);
        ugfx_rrect_line(x, y, w, h, r, 1, ucol_a(look.rim, 0.9f));
        if (look.light) ugfx_rrect_line(x - 1, y - 1, w + 2, h + 2, r + 1, 1, look.edge);
        return;
    }
    if (glass_now == UGLASS_OFF) { ugfx_rrect(x, y, w, h, r, classic); return; }
    int large = kind == USURF_PANEL || kind == USURF_ROW;
    if (large) {
        // Glass blur on: the blurred background picture behind (as on cards: baked once, a
        // textured rect a frame, never a copy of the screen), then the classic colour, as
        // see-through as glass-panel, so text keeps the contrast it has today
        if (look.glass == UGLASS_BLUR && !inside) blur_fill(x, y, w, h, r);
        ugfx_rrect(x, y, w, h, r, ucol_a(classic, (float)(look.panel >> 24) / 255.0f));
        ugfx_rrect_line(x, y, w, h, r, 1, ucol_a(look.rim, 0.5f));
        if (look.light) ugfx_rrect_line(x - 1, y - 1, w + 2, h + 2, r + 1, 1, look.edge);
        return;
    }
    int blurred = 0;
#if UGFX_FX
    if (glass_now == UGLASS_BLUR && fx_on) blurred = glass_blur(x, y, w, h, r, kind == USURF_BAR && look.keep_bar > 0 ? look.keep_bar : look.keep);
#endif
    if (!blurred) {
        // without blur: dialogs and toasts carry text over anything, so they stay as solid as a panel
        ucol f = kind == USURF_DIALOG || kind == USURF_TOAST ? look.panel : look.fill;
        if (kind == USURF_BUTTON || kind == USURF_FIELD) f = ucol_a(classic, 0.80f);
        ugfx_rrect(x, y, w, h, r, f);
    }
    ugfx_rrect_line(x, y, w, h, r, 1, look.rim);
    ugfx_rrect_line(x - 1, y - 1, w + 2, h + 2, r + 1, 1, look.edge);
}

// ------------------------------------------------------------------ smoke ring
#if UGFX_FX
// State of the one ring: where it is, where it was, and what it is doing.
static struct {
    int id, group, on;                   // what it is round
    float x, y, w, h, r;                 // its rect now
    float fx, fy, fw, fh, fr;            // where it started from (travel) or was (re-form)
    int mode;                            // 0 steady, 1 travelling, 2 thinning at the old place, 3 gathering at the new
    long t0, seen;
} rg;

static void ring_draw(float x, float y, float w, float h, float r, float strength, float dissolve,
                      float mx, float my, float trail, long now_ms)
{
    STAT(ST_RING);
    if (strength <= 0.01f) return;
    if (!noise_ok) {
        enum { NS = 256 };
        unsigned char *nz = malloc(NS * NS * 4);
        if (!nz) return;
        pgl_fx_noise_rgba(nz, NS);
        bind(NOISE_ID);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, NS, NS, 0, GL_RGBA, GL_UNSIGNED_BYTE, nz);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        free(nz);
        noise_ok = 1;
    }
    struct pgl_fx_portal p;
    pgl_fx_portal_defaults(&p);
    p.time = look.still ? 0.0f : (float)(now_ms % 3600000L) * 0.001f;
    p.dissolve = dissolve;
    for (int i = 0; i < 3; i++) {
        p.near_rgb[i] = (float)((look.smoke.near_ >> (16 - 8 * i)) & 255) / 255;
        p.far_rgb[i] = (float)((look.smoke.far_ >> (16 - 8 * i)) & 255) / 255;
    }
    if (look.smoke.thick > 0) {
        p.opacity = look.smoke.opacity; p.core = look.smoke.core; p.core_white = look.smoke.core_white;
        p.intensity = look.smoke.intensity; p.thick = look.smoke.thick; p.wisp = look.smoke.wisp;
    }
    fx_used = 1;
    if (look.smoke.rim) {                                // the solid rim under the smoke (light theme variants)
        float o = TK_FOCUS_RING_OUTER, gp = TK_FOCUS_GAP;
        ugfx_rrect_line(x - o, y - o, w + 2 * o, h + 2 * o, r + o, o - gp, ucol_a(look.accent, strength * (1 - dissolve)));
    }
    // The band costs per pixel: at rest the smoke ends well inside the full reach (the mesh
    // fades its last 40%), so the band is 0.6 of it; a moving or gathering ring reaches further.
    const float margin = (trail > 0 || dissolve > 0 ? p.wisp : p.wisp * 0.6f) + 6;
    int lx = (int)floorf(x - margin), ly = (int)floorf(y - margin);
    int lw = (int)ceilf(w + 2 * margin), lh = (int)ceilf(h + 2 * margin);
    // BALANCED: the ring is drawn at half size and laid over the frame
    int layer = look.quality != UQUALITY_HIGH && !clip_on && pgl_fx_layer_begin(0, lx, ly, lw, lh, 0);
    STAT(ST_RING);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    bind(NOISE_ID);
    pgl_fx_portal_ring(&p, x, y, w, h, r, margin, strength, mx, my, trail);
    if (layer) {
        unsigned t = pgl_fx_layer_end();
        if (t) {
            bind(t);
            glBegin(GL_QUADS);
            glColor4f(1, 1, 1, 1);
            vq((float)lx, (float)ly, (float)(lx + lw), (float)(ly + lh), 0, 0, 1, 1);
            glEnd();
        }
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static float ease(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3 - 2 * t); }
#endif

int ugfx_smoke_ring(float x, float y, float w, float h, float r, float k, int id, int group, long now_ms)
{
#if UGFX_FX
    if (ring_now != URING_SMOKE) { rg.on = 0; return 0; }
    int fresh = !rg.on || now_ms - rg.seen > 250;                 // no ring lately: it simply gathers
    rg.seen = now_ms;
    if (fresh) {
        rg.on = 1; rg.id = id; rg.group = group; rg.mode = 3; rg.t0 = now_ms;
    } else if (id != rg.id) {
        // a near neighbour in the same place: glide there. Anything else: thin out, gather again.
        float gx = fmaxf(0, fmaxf(x - (rg.x + rg.w), rg.x - (x + w))), gy = fmaxf(0, fmaxf(y - (rg.y + rg.h), rg.y - (y + h)));
        float gap = sqrtf(gx * gx + gy * gy), big = fmaxf(fmaxf(w, h), fmaxf(rg.w, rg.h));
        int near_ = group == rg.group && gap <= 72 && gap <= big;
        rg.fx = rg.x; rg.fy = rg.y; rg.fw = rg.w; rg.fh = rg.h; rg.fr = rg.r;
        rg.mode = near_ ? 1 : group == rg.group ? 2 : 3;      // (another screen: the old place is gone, just gather)
        rg.t0 = now_ms;
        rg.id = id; rg.group = group;
    }
    if (look.still) rg.mode = 0;
    float a = k * galpha, t;
    switch (rg.mode) {
    case 1:
        t = (float)(now_ms - rg.t0) / TK_MOTION_RING_TRAVEL;
        if (t >= 1) { rg.mode = 0; break; }
        {
            float e = ease(t), dx = (x + w / 2) - (rg.fx + rg.fw / 2), dy = (y + h / 2) - (rg.fy + rg.fh / 2);
            float d = sqrtf(dx * dx + dy * dy);
            rg.x = rg.fx + (x - rg.fx) * e; rg.y = rg.fy + (y - rg.fy) * e;
            rg.w = rg.fw + (w - rg.fw) * e; rg.h = rg.fh + (h - rg.fh) * e; rg.r = rg.fr + (r - rg.fr) * e;
            ring_draw(rg.x, rg.y, rg.w, rg.h, rg.r, galpha, 0, d > 1 ? dx / d : 0, d > 1 ? dy / d : 0, sinf(t * (float)M_PI), now_ms);
        }
        return 1;
    case 2:
        t = (float)(now_ms - rg.t0) / TK_MOTION_RING_REFORM;
        if (t >= 1) { rg.mode = 3; rg.t0 = now_ms; t = 0; }
        else { ring_draw(rg.fx, rg.fy, rg.fw, rg.fh, rg.fr, galpha * (1 - t), t, 0, 0, 0, now_ms); return 1; }
        // fall through
    case 3:
        t = (float)(now_ms - rg.t0) / TK_MOTION_RING_REFORM;
        if (t >= 1) { rg.mode = 0; break; }
        rg.x = x; rg.y = y; rg.w = w; rg.h = h; rg.r = r;
        ring_draw(x, y, w, h, r, galpha * ease(t), 1 - ease(t), 0, 0, 0, now_ms);
        return 1;
    }
    rg.x = x; rg.y = y; rg.w = w; rg.h = h; rg.r = r;
    ring_draw(x, y, w, h, r, look.still ? a : galpha, 0, 0, 0, 0, now_ms);
    return 1;
#else
    (void)x; (void)y; (void)w; (void)h; (void)r; (void)k; (void)id; (void)group; (void)now_ms;
    return 0;
#endif
}

void ugfx_image_uv(const utex *t, float x, float y, float w, float h,
                   float u0, float v0, float u1, float v1, ucol tint)
{
    if (shp.on && t && t->id && t->op1 > t->op0 && (tint >> 24) == 255 && galpha == 1 && !nxf &&
        u0 == 0 && v0 == 0 && u1 == 1 && v1 == 1) {
        // opaque art straight after a shadow: whole pixels the art covers for certain
        float hole[4] = { ceilf(x) + 1, ceilf(y + t->op0 * h) + 4, floorf(x + w) - 1, floorf(y + t->op1 * h) - 4 };
        shadow_out(hole[2] > hole[0] && hole[3] > hole[1] ? hole : 0);
    }
    STAT(w >= 0.5f * W ? ST_HERO : ST_TILE);
    if (!t || !t->id || w <= 0 || h <= 0) return;
    bind(t->id);
    glBegin(GL_QUADS);
    col(tint);
    vq(x, y, x + w, y + h, u0, v0, u1, v1);
    glEnd();
}

void ugfx_image(const utex *t, float x, float y, float w, float h, ucol tint)
{
    ugfx_image_uv(t, x, y, w, h, 0, 0, 1, 1, tint);
}

void ugfx_image_cover(const utex *t, float x, float y, float w, float h, float src_aspect, ucol tint)
{
    ugfx_image_cover_at(t, x, y, w, h, src_aspect, 0.5f, 0.5f, tint);
}
// ax, ay: which part of the source is kept when it overflows (0 left/top, 0.5 the middle, 1 right/bottom).
void ugfx_image_cover_at(const utex *t, float x, float y, float w, float h, float src_aspect, float ax, float ay, ucol tint)
{
    float da = w / h;
    if (src_aspect > da) {               // source wider: crop the sides
        float f = da / src_aspect, u0 = (1 - f) * ax;
        ugfx_image_uv(t, x, y, w, h, u0, 0, u0 + f, 1, tint);
    } else {
        float f = src_aspect / da, v0 = (1 - f) * ay;
        ugfx_image_uv(t, x, y, w, h, 0, v0, 1, v0 + f, tint);
    }
}

// ------------------------------------------------------------------ window through the plane
// Ordinary drawing leaves the frame's alpha wherever the blends put it, so
// it is set to 1 everywhere first; then dst alpha *= 1 - shape alpha.
static void alpha_fill(float x, float y, float w, float h)
{
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glDisable(GL_BLEND);
    float ga = galpha;
    galpha = 1;
    ugfx_rect(x, y, w, h, 0xFFFFFFFFu);
    galpha = ga;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}
void ugfx_hole(float x, float y, float w, float h, float r)
{
    ugfx_noclip();
    alpha_fill(0, 0, (float)W, (float)H);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
    float ga = galpha;
    galpha = 1;
    ugfx_rrect(x, y, w, h, r, 0xFFFFFFFFu);
    galpha = ga;
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}
void ugfx_hole_image(const utex *t, float x, float y, float w, float h)
{
    if (!t || !t->id) return;
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glBlendFunc(GL_ONE_MINUS_DST_ALPHA, GL_DST_ALPHA);     // the image where alpha is 0, the frame where it is 1
    float ga = galpha;
    galpha = 1;
    ugfx_image(t, x, y, w, h, 0xFFFFFFFFu);
    galpha = ga;
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}
void ugfx_hole_end(void)
{
    alpha_fill(0, 0, (float)W, (float)H);
}

