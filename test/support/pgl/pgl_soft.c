// pgl_soft.c - reference software rasteriser back-end for pgl.
// Same interface as pgl_v3d.c; renders into an RGBA buffer that the host
// test harness dumps as PPM, or (on the Pi, PGL_SOFT=1) shows via
// pgl_soft_present(). Slow and simple on purpose: it is the reference the
// GPU back-end is compared with. GPL-2.0-or-later.
//
// pgl effects (pgl/pgl_fx.h) are done the way pgl_v3d.c does them, with the
// programs' C twins (pgl/pgl_fx_ref.h) in place of the QPU code: a backdrop
// is the frame's draws so far run again into a target 1/4 the size, then
// blur down, down, up; a layer is a target at half size. Same target sizes,
// same 8-bit targets, same tap offsets. Not the same: the GPU's own rounding
// and texture filter weights, and its speed.

#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "pgl_backend.h"
#include <pgl/pgl_fx.h>
#include <pgl/pgl_fx_ref.h>

static int W, H;
enum { PGL_SOFT_CAT_OTHER, PGL_SOFT_CAT_HERO, PGL_SOFT_CAT_TILE, PGL_SOFT_CAT_SCRIM, PGL_SOFT_CAT_FILL, PGL_SOFT_CAT_SHADOW,
       PGL_SOFT_CAT_TEXT, PGL_SOFT_CAT_GLASS, PGL_SOFT_CAT_RING, PGL_SOFT_CAT_COPY, PGL_SOFT_CATS };
// ---- fill accounting (host previews): pixels shaded per category of drawing,
// and what they would cost on a Pi 400 at the measured rates (SDK
// docs/graphics-pgl.md: ms per million pixels per program). The drawing
// layer names the category (pgl_soft_stat_cat) before it draws.
int pgl_soft_stat_cat;
double pgl_soft_stat_px[PGL_SOFT_CATS][3], pgl_soft_stat_ms[PGL_SOFT_CATS][3];     // [category][0 content, 1 top bar band, 2 hint band]
double pgl_soft_last_px[PGL_SOFT_CATS][3], pgl_soft_last_ms[PGL_SOFT_CATS][3];     // the last finished frame
int pgl_soft_stat_copies, pgl_soft_last_copies;
double pgl_soft_stat_hidden_px, pgl_soft_stat_hidden_ms, pgl_soft_last_hidden_px, pgl_soft_last_hidden_ms;
double pgl_soft_stat_hidden_cat[PGL_SOFT_CATS], pgl_soft_last_hidden_cat[PGL_SOFT_CATS];   // hidden shading by the category that drew it
static unsigned char *pend_cat;
double pgl_soft_hidden_grid[PGL_SOFT_CATS][18][8];
static float *pend_ms; static unsigned short *pend_n;
uint32_t *soft_color;            // RGBA8, byte 0 = R, row 0 = top
static float *depth;
static struct pgl_vtx *vbuf;
static int vused, vcap = 1 << 20;

// Where triangles go: the frame, or an off-screen target showing the frame
// rectangle at (ox, oy) scaled by (sx, sy).
struct target { uint32_t *color; float *depth; int w, h; float ox, oy, sx, sy; };
static struct target main_tg;
struct rt { struct pgl_tex pt; int w, h, valid; };
static struct rt bd_rt[PGL_FX_BACKDROPS][4], ly_rt[PGL_FX_LAYERS];
static struct { struct pgl_state st; struct pgl_vtx *v; int n; } *dlog;
static int dlog_n, dlog_cap, fx_armed, fx_log_on, fx_layer_open;
static float clear_rgba[4];
static struct { int x, y, w, h, reuse, a, full; } lay;

int pglb_init(int w, int h)
{
    W = w; H = h;
    soft_color = calloc((size_t)w * h, 4);
    depth = calloc((size_t)w * h, 4);
    vbuf = malloc((size_t)vcap * sizeof *vbuf);
    main_tg = (struct target){ soft_color, depth, w, h, 0, 0, 1, 1 };
    return 0;
}
void pglb_begin_frame(void) { vused = 0; dlog_n = 0; fx_layer_open = 0; fx_log_on = fx_armed; }
struct pgl_vtx *pglb_alloc(int n)
{
    if (vused + n > vcap) return 0;
    struct pgl_vtx *p = vbuf + vused;
    vused += n;
    return p;
}
void pglb_clear(unsigned mask, const float c[4], float d)
{
    if (mask & GL_COLOR_BUFFER_BIT) memcpy(clear_rgba, c, sizeof clear_rgba);
    uint32_t cc = (uint32_t)(c[0] * 255) | (uint32_t)(c[1] * 255) << 8 | (uint32_t)(c[2] * 255) << 16 | (uint32_t)(c[3] * 255) << 24;
    for (int i = 0; i < W * H; i++) {
        if (mask & GL_COLOR_BUFFER_BIT) soft_color[i] = cc;
        if (mask & GL_DEPTH_BUFFER_BIT) depth[i] = d;
    }
}
// Host previews use ugfx_mock_texture. No kernel live surface exists here.
int pglb_live_texture(struct pgl_tex *t, const struct pin_live_surface_api *api, unsigned radius, uint64_t *serial)
{ (void)t; (void)api; (void)radius; (void)serial; return -1; }
void pglb_tex_delete(struct pgl_tex *t) { (void)t; }
void pglb_tex_update(struct pgl_tex *t, int level, int x, int y, int w, int h) { (void)t; (void)level; (void)x; (void)y; (void)w; (void)h; }
void pgl_soft_present(const uint32_t *rgba, int w, int h) __attribute__((weak));
void pin_yield(void) {}  // host preview has no console watchdog
void pglb_end_frame(void)
{
    pglb_presented = 1;
    memcpy(pgl_soft_last_px, pgl_soft_stat_px, sizeof pgl_soft_last_px); memcpy(pgl_soft_last_ms, pgl_soft_stat_ms, sizeof pgl_soft_last_ms);
    memset(pgl_soft_stat_px, 0, sizeof pgl_soft_last_px); memset(pgl_soft_stat_ms, 0, sizeof pgl_soft_last_ms);
    pgl_soft_last_copies = pgl_soft_stat_copies; pgl_soft_stat_copies = 0;
    pgl_soft_last_hidden_px = pgl_soft_stat_hidden_px; pgl_soft_last_hidden_ms = pgl_soft_stat_hidden_ms;
    pgl_soft_stat_hidden_px = pgl_soft_stat_hidden_ms = 0;
    memcpy(pgl_soft_last_hidden_cat, pgl_soft_stat_hidden_cat, sizeof pgl_soft_last_hidden_cat); memset(pgl_soft_stat_hidden_cat, 0, sizeof pgl_soft_stat_hidden_cat);
    if (pend_ms) { memset(pend_ms, 0, (size_t)W * H * sizeof *pend_ms); memset(pend_n, 0, (size_t)W * H * sizeof *pend_n); }
    if (pgl_soft_present) pgl_soft_present(soft_color, W, H);
}
void pglb_finish(void) { }
static void rt_free(struct rt *r) { free(r->pt.data[0]); memset(r, 0, sizeof *r); }
void pglb_shutdown(void)
{
    free(soft_color); free(depth); free(vbuf); soft_color = 0; depth = 0; vbuf = 0;
    for (int i = 0; i < PGL_FX_BACKDROPS; i++) for (int k = 0; k < 4; k++) rt_free(&bd_rt[i][k]);
    for (int i = 0; i < PGL_FX_LAYERS; i++) rt_free(&ly_rt[i]);
    free(dlog); dlog = 0; dlog_n = dlog_cap = 0;
    fx_armed = fx_log_on = fx_layer_open = 0;
}
void (*pgl_present_override)(const void *buf, int w, int h, int pitch);

static float clampf(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void sample(const struct pgl_tex *t, float s, float tt, float out[4])
{
    int w = t->w[0], h = t->h[0];
    float u = s * w - 0.5f, v = tt * h - 0.5f;
    int linear = t->mag_filter == GL_LINEAR;
    int x0 = (int)floorf(u), y0 = (int)floorf(v);
    float fx = u - x0, fy = v - y0;
    if (!linear) { x0 = (int)floorf(s * w); y0 = (int)floorf(tt * h); fx = fy = 0; }
    float acc[4] = { 0, 0, 0, 0 };
    for (int j = 0; j < (linear ? 2 : 1); j++)
        for (int i = 0; i < (linear ? 2 : 1); i++) {
            int x = x0 + i, y = y0 + j;
            if (t->wrap_s == GL_REPEAT) { x %= w; if (x < 0) x += w; } else x = x < 0 ? 0 : x >= w ? w - 1 : x;
            if (t->wrap_t == GL_REPEAT) { y %= h; if (y < 0) y += h; } else y = y < 0 ? 0 : y >= h ? h - 1 : y;
            uint32_t p = t->data[0][y * w + x];
            float wgt = linear ? (i ? fx : 1 - fx) * (j ? fy : 1 - fy) : 1;
            for (int k = 0; k < 4; k++) acc[k] += wgt * ((p >> (8 * k)) & 255) / 255.0f;
        }
    memcpy(out, acc, sizeof acc);
}

static float factor(int f, int ch, const float *s, const float *d)
{
    switch (f) {
    case GL_ZERO: return 0;
    case GL_ONE: return 1;
    case GL_SRC_COLOR: return s[ch];
    case GL_ONE_MINUS_SRC_COLOR: return 1 - s[ch];
    case GL_SRC_ALPHA: return s[3];
    case GL_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case GL_DST_COLOR: return d[ch];
    case GL_ONE_MINUS_DST_COLOR: return 1 - d[ch];
    case GL_DST_ALPHA: return d[3];
    case GL_ONE_MINUS_DST_ALPHA: return 1 - d[3];
    }
    return 1;
}

static int depth_pass(int f, float z, float d)
{
    switch (f) {
    case GL_NEVER: return 0;
    case GL_LESS: return z < d;
    case GL_EQUAL: return z == d;
    case GL_LEQUAL: return z <= d;
    case GL_GREATER: return z > d;
    case GL_NOTEQUAL: return z != d;
    case GL_GEQUAL: return z >= d;
    }
    return 1;
}

struct sv { float x, y, z, iw, s, t, c[4]; };

static struct pgl_fx_ref_tex ref_tex(const struct pgl_tex *t)
{
    return (struct pgl_fx_ref_tex){ (const unsigned char *)t->data[0], t->w[0], t->h[0], t->wrap_s == GL_REPEAT };
}

// Shading that an opaque pixel drawn later covers completely (what perfect hidden-surface removal would save).
static inline float stat_rate(const struct pgl_state *st)
{
    return st->fx == PGL_FX_PORTAL ? 7.17f : st->fx == PGL_FX_GLASS ? 1.70f : st->fx == PGL_FX_BLUR_DOWN ? 3.68f :
           st->fx == PGL_FX_BLUR_UP ? 6.16f : st->variant == PGL_V_COLOR || !st->tex ? 0.65f : 1.16f;
}
static inline void stat_cover(const struct pgl_state *st, int idx, float alpha)
{
    if (!pend_ms) { pend_ms = calloc((size_t)main_tg.w * main_tg.h, sizeof *pend_ms); pend_n = calloc((size_t)main_tg.w * main_tg.h, sizeof *pend_n); pend_cat = calloc((size_t)main_tg.w * main_tg.h, 1); }
    float c = stat_rate(st) * 1e-6f;
    if (!st->fx && (!st->blend || alpha >= 0.999f)) {
        pgl_soft_stat_hidden_px += pend_n[idx]; pgl_soft_stat_hidden_ms += pend_ms[idx];
        pgl_soft_stat_hidden_cat[pend_cat[idx]] += pend_ms[idx];
        if (pend_n[idx]) { int yb = idx / main_tg.w / 60, xb = idx % main_tg.w / 240; if (yb < 18 && xb < 8) pgl_soft_hidden_grid[pend_cat[idx]][yb][xb] += pend_n[idx]; }
        pend_n[idx] = 1; pend_ms[idx] = c; pend_cat[idx] = (unsigned char)pgl_soft_stat_cat;
    } else { pend_n[idx]++; pend_ms[idx] += c; }
}
static inline void stat_px(const struct target *tg, const struct pgl_state *st, int y, int n)
{
    float rate = st->fx == PGL_FX_PORTAL ? 7.17f : st->fx == PGL_FX_GLASS ? 1.70f : st->fx == PGL_FX_BLUR_DOWN ? 3.68f :
                 st->fx == PGL_FX_BLUR_UP ? 6.16f : st->variant == PGL_V_COLOR || !st->tex ? 0.65f : 1.16f;
    int cat = pgl_soft_stat_cat, zone = 0;
    if (tg->color != main_tg.color)                   // off-screen: a (half-size: the ring's) layer, or a copy / full layer
        cat = st->layer && tg->w < main_tg.w ? PGL_SOFT_CAT_RING : PGL_SOFT_CAT_COPY;
    else if (cat != PGL_SOFT_CAT_HERO && cat != PGL_SOFT_CAT_TILE) zone = y < 120 ? 1 : y >= main_tg.h - 90 ? 2 : 0;
    pgl_soft_stat_px[cat][zone] += n;
    pgl_soft_stat_ms[cat][zone] += n * rate * 1e-6;
}
static void raster(const struct target *tg, const struct pgl_state *st, const struct pgl_vtx *tri)
{
    const int W = tg->w;
    const int MH = main_tg.h;                      // viewports are in frame pixels
    struct sv v[3];
    for (int i = 0; i < 3; i++) {
        const struct pgl_vtx *p = &tri[i];
        float iw = 1 / p->w;
        float nx = p->x * iw, ny = p->y * iw, nz = p->z * iw;
        v[i].x = (st->vp_x + (nx + 1) * st->vp_w * 0.5f - tg->ox) * tg->sx;
        v[i].y = (MH - (st->vp_y + (ny + 1) * st->vp_h * 0.5f) - tg->oy) * tg->sy;      // top-down
        v[i].z = st->depth_n + (nz + 1) * 0.5f * (st->depth_f - st->depth_n);
        v[i].iw = iw;
        v[i].s = p->s * iw; v[i].t = p->t * iw;
        v[i].c[0] = p->r * iw; v[i].c[1] = p->g * iw; v[i].c[2] = p->b * iw; v[i].c[3] = p->a * iw;
    }
    // signed area in GL window space (y up): > 0 = CCW = front
    float area = (v[1].x - v[0].x) * (v[0].y - v[2].y) - (v[2].x - v[0].x) * (v[0].y - v[1].y);
    if (area == 0) return;
    int front = area > 0;
    if (st->cull == 1 && front) return;
    if (st->cull == 2 && !front) return;
    if (st->cull == 3) return;
    float minx = fminf(v[0].x, fminf(v[1].x, v[2].x)), maxx = fmaxf(v[0].x, fmaxf(v[1].x, v[2].x));
    float miny = fminf(v[0].y, fminf(v[1].y, v[2].y)), maxy = fmaxf(v[0].y, fmaxf(v[1].y, v[2].y));
    // the viewport clips; in a scaled target its edges round to whole pixels as on the GPU
    int vx0 = (int)floorf((st->vp_x - tg->ox) * tg->sx + 0.5f), vx1 = (int)floorf((st->vp_x + st->vp_w - tg->ox) * tg->sx + 0.5f);
    int vy0 = (int)floorf((MH - (st->vp_y + st->vp_h) - tg->oy) * tg->sy + 0.5f), vy1 = (int)floorf((MH - st->vp_y - tg->oy) * tg->sy + 0.5f);
    int x0 = (int)fmaxf(floorf(minx), (float)(vx0 > 0 ? vx0 : 0)), x1 = (int)fminf(ceilf(maxx), (float)(vx1 < W ? vx1 : W));
    int y0 = (int)fmaxf(floorf(miny), (float)(vy0 > 0 ? vy0 : 0)), y1 = (int)fminf(ceilf(maxy), (float)(vy1 < tg->h ? vy1 : tg->h));
    uint32_t *color = tg->color;
    float *depth = tg->depth;
    // edge function in screen space (y down): e(a,b,p) = (b.x-a.x)(p.y-a.y) - (b.y-a.y)(p.x-a.x)
    float A = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[1].y - v[0].y) * (v[2].x - v[0].x);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((v[2].x - v[1].x) * (py - v[1].y) - (v[2].y - v[1].y) * (px - v[1].x)) / A;
            float w1 = ((v[0].x - v[2].x) * (py - v[2].y) - (v[0].y - v[2].y) * (px - v[2].x)) / A;
            float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            stat_px(tg, st, y, 1);
            float z = w0 * v[0].z + w1 * v[1].z + w2 * v[2].z;
            int idx = y * W + x;
            if (depth && st->depth_test && !depth_pass(st->depth_func, z, depth[idx])) continue;
            float iw = w0 * v[0].iw + w1 * v[1].iw + w2 * v[2].iw, rw = 1 / iw;
            float col[4];
            for (int k = 0; k < 4; k++) col[k] = (w0 * v[0].c[k] + w1 * v[1].c[k] + w2 * v[2].c[k]) * rw;
            if (st->fx) {
                // an effect program: texture coordinates and colour mean what the program says
                float uv[2] = { (w0 * v[0].s + w1 * v[1].s + w2 * v[2].s) * rw, (w0 * v[0].t + w1 * v[1].t + w2 * v[2].t) * rw };
                float o[4] = { 0, 0, 0, 0 };
                if (!st->tex || !st->tex->data[0] || !st->fx_params) continue;
                struct pgl_fx_ref_tex t1 = ref_tex(st->tex);
                if (st->fx == PGL_FX_PORTAL) pgl_fx_ref_portal(st->fx_params, &t1, uv, col, o);
                else if (st->fx == PGL_FX_GLASS) {
                    if (!st->tex2 || !st->tex2->data[0]) continue;
                    struct pgl_fx_ref_tex t2 = ref_tex(st->tex2);
                    pgl_fx_ref_glass(st->fx_params, &t1, &t2, uv, col, o);
                } else if (st->fx == PGL_FX_BLUR_DOWN) pgl_fx_ref_blur_down(st->fx_params, &t1, uv, col, o);
                else if (st->fx == PGL_FX_BLUR_UP) pgl_fx_ref_blur_up(st->fx_params, &t1, uv, col, o);
                memcpy(col, o, sizeof o);
            } else if (st->variant != PGL_V_COLOR && st->tex) {
                float tc[4];
                sample(st->tex, (w0 * v[0].s + w1 * v[1].s + w2 * v[2].s) * rw,
                       (w0 * v[0].t + w1 * v[1].t + w2 * v[2].t) * rw, tc);
                for (int k = 0; k < 4; k++) col[k] *= tc[k];
                if (st->variant == PGL_V_TEX_ATEST && col[3] <= 0.666f) continue;
            }
            for (int k = 0; k < 4; k++) col[k] = clampf(col[k]);
            if (color == main_tg.color) stat_cover(st, idx, col[3]);
            uint32_t dp = color[idx];
            float d[4] = { (dp & 255) / 255.0f, ((dp >> 8) & 255) / 255.0f, ((dp >> 16) & 255) / 255.0f, (dp >> 24) / 255.0f };
            float o[4];
            for (int k = 0; k < 4; k++) {
                o[k] = st->blend ? clampf(col[k] * factor(st->blend_src, k, col, d) + d[k] * factor(st->blend_dst, k, col, d)) : col[k];
                if (!(st->color_mask & (1 << k))) o[k] = d[k];
            }
            color[idx] = (uint32_t)(o[0] * 255 + 0.5f) | (uint32_t)(o[1] * 255 + 0.5f) << 8 |
                              (uint32_t)(o[2] * 255 + 0.5f) << 16 | (uint32_t)(o[3] * 255 + 0.5f) << 24;
            if (depth && st->depth_write) depth[idx] = z;
        }
}

static struct pgl_vtx lerp(const struct pgl_vtx *a, const struct pgl_vtx *b, float t)
{
    struct pgl_vtx r;
    const float *pa = &a->x, *pb = &b->x;
    float *pr = &r.x;
    for (int i = 0; i < 10; i++) pr[i] = pa[i] + (pb[i] - pa[i]) * t;
    return r;
}

static void draw_to(const struct target *tg, const struct pgl_state *st, struct pgl_vtx *v, int n)
{
    for (int i = 0; i + 2 < n; i += 3) {
        // clip against the near plane z > -w (and w > 0)
        struct pgl_vtx in[3] = { v[i], v[i + 1], v[i + 2] }, out[4];
        int k = 0;
        for (int j = 0; j < 3; j++) {
            const struct pgl_vtx *a = &in[j], *b = &in[(j + 1) % 3];
            float da = a->z + a->w, db = b->z + b->w;
            if (da >= 0) out[k++] = *a;
            if ((da >= 0) != (db >= 0)) out[k++] = lerp(a, b, da / (da - db));
        }
        if (k < 3) continue;
        struct pgl_vtx t1[3] = { out[0], out[1], out[2] };
        raster(tg, st, t1);
        if (k == 4) { struct pgl_vtx t2[3] = { out[0], out[2], out[3] }; raster(tg, st, t2); }
    }
}

// ------------------------------------------------------------------ effects
static int half_up(int v) { v = (v + 1) / 2; return v < 8 ? 8 : v; }

static int rt_ensure(struct rt *r, int w, int h)
{
    if (r->pt.data[0] && r->w == w && r->h == h) return 1;
    rt_free(r);
    r->pt.data[0] = calloc((size_t)w * h, 4);
    if (!r->pt.data[0]) return 0;
    r->w = r->pt.w[0] = w; r->h = r->pt.h[0] = h;
    r->pt.levels = 1;
    r->pt.min_filter = r->pt.mag_filter = GL_LINEAR;
    r->pt.wrap_s = r->pt.wrap_t = GL_CLAMP;
    return 1;
}

static void rt_clear(struct rt *r, const float c[4])
{
    uint32_t cc = (uint32_t)(clampf(c[0]) * 255 + 0.5f) | (uint32_t)(clampf(c[1]) * 255 + 0.5f) << 8 |
                  (uint32_t)(clampf(c[2]) * 255 + 0.5f) << 16 | (uint32_t)(clampf(c[3]) * 255 + 0.5f) << 24;
    for (int i = 0; i < r->w * r->h; i++) r->pt.data[0][i] = cc;
}

// Draws [a, b) of the log again into `dst`, which shows the frame rectangle (x, y, w, h).
static void replay_incl(struct rt *dst, int a, int b, int layer, int incl, int x, int y, int w, int h, const float clear[4])
{
    struct target tg = { dst->pt.data[0], 0, dst->w, dst->h, (float)x, (float)y, (float)dst->w / (float)w, (float)dst->h / (float)h };
    rt_clear(dst, clear);
    for (int i = a; i < b && i < dlog_n; i++)
        if (dlog[i].st.layer == layer || (incl && dlog[i].st.layer == incl)) draw_to(&tg, &dlog[i].st, dlog[i].v, dlog[i].n);
}
static void replay(struct rt *dst, int a, int b, int layer, int x, int y, int w, int h, const float clear[4])
{
    replay_incl(dst, a, b, layer, 0, x, y, w, h, clear);
}

// One blur step: `dst` filled from `src` (the quad over the whole target that the GPU draws).
static void blur(struct rt *src, struct rt *dst, int up, float ox, float oy)
{
    struct pgl_fx_ref_tex t = ref_tex(&src->pt);
    const float p[2] = { ox, oy }, one[4] = { 1, 1, 1, 1 };
    pgl_soft_stat_px[PGL_SOFT_CAT_COPY][0] += (double)dst->w * dst->h;
    pgl_soft_stat_ms[PGL_SOFT_CAT_COPY][0] += (double)dst->w * dst->h * (up ? 6.16 : 3.68) * 1e-6;
    for (int y = 0; y < dst->h; y++)
        for (int x = 0; x < dst->w; x++) {
            float uv[2] = { (x + 0.5f) / dst->w, (y + 0.5f) / dst->h }, o[4];
            if (up) pgl_fx_ref_blur_up(p, &t, uv, one, o); else pgl_fx_ref_blur_down(p, &t, uv, one, o);
            dst->pt.data[0][y * dst->w + x] = (uint32_t)(clampf(o[0]) * 255 + 0.5f) | (uint32_t)(clampf(o[1]) * 255 + 0.5f) << 8 |
                                              (uint32_t)(clampf(o[2]) * 255 + 0.5f) << 16 | (uint32_t)(clampf(o[3]) * 255 + 0.5f) << 24;
        }
}

int  pglb_fx_supported(void) { return 1; }
void pglb_fx_arm(void) { fx_armed = 1; }        // as on the GPU: off-screen passes start with the next frame
int  pglb_fx_fault(void) { return 0; }

struct pgl_tex *pglb_fx_backdrop(int slot, int x, int y, int w, int h, int reuse, int fine, float spread)
{
    if (!fx_log_on || (fx_layer_open && !lay.full)) return 0;   // (inside a full layer: its draws count as the frame's)
    struct rt *r = bd_rt[slot];
    int w0 = half_up(half_up(w)), h0 = half_up(half_up(h));
    int w1 = half_up(w0), h1 = half_up(h0);
    if (!rt_ensure(&r[0], w0, h0) || !rt_ensure(&r[1], w1, h1) ||
        (!fine && !rt_ensure(&r[2], half_up(w1), half_up(h1))) || !rt_ensure(&r[3], w1, h1)) return 0;
    if (!(reuse && r[3].valid)) {
        pgl_soft_stat_copies++;
        replay_incl(&r[0], 0, dlog_n, 0, fx_layer_open, x, y, w, h, clear_rgba);
        float a = fine ? 0.5f + spread : spread;
        blur(&r[0], &r[1], 0, a / r[0].w, a / r[0].h);
        if (fine) blur(&r[1], &r[3], 0, spread / r[1].w, spread / r[1].h);
        else {
            blur(&r[1], &r[2], 0, spread / r[1].w, spread / r[1].h);
            blur(&r[2], &r[3], 1, 0.5f * spread / r[2].w, 0.5f * spread / r[2].h);
        }
        r[3].valid = 1;
    }
    return &r[3].pt;
}

int pglb_fx_layer_begin(int slot, int x, int y, int w, int h, int reuse, int full)
{
    if (!fx_log_on || fx_layer_open) return 0;
    struct rt *r = &ly_rt[slot];
    if (!rt_ensure(r, full ? w : half_up(w), full ? h : half_up(h))) return 0;
    lay.x = x; lay.y = y; lay.w = w; lay.h = h; lay.reuse = reuse && r->valid; lay.a = dlog_n; lay.full = full;
    fx_layer_open = slot + 1;
    return 1;
}

// The layer is drawn at its end from the log (as on the GPU): by then pgl knows
// whether what it held is still right (keep).
struct pgl_tex *pglb_fx_layer_end(int slot, int keep)
{
    if (fx_layer_open != slot + 1) return 0;
    fx_layer_open = 0;
    struct rt *r = &ly_rt[slot];
    if (!(lay.reuse || (keep && r->valid))) {
        static const float zero[4];
        replay(r, lay.a, dlog_n, slot + 1, lay.x, lay.y, lay.w, lay.h, zero);
    }
    r->valid = 1;
    return &r->pt;
}

void pglb_fx_layer_free(int slot)
{
    if (fx_layer_open == slot + 1) return;
    rt_free(&ly_rt[slot]);
}

void pglb_draw(const struct pgl_state *st, struct pgl_vtx *v, int n)
{
    if (st->fx && (!st->tex || !st->fx_params)) return;          // cannot run: left out, as on the GPU
    if (fx_log_on) {
        if (dlog_n == dlog_cap) {
            int cap = dlog_cap ? dlog_cap * 2 : 1024;
            void *nl = realloc(dlog, (size_t)cap * sizeof *dlog);
            if (nl) { dlog = nl; dlog_cap = cap; }
        }
        if (dlog_n < dlog_cap) { dlog[dlog_n].st = *st; dlog[dlog_n].v = v; dlog[dlog_n].n = n; dlog_n++; }
    }
    if (st->layer) return;                                       // the open layer's: drawn at its end, from the log
#ifdef PGL_FX_HAS_UNSEEN
    if (st->unseen && fx_log_on && dlog_n && dlog[dlog_n - 1].v == v) return;   // for the backdrops only, as on the GPU
#endif
    draw_to(&main_tg, st, v, n);
}

// the host preview draws at the full size
int pglb_render_size(int w, int h) { (void)w; (void)h; return 0; }
