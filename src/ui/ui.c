// ui.c - the interactive dashboard. See ui.h.
//
// Built against the pinstant design system (design/pinstant-ds: README,
// tokens.json -> ui_tokens.h, components/bundle.css, screens/*.dc.html):
// every colour, size, radius and timing comes from ui_tokens.h (TK_*) or the
// generated type faces (UI_FONT_*, one per type style).
//
// Immediate mode: every frame lays out and draws the current screen; each
// focusable thing registers an item (id + screen rect). Navigation runs at
// the start of the next frame over the items of the previous one: a
// direction picks the nearest item that way (spatial navigation), so the
// same code drives keyboard now and a gamepad later. Exactly one item is
// focused: it gets shadow-focus (void gap, raspberry-light ring, raspberry
// glow) and scales by focus-scale (1.06, rows 1.02), eased over
// motion-focus with cubic-bezier(.2,.8,.2,1). Everything is drawn by the
// GPU (ui_gfx.c); the CPU only builds a few hundred quads.
//
// SPDX-License-Identifier: MIT

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "ui.h"
#include "pindash.h"
#include "ui_gfx.h"
#include "ui_tokens.h"
#include "ui_logos.h"
#include "ui_wordmark.h"
#include "ui_morph.h"
#include "ui_shell_contract.h"
#include "pin_hints.h"
#ifdef PINSTANT_KERNEL_FALLBACK
#include "storage_migration_abi.h"
#else
#include <pinstant/pin_abi.h>
#endif
int pin_shell_migration_plan(uint32_t, struct pin_storage_migration *) __attribute__((weak));
int pin_shell_migration_start(uint64_t, uint32_t) __attribute__((weak));
int pin_shell_migration_status(struct pin_storage_migration *) __attribute__((weak));
static struct pin_storage_migration migration = { .size = sizeof migration };
int pin_shell_card_system(void) __attribute__((weak));
static int card_holds_system(void)
{
    ui_storage_dev_t d = {0};
    if (ui_storage && ui_storage->device && !ui_storage->device(0, &d)) return (d.flags & 1) != 0;
    return pin_shell_card_system && pin_shell_card_system();
}
#include "../lib/qrcodegen.h"

#ifndef UI_STUB_DATA
#define UI_STUB_DATA 0
#endif
void ui_stub_cycle_card(void) __attribute__((weak));   // mock shell only

// ------------------------------------------------------------------ token shorthands
#define SX     (W < 1400 ? 32.0f : (float)TK_SAFE_X)                 // safe margin left/right
#define INK    TK_INK
#define MUTED  TK_INK_MUTED
#define GLASS  ucol_a(TK_CARBON, TK_GLASS_FALLBACK_ALPHA)   // blur is too slow: carbon at 94%
#define CLEAR(c) ((c) & 0x00FFFFFFu)
#define LIT_INK (th_light ? thm.on_acc : TK_INK)            // text on the lit pill (selected tab, selected section)

// ------------------------------------------------------------------ theme (Settings > Theme)
// The design system's tokens stay compile-time constants (the kernel's
// recovery and sysui use them). In this file the themed ones are fields of
// th, made from the dark tokens or TK_LIGHT_* and one of TK_ACCENTS
// (design/pinstant-ds/tokens.json, themes + accents). The pinstant icon keeps
// its own colours whatever the accent.
typedef struct {
    ucol void_, carbon, graphite, slate, mist, ink, muted, glass, glass_deep, scrim;
    ucol acc_l, acc_c, acc_d, acc_soft, focus, glow;
    ucol succ, warn, err, info, on_status;
    ucol grad_l, grad_c, grad_d, on_acc;   // accent fills (buttons, avatars) and the text on them
} theme_t;
static theme_t thm;
static int th_light, th_accent;
#define ACC_ROW(i, id, name, l, c, d, on, ink) { id, name, l, c, d, on, ink },
static const struct { const char *id, *name; ucol light, core, deep, on, ink; } accents[TK_ACCENT_COUNT] = { TK_ACCENTS(ACC_ROW) };
static void theme_make(int light, int a, theme_t *o)
{
    if (a < 0 || a >= TK_ACCENT_COUNT) a = 0;
    ucol al = accents[a].light, ac = accents[a].core, ad = accents[a].deep, ai = accents[a].ink, soft = TK_RASPBERRY_SOFT & 0xFF000000u;
    if (!light)
        *o = (theme_t){ TK_VOID, TK_CARBON, TK_GRAPHITE, TK_SLATE, TK_MIST, TK_INK, TK_INK_MUTED, TK_GLASS, TK_GLASS_DEEP, TK_SCRIM,
                        al, ac, ad, soft | (al & 0xFFFFFFu), al, 0,
                        TK_SUCCESS, TK_WARNING, TK_ERROR, TK_INFO, TK_ON_STATUS };
    else       // light: the accent's ink shade does the light shade's jobs (text, ring), so it reads on white
        *o = (theme_t){ TK_LIGHT_VOID, TK_LIGHT_CARBON, TK_LIGHT_GRAPHITE, TK_LIGHT_SLATE, TK_LIGHT_MIST, TK_LIGHT_INK,
                        TK_LIGHT_INK_MUTED, TK_LIGHT_GLASS, TK_LIGHT_GLASS_DEEP, TK_LIGHT_SCRIM,
                        ai, ac, ad, soft | (ac & 0xFFFFFFu), ai, 0,
                        TK_LIGHT_SUCCESS_TEXT, TK_LIGHT_WARNING_TEXT, TK_LIGHT_ERROR_TEXT, TK_LIGHT_INFO_TEXT, 0xFFFFFFFFu };
    o->glow = (TK_FOCUS_GLOW_COLOR & 0xFF000000u) | (o->focus & 0xFFFFFFu);
    o->grad_l = al; o->grad_c = ac; o->grad_d = ad; o->on_acc = accents[a].on;
}
// The look the drawing layer needs each frame (ui_gfx.h): glass and
// highlight choices (Settings > Theme) and the themed colours behind them.
static int look_glass = UGLASS_BLUR;           // Settings > Theme > Glass: OFF, or SIMPLE (blur 0%) / BLUR
// The dashboard keeps the exact slider value. Older shells and mini-dash
// still read glass_blur in steps of three from 0 to 30.
static int look_blur = 100;
static int blur_legacy(int pct) { return pct ? 3 * ((pct < 5 ? 10 : pct + 5) / 10) : 0; }
static int blur_migrate(int v)
{
    if (v <= 0) return 0;
    if (v >= 30) return 100;
    return ((v + 1) / 3) * 10;
}
// ... > Glass dim (dark theme): how much the glass darkens what is behind it, 50..100% in fives;
// 75% is the look before the setting (TK_GLASS_KEEP etc.); the darkening scales with it.
static int look_dim = 75;
// Blurred glass, the smoke ring and High quality are the defaults (the user's choice, 2026-12-10,
// after seeing them on a Pi 400). Measured there with the SDK's samples/fillcost: the ring adds
// 0.5 to 2.3 ms of GPU time to frames that take 5 to 9 ms; each blurred copy of the screen is
// about 1.5 ms and a frame takes two to four of them. A theme.json that names a choice keeps it.
static int look_ring = URING_SMOKE;            // ... > Highlight: what ugfx draws (smoke, or not)
// ... > Highlight, the style (James, 12-13: more than smoke and outline). Smoke is ugfx's ring;
// the others are drawn here (focus_style()) from soft 9-slices and lines: no full-screen pass.
enum { HL_OUTLINE, HL_SMOKE, HL_GLOW, HL_NEON, HL_SHIMMER, HL_LIFT, HL_UNDERLINE, HL_N };
static int look_hl = HL_SMOKE;
static const char *const hl_key[HL_N] = { "outline", "smoke", "glow", "neon", "shimmer", "lift", "underline" };
static void hl_set(int s) { look_hl = s; look_ring = s == HL_SMOKE ? URING_SMOKE : URING_OUTLINE; }
static int look_quality = UQUALITY_HIGH;       // ... > Effect quality
static int reduce_motion;                      // Settings > Theme
static ucol rgb_mix(ucol a, ucol b, float t) { return ucol_mix(a | 0xFF000000u, b | 0xFF000000u, t); }
static void look_apply(void)
{
    ugfx_look_t l = { .glass = look_glass, .ring = look_ring, .quality = look_quality, .light = th_light, .still = reduce_motion,
                      .blur = look_blur / 100.0f };
    l.tint = thm.carbon;
    // dark: Glass dim scales the darkening (1 - keep, the fills' alpha); 75% = the tokens
    float dk = th_light ? 1.0f : look_dim / 75.0f;
    l.keep = th_light ? TK_GLASS_KEEP_LIGHT : fmaxf(0, fminf(1, 1 - (1 - TK_GLASS_KEEP) * dk));
    l.keep_bar = th_light ? TK_GLASS_KEEP_BAR_LIGHT : fmaxf(0, fminf(1, 1 - (1 - TK_GLASS_KEEP_BAR) * dk));
    // dark: the "portal" look, the accent's light shade drifting to violet
    l.smoke.near_ = thm.acc_l; l.smoke.far_ = rgb_mix(thm.acc_l, 0xFF6B4DF2u, 0.55f);
    l.smoke.opacity = 0.50f; l.smoke.core = 1.0f; l.smoke.core_white = 0.60f; l.smoke.intensity = 1.15f;
    l.smoke.thick = 16; l.smoke.wisp = 45;              // about half the reach it had: the smoke fades out sooner
    if (th_light) {     // light: the outline's accent rim, solid, with a short soft smoke round it
        l.smoke.near_ = accents[th_accent].core; l.smoke.far_ = accents[th_accent].light; l.smoke.rim = 1;
        l.smoke.opacity = 0.80f; l.smoke.core = 0.0f; l.smoke.intensity = 1.0f; l.smoke.thick = 11; l.smoke.wisp = 35;
    }
    l.fill = th_light ? thm.glass : ucol_a(thm.glass, dk);
    l.rim = th_light ? TK_LIGHT_GLASS_RIM : TK_GLASS_RIM;
    l.edge = th_light ? TK_LIGHT_GLASS_EDGE : TK_GLASS_EDGE;
    l.panel = th_light ? TK_LIGHT_GLASS_PANEL : ucol_a(TK_GLASS_PANEL, dk);
    // lit pill: the accent's light shade at the token's strength, or its core, solid, on the light theme
    l.lit = th_light ? thm.acc_c : (TK_RASPBERRY_LIT & 0xFF000000u) | (thm.acc_l & 0xFFFFFFu);
    l.accent = thm.acc_l;
    ugfx_set_look(&l);
}
static void theme_apply(int light, int a)
{
    th_light = light;
    th_accent = a < 0 || a >= TK_ACCENT_COUNT ? 0 : a;
    theme_make(th_light, th_accent, &thm);
}
#undef TK_VOID
#undef TK_CARBON
#undef TK_GRAPHITE
#undef TK_SLATE
#undef TK_MIST
#undef TK_INK
#undef TK_INK_MUTED
#undef TK_GLASS
#undef TK_GLASS_DEEP
#undef TK_SCRIM
#undef TK_RASPBERRY_LIGHT
#undef TK_RASPBERRY_CORE
#undef TK_RASPBERRY_DEEP
#undef TK_RASPBERRY_SOFT
#undef TK_FOCUS
#undef TK_FOCUS_RING_COLOR
#undef TK_FOCUS_GAP_COLOR
#undef TK_FOCUS_GLOW_COLOR
#undef TK_SUCCESS
#undef TK_WARNING
#undef TK_ERROR
#undef TK_INFO
#undef TK_ON_STATUS
#define TK_VOID             thm.void_
#define TK_CARBON           thm.carbon
#define TK_GRAPHITE         thm.graphite
#define TK_SLATE            thm.slate
#define TK_MIST             thm.mist
#define TK_INK              thm.ink
#define TK_INK_MUTED        thm.muted
#define TK_GLASS            thm.glass
#define TK_GLASS_DEEP       thm.glass_deep
#define TK_SCRIM            thm.scrim
#define TK_RASPBERRY_LIGHT  thm.acc_l
#define TK_RASPBERRY_CORE   thm.acc_c
#define TK_RASPBERRY_DEEP   thm.acc_d
#define TK_RASPBERRY_SOFT   thm.acc_soft
#define TK_FOCUS            thm.focus
#define TK_FOCUS_RING_COLOR thm.focus
#define TK_FOCUS_GAP_COLOR  thm.void_
#define TK_FOCUS_GLOW_COLOR thm.glow
#define TK_SUCCESS          thm.succ
#define TK_WARNING          thm.warn
#define TK_ERROR            thm.err
#define TK_INFO             thm.info
#define TK_ON_STATUS        thm.on_status
static ucol mixc(ucol a, ucol b, float t)          // a -> b by t (0..1), alpha from a
{
    int r = (int)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t), g = (int)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t),
        bl = (int)((a & 255) * (1 - t) + (b & 255) * t);
    return (a & 0xFF000000u) | (ucol)r << 16 | (ucol)g << 8 | (ucol)bl;
}
#define TOP_Y  24.0f                              // the top bar sits 24px down (spec screens)
#define BAR_CY (TOP_Y + TK_TOPBAR_H / 2.0f)
#define CONTENT_TOP (TOP_Y + TK_TOPBAR_H)
#define CLIP_TOP (ugfx_glass() == UGLASS_BLUR ? 0 : (int)CONTENT_TOP)   // blurred glass: lists scroll on under the top bar
#define HINT_Y ((float)H - 18 - TK_HINTBAR_H)

uint64_t (*ui_clock_us)(void);
// ---- frame profile (lazy loading, 12-12): what the frame loop spends its time on. A frame
// over PROF_SLOW_MS is logged with its parts (pinctl logs: "dashboard: slow frame"), at most a
// few a second; boot logs when the first frame and the first full Home were drawn.
static struct pin_image pf_app_art(int i, int k);
static struct pin_image pf_sys_art(int i, int k);
static struct pin_image pf_store_art(const char *id, int k);
enum { PF_POLL, PF_AUTO, PF_CARD, PF_GAMES, PF_WEB, PF_INPUT, PF_DRAW,      // the frame's steps
       PF_STORE_IO, PF_APP_TIME, PF_BG_LOAD, PF_USAGE, PF_SUSP, PF_ART, PF_STORE, PF_N };   // inside them
static const char *const pf_name[PF_N] = { "poll", "auto", "card", "games", "web", "input", "draw",
                                           "settings-io", "app-time", "bg-load", "usage", "susp", "art", "store" };
static uint64_t pf_us[PF_N];
static int pf_calls[PF_N];
static uint64_t pf_now(void) { return ui_clock_us ? ui_clock_us() : 0; }
static void pf_add(int k, uint64_t t0) { if (t0) { pf_us[k] += pf_now() - t0; pf_calls[k]++; } }
#define PROF_SLOW_MS 20
static struct pin_image pf_app_art(int i, int k) { uint64_t t = pf_now(); struct pin_image r = pin_shell_app_art(i, k); pf_add(PF_ART, t); return r; }
static struct pin_image pf_sys_art(int i, int k) { uint64_t t = pf_now(); struct pin_image r = pin_shell_system_art(i, k); pf_add(PF_ART, t); return r; }
static struct pin_image pf_store_art(const char *id, int k) { uint64_t t = pf_now(); struct pin_image r = pin_shell_store_art(id, k); pf_add(PF_ART, t); return r; }
int (*ui_osk_open)(int kind, const char *title, const char *text, int max_len);
int (*ui_osk_poll)(int *type, char *text, int cap);
void (*ui_osk_close)(void);

static int W = 1920, H = 1080, up;
static int output_w, output_h;
// The packaged shell uses the SDK store. Embedded shells advertise their
// available operations explicitly and may supply a separate update transport.
static struct pin_dash_services host = {
    sizeof host, PIN_DASH_FULL, 100, 2, NULL, NULL, NULL, NULL,
    pin_shell_store_get, pin_shell_store_update, NULL
};
static int has_service(unsigned mask) { return (host.capabilities & mask) == mask; }
int ui_bind_services(const struct pin_dash_services *s)
{
    if (!s || s->size < sizeof host || s->default_scale < 100 || s->default_scale > 200 ||
        s->default_scale % 25 || s->uploads_per_frame > 32 ||
        ((s->capabilities & PIN_DASH_INSTALL) &&
         (!(s->capabilities & PIN_DASH_BROWSE) || !s->install || !s->update)) ||
        ((s->capabilities & PIN_DASH_AUTO_UPDATE) && !(s->capabilities & PIN_DASH_INSTALL))) return -1;
    host = *s;
    return 0;
}
static int store_request(const char *id, int update)
{
    if (!has_service(PIN_DASH_INSTALL) || !id || !id[0]) return -1;
    return update ? host.update(id) : host.install(id);
}
static int ui_scale = 100;
int (*ui_scale_load)(void);
int (*ui_scale_save)(int percent);
static void layout_size(void)
{
    W = output_w * 100 / ui_scale;
    H = output_h * 100 / ui_scale;
    ugfx_layout(W, H);
}
static long now_ms, last_ms = -1;
static float dt = 1.0f / 60;
static long frame_no;
long ui_time_ms(void) { return now_ms; }

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float approach(float cur, float target, float rate)   // exponential smoothing (scrolling)
{
    if (reduce_motion) return target;
    float k = 1.0f - (float)exp(-rate * dt);
    float d = target - cur;
    if (fabsf(d) < 0.25f) return target;
    return cur + d * k;
}
static float ease(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }

// cubic-bezier(x1,y1,x2,y2) of the focus motion, solved for x = t.
static float bez(float t)
{
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    const float x1 = TK_EASE_FOCUS_X1, y1 = TK_EASE_FOCUS_Y1, x2 = TK_EASE_FOCUS_X2, y2 = TK_EASE_FOCUS_Y2;
    float u = t;
    for (int i = 0; i < 8; i++) {
        float iu = 1 - u;
        float x = 3 * iu * iu * u * x1 + 3 * iu * u * u * x2 + u * u * u - t;
        float dx = 3 * iu * iu * x1 + 6 * iu * u * (x2 - x1) + 3 * u * u * (1 - x2);
        if (fabsf(x) < 1e-4f || fabsf(dx) < 1e-5f) break;
        u = clampf(u - x / dx, 0, 1);
    }
    float iu = 1 - u;
    return 3 * iu * iu * u * y1 + 3 * iu * u * u * y2 + u * u * u;
}

// ------------------------------------------------------------------ screens / pages
// Microapp tabs (ui.h ui_app_tab): after the built-in screens, ATAB_MAX
// screens for the tabs installed apps ask for; only the first natabs show.
#define ATAB_MAX 6
enum { SCR_HOME, SCR_GAMES, SCR_SYSTEMS, SCR_APPS, SCR_STORE, SCR_SETTINGS, SCR_BUILTIN_N,
       SCR_ATAB0 = SCR_BUILTIN_N, SCR_N = SCR_ATAB0 + ATAB_MAX,
       SCR_LIBRARY = SCR_N, SCR_ALL };   // the library: a page (Settings > Storage), with its own scroll
// Carts: games that need an engine (any format: ROMs, Doom WADs, Flash, PICO-8, Scratch...),
// the Carts tab and the Store's type filter. One constant while the name settles.
#define CARTS_LABEL "Carts"
static const char *scr_builtin_name[SCR_BUILTIN_N] = { "Home", "Games", CARTS_LABEL, "Apps", "Store", "Settings" };
static const char *scr_name(int s);
static int scr_shown(int s);
static void stores_refresh(void);
static float sys_dlg_body(int draw, float x, float y, float cw, int *clicked);
enum { LIC_APP, LIC_STORE, LIC_SYSTEM };         // where a licence page's facts come from

enum { PG_NONE, PG_GAME, PG_STORE_GAME, PG_CREATOR, PG_SIGNIN, PG_SHOT, PG_TOOLKIT, PG_SYSTEM, PG_LIBRARY,
       PG_LICENCE, PG_LICTEXT,
       PG_ITEM, PG_DASHBOARD };                        // an installed engine, app, screen saver or store bridge: its own page         // licence and links of a game (page_t.shot: LIC_APP/STORE/SYSTEM), its full text
typedef struct {
    int type;
    char id[65];
    int focus;                   // focus to restore when coming back to the page below
    int system_opened;           // initial focus assigned
    int shot;                    // PG_SHOT: which screenshot
    float scroll, scroll_t;
} page_t;
#define MAXPAGES 6
static int screen;
static page_t pages[MAXPAGES];
static int npages;
static int scr_focus[SCR_ALL];
static long focus_into_until;    // bumpers: focus the new screen's content once it has some (until then)
static float scr_scroll[SCR_ALL], scr_scroll_t[SCR_ALL];
static long trans_t0;            // start of the last screen/page transition

// ------------------------------------------------------------------ items + focus
static int clip_stack[4][4], nclip;
typedef struct { int id; float x, y, w, h, r; int zone, lr; int clipped, clip[4]; } item_t;   // lr: Left/Right adjust it
static item_t *it, *pit;
static int it_cap, pit_cap;
static int item_capacity(item_t **list, int *cap, int count)
{
    if (count <= *cap) return 1;
    if (count > 100000000) return 0;
    int n = *cap ? *cap * 2 : 384;
    if (n < count) n = count;
    item_t *next = realloc(*list, (size_t)n * sizeof *next);
    if (!next) return 0;
    *list = next; *cap = n; return 1;
}
static int nit, npit;
static int focus;                // focused item id (0 = none)
static int act;                  // item activated this frame
// The mouse pointer (1920x1080 coordinates). scroll_hold: the focus came from
// hovering, so nothing scrolls to it (the list would slide under a still
// pointer and hover the next item); any key, click or wheel step ends it.
static float ptr_x = 960, ptr_y = 540;
static int ptr_on, ptr_click, ptr_drag, scroll_hold;
static unsigned ptr_held;
static long ptr_t;
static int ptr_os;               // the OS draws the pointer (ui_input_t.pointer_os)
static int cur_zone;             // zone of items being registered: 0 tabs, 1 content, 2 modal
static int want_tabs;
static int prev_focus, seen_focus;
// Who holds input: 1 the screen (its tabs and content), 2 a dialog, 0 something over
// the dashboard (the OS keyboard). The cursor (ring) is drawn only on the holder; the
// screen under a dialog keeps its focus as it was (zoom, hero), still, with no ring.
static int held_by = 1, held_prev = 1;
static long held_t0 = -100000;
static int under_focus, under_place;     // the screen's focus, and its ring's place, while it does not hold input
static int input_holder(void);
static int screen_held(void) { return held_by != 1 && cur_zone != 2; }   // registering the screen while it lacks input
static long focus_t0 = -100000;
static int key_info;             // "I" pressed this frame (Details)
static int key_alt;              // R / pad Y: Play Duo on game tiles, new code at sign-in
static int take_lr;              // the next item() takes Left/Right (slider, choice)
static int adj;                  // -1/+1: Left/Right on a focused lr item this frame
#define ID_TAB(i)    (100 + (i))
#define ID_SHELF(g)  ((g) < 64 ? 1000 + (g) : 200000000 + (g))  // Home "Continue playing"
#define ID_HSTORE(i) (1100 + (i))  // Home "From the store"
#define ID_GAME(i)   ((i) < 64 ? 1200 + (i) : 100000000 + (i))  // Games grid
#define ID_BTN(i)    (900 + (i))   // dialog buttons

static int item(int id, float x, float y, float w, float h, float r)
{
    if (item_capacity(&it, &it_cap, nit + 1)) {
        item_t *p = &it[nit++];
        p->id = id; p->x = x; p->y = y; p->w = w; p->h = h; p->r = r; p->zone = cur_zone; p->lr = take_lr;
        p->clipped = nclip > 0 && nclip <= 4;
        if (p->clipped) memcpy(p->clip, clip_stack[nclip - 1], sizeof p->clip);
    }
    take_lr = 0;
    if (id != focus) return 0;
    return act == id ? 2 : 1;
}

static const item_t *find_item(const item_t *list, int n, int id)
{
    for (int i = 0; i < n; i++) if (list[i].id == id) return &list[i];
    return 0;
}

// How focused an item is, 0..1, eased (it scales up, the previous one down).
static float focus_k(int id)
{
    if (screen_held()) return id == under_focus;     // frozen as it was when input went elsewhere
    float t = bez((now_ms - focus_t0) / (float)TK_MOTION_FOCUS);
    if (id == focus) return t;
    if (id == prev_focus) return 1 - t;
    return 0;
}

// ------------------------------------------------------------------ clip stack
static void clip_push(int x, int y, int w, int h)
{
    if (nclip < 4) { clip_stack[nclip][0] = x; clip_stack[nclip][1] = y; clip_stack[nclip][2] = w; clip_stack[nclip][3] = h; }
    nclip++;
    ugfx_clip(x, y, w, h);
}
static void clip_pop(void)
{
    if (nclip > 0) nclip--;
    if (nclip > 0 && nclip <= 4) ugfx_clip(clip_stack[nclip - 1][0], clip_stack[nclip - 1][1], clip_stack[nclip - 1][2], clip_stack[nclip - 1][3]);
    else ugfx_noclip();
}

// Focus decoration: fx_begin() scales what follows, fx_end() restores. The
// focused widget's glow and ring are not drawn there but in a last pass over
// everything (focus_overlay(), end of draw_frame), so neighbours drawn later
// never cut them off. Clipped only to the screen, or to a scrolled list's
// viewport when the item itself is cut by it.
typedef struct { int on; float x, y, w, h, r, k, alpha; int clip[4], clipped; } fo_t;
static fo_t fo, fu;                      // the holder's focused widget; the screen's, under something holding input
typedef struct { float x, y, w, h, r, k, s; int on, ring; } fx_t;
static fx_t fxs[4];
static int nfx;
static float held_fade(void);
static int test_hide_focus;              // ui_test_hide_focus(): the ring audit's frame without it
// How much of the cursor shows: fading out under what took input, back in when it returns.
static float cursor_fade(void)
{
    if (screen_held()) return 1 - held_fade();
    return held_by == 1 && held_prev != 1 ? held_fade() : 1;
}
static void fx_begin(int id, float x, float y, float w, float h, float r, int row)
{
    fx_t *f = &fxs[nfx < 4 ? nfx : 3];
    nfx++;
    f->k = focus_k(id);
    f->ring = screen_held() ? id == under_focus : id == focus;
    f->on = f->k > 0.001f;
    float sc = row ? TK_FOCUS_SCALE_ROW : TK_FOCUS_SCALE;
    if (look_hl == HL_LIFT) sc = 1 + (sc - 1) * 1.5f;   // Lift: rises a little further
    f->s = 1 + (sc - 1) * f->k;
    f->x = x; f->y = y; f->w = w; f->h = h; f->r = r;
    if (!f->on) return;
    float cx = x + w / 2, cy = y + h / 2, sw = w * f->s, sh = h * f->s;
    if (f->ring) {                                   // for focus_overlay() / under_ring()
        fo_t *o = screen_held() ? &fu : &fo;
        o->on = 1;
        o->x = cx - sw / 2; o->y = cy - sh / 2; o->w = sw; o->h = sh; o->r = r * f->s; o->k = f->k;
        o->alpha = ugfx_alpha();
        o->clipped = 0;
        if (nclip > 0 && nclip <= 4) {
            const int *c = clip_stack[nclip - 1];
            for (int i = 0; i < 4; i++) o->clip[i] = c[i];
            o->clipped = o->x < c[0] || o->y < c[1] || o->x + o->w > c[0] + c[2] || o->y + o->h > c[1] + c[3];
        }
    }
    if (f->ring && look_hl == HL_LIFT && !test_hide_focus) {   // Lift: a deeper shadow, under the item
        float a = f->k * cursor_fade();
        if (a > 0.01f) ugfx_glow(cx - sw / 2 + 4, cy - sh / 2 + 6 + 10 * a, sw - 8, sh, r * f->s, 22, ucol_a(th_light ? 0x66000000u : 0xB0000000u, a));
    }
    ugfx_push_scale(cx, cy, f->s);
}
static void fx_end(void)
{
    if (nfx <= 0) return;
    nfx--;
    fx_t *f = &fxs[nfx < 4 ? nfx : 3];
    if (!f->on) return;
    ugfx_pop();
}
// The focused widget's glow and ring, over everything drawn this frame.
static int focus_place;                  // screen, page depth and dialog: where the focus is (draw_frame)
// The highlight styles other than smoke and outline, round (x,y,w,h,r) at strength k (0..1).
// id/place: where the focus is (the underline slides within a place and jumps across).
static void focus_style(float x, float y, float w, float h, float r, float k, int id, int place)
{
    ucol acc = TK_FOCUS_RING_COLOR, lit = ucol_mix(acc | 0xFF000000u, 0xFFFFFFFFu, th_light ? 0.25f : 0.6f);
    float tm = reduce_motion ? 0 : (float)(now_ms % 1000000) / 1000.0f;
    switch (look_hl) {
    case HL_GLOW: {                                        // soft bloom, breathing over 2.4 s
        float b = reduce_motion ? 1 : 0.82f + 0.18f * sinf(tm * 6.2831853f / 2.4f);
        ugfx_glow_ring(x - 2, y - 2, w + 4, h + 4, r + 2, 6 * b, 56 * b, ucol_a(acc, (th_light ? 0.85f : 0.95f) * k * b));
        ugfx_glow_ring(x - 1, y - 1, w + 2, h + 2, r + 1, 0, 16, ucol_a(lit, 0.45f * k));
        break;
    }
    case HL_NEON: {                                        // a bright core and a tight glow
        float g = 5;
        ugfx_glow_ring(x - g - 2, y - g - 2, w + 2 * g + 4, h + 2 * g + 4, r + g + 2, 1, 16, ucol_a(acc, 0.85f * k));
        ugfx_rrect_line(x - g - 2, y - g - 2, w + 2 * g + 4, h + 2 * g + 4, r + g + 2, 3, ucol_a(acc, k));
        ugfx_rrect_line(x - g - 1, y - g - 1, w + 2 * g + 2, h + 2 * g + 2, r + g + 1, 1, ucol_a(lit, k));
        break;
    }
    case HL_SHIMMER: {                                     // a thin edge, a light running round it (3 s a lap)
        float g = 4, X = x - g, Y = y - g, Wd = w + 2 * g, Ht = h + 2 * g, R = r + g;
        ugfx_rrect_line(X, Y, Wd, Ht, R, 2, ucol_a(acc, 0.9f * k));
        if (!reduce_motion) {
            float lap = tm / 3.0f;
            float per = 2 * (Wd + Ht), d = (lap - floorf(lap)) * per, px, py;   // along the edge, clockwise from top-left
            if (d < Wd) { px = X + d; py = Y; }
            else if (d < Wd + Ht) { px = X + Wd; py = Y + (d - Wd); }
            else if (d < 2 * Wd + Ht) { px = X + Wd - (d - Wd - Ht); py = Y + Ht; }
            else { px = X; py = Y + Ht - (d - 2 * Wd - Ht); }
            // keep the light on the rounded corners' curve, roughly: pull it inside by the radius where it cuts a corner
            float cx = fminf(fmaxf(px, X + R), X + Wd - R), cy = fminf(fmaxf(py, Y + R), Y + Ht - R);
            float dx = px - cx, dy = py - cy, dl = sqrtf(dx * dx + dy * dy);
            if (dl > R) { px = cx + dx / dl * R; py = cy + dy / dl * R; }
            ugfx_glow(px - 10, py - 2, 20, 4, 2, 10, ucol_a(lit, 0.9f * k));
            ugfx_glow(px - 3, py - 3, 6, 6, 3, 5, ucol_a(0xFFFFFFFFu, 0.8f * k));
        }
        break;
    }
    case HL_LIFT:                                          // (the shadow went under it in fx_begin) a brighter edge
        ugfx_rrect_line(x, y, w, h, r, 2, ucol_a(th_light ? 0xFFFFFFFFu : lit, 0.75f * k));
        break;
    case HL_UNDERLINE: {                                   // a short bar under it, sliding within a place
        static float ux, uy, uw; static int uplace = -1; static long useen;
        float tw = fmaxf(36, fminf(w * 0.4f, 160)), tx = x + (w - tw) / 2, ty = y + h + 8;
        if (uplace != place || now_ms - useen > 250 || reduce_motion) { ux = tx; uy = ty; uw = tw; uplace = place; }
        useen = now_ms;
        ux = approach(ux, tx, 22); uy = approach(uy, ty, 22); uw = approach(uw, tw, 22);
        ugfx_glow(ux, uy, uw, 5, 2.5f, 8, ucol_a(acc, 0.5f * k));
        ugfx_rrect(ux, uy, uw, 5, 2.5f, ucol_a(acc, fmaxf(k, 0.0f)));
        (void)id;
        break;
    }
    }
}
static void ring_at(fo_t *f, float fade, int id, int place)
{
    if (!f->on) return;
    f->on = 0;
    if (test_hide_focus || fade <= 0.001f) return;
    float a = ugfx_alpha();
    ugfx_set_alpha(f->alpha * fade);
    if (f->clipped) ugfx_clip(f->clip[0], f->clip[1], f->clip[2], f->clip[3]);
    float x = f->x, y = f->y, w = f->w, h = f->h, r = f->r, k = f->k;
    float g = TK_FOCUS_GAP, o = TK_FOCUS_RING_OUTER;
    // the smoke ring where it is on and working, else the outline. Its group is the place the
    // focus is in: the ring glides between neighbours there and re-forms when the place changes.
    if (look_hl != HL_SMOKE && look_hl != HL_OUTLINE) focus_style(x, y, w, h, r, look_hl == HL_UNDERLINE ? fade : k * fade, id, place);
    else if (!ugfx_smoke_ring(x, y, w, h, r, k * fade, id, place, now_ms)) {
        k *= fade;
        ugfx_glow_ring(x - o, y - o, w + 2 * o, h + 2 * o, r + o, TK_FOCUS_GLOW_SPREAD, TK_FOCUS_GLOW_BLUR, ucol_a(TK_FOCUS_GLOW_COLOR, k));
        ugfx_rrect_line(x - g, y - g, w + 2 * g, h + 2 * g, r + g, g, ucol_a(TK_FOCUS_GAP_COLOR, k));
        ugfx_rrect_line(x - o, y - o, w + 2 * o, h + 2 * o, r + o, o - g, ucol_a(TK_FOCUS_RING_COLOR, k));
    }
    if (f->clipped) ugfx_noclip();
    ugfx_set_alpha(a);
}
static float held_fade(void) { return reduce_motion ? 1 : bez((now_ms - held_t0) / (float)TK_MOTION_DIALOG); }
// The holder's cursor, over everything drawn this frame. While the screen's own cursor
// is still fading out (input just went elsewhere) the holder's waits: one ring at a time.
static void focus_overlay(void)
{
    if (held_by != 1 && held_fade() < 1) { fo.on = 0; return; }
    ring_at(&fo, held_by == 1 && held_prev != 1 ? held_fade() : 1, focus, focus_place);   // fades back in when input returns
}
// The screen's cursor fading out under whatever took input (drawn before the dialog, under it).
static void under_ring(void)
{
    if (held_by == 1) { fu.on = 0; return; }
    ring_at(&fu, 1 - held_fade(), under_focus, under_place);
}
// item() + fx_begin(): the usual start of a focusable widget (end with fx_end()).
static int focusable(int id, float x, float y, float w, float h, float r, int row)
{
    int f = item(id, x, y, w, h, r);
    fx_begin(id, x, y, w, h, r, row);
    return f;
}

static int carts_nav(int dir);
// Spatial navigation over last frame's items of `zone`.
static int nav_pick(int dir, int zone)
{
    const item_t *c = find_item(pit, npit, focus);
    if (!c) return 0;
    if (zone == 1 && screen == SCR_SYSTEMS && !npages) {
        int next = carts_nav(dir);
        if (next >= 0) return next;
    }
    float cx = c->x + c->w / 2, cy = c->y + c->h / 2;
    int best = 0;
    float bs = 1e30f;
    for (int i = 0; i < npit; i++) {
        const item_t *o = &pit[i];
        if (o->id == focus || o->zone != zone) continue;
        float ox = o->x + o->w / 2, oy = o->y + o->h / 2;
        float along, across;
        if (dir == UIK_RIGHT)      { if (o->x + o->w <= c->x + c->w - 1 || ox <= cx + 1) continue; along = o->x - (c->x + c->w); across = fabsf(oy - cy); }
        else if (dir == UIK_LEFT)  { if (o->x >= c->x + 1 || ox >= cx - 1) continue; along = c->x - (o->x + o->w); across = fabsf(oy - cy); }
        else if (dir == UIK_DOWN)  { if (o->y + o->h <= c->y + c->h - 1 || oy <= cy + 1) continue; along = o->y - (c->y + c->h); across = fabsf(ox - cx); }
        else                       { if (o->y >= c->y + 1 || oy >= cy - 1) continue; along = c->y - (o->y + o->h); across = fabsf(ox - cx); }
        if (along < 0) along = 0;
        float ov;
        if (dir == UIK_LEFT || dir == UIK_RIGHT)
            ov = fminf(o->y + o->h, c->y + c->h) - fmaxf(o->y, c->y);
        else
            ov = fminf(o->x + o->w, c->x + c->w) - fmaxf(o->x, c->x);
        if (ov > 0) across *= 0.25f;
        float s = along + across * 2.0f;
        if (s < bs) { bs = s; best = o->id; }
    }
    return best;
}

static int first_in_zone(int zone)
{
    for (int i = 0; i < npit; i++) if (pit[i].zone == zone) return pit[i].id;
    return 0;
}

// ------------------------------------------------------------------ input
static unsigned prev_held, rep_key;
static long rep_t;
static unsigned char prev_hid[8];
static int text_active;          // a text field has the keyboard
static char search_q[48];
static char sp_q[48];            // a system page's search (Carts)
static char *txt_buf = search_q;     // the field being typed into
static int txt_cap = sizeof search_q;
static int search_dirty;

int ui_text_active(void) { return text_active; }

static unsigned edges(const ui_input_t *in)
{
    unsigned held = in ? in->held : 0;
    unsigned pressed = held & ~prev_held;
    unsigned dirs = UIK_UP | UIK_DOWN | UIK_LEFT | UIK_RIGHT;
    if (pressed & dirs) {
        rep_key = pressed & dirs;
        rep_key &= (unsigned)-(int)rep_key;          // lowest bit only
        rep_t = now_ms + 380;
    } else if (rep_key && (held & rep_key) && now_ms >= rep_t) {
        pressed |= rep_key;
        rep_t = now_ms + 85;
    }
    if (!(held & rep_key)) rep_key = 0;
    prev_held = held;
    return pressed;
}

// The OS on-screen keyboard (ui_osk_*): a field that starts taking text
// after a pad was used (the store search, a text row, the store address /
// name) opens it; every edit lands in the field, Done is Enter, Cancel is Esc
// (the old text back), and a physical key closes it: typing goes on here.
static char *osk_on;             // the field the OS keyboard is editing
static char *osk_seen;           // the field text_active was for last frame
static int txt_esc;              // (tentative: defined with the fields below)
static char cname_buf[64], add_url[128], rename_buf[64];
static int hint_pad;
static void osk_copy(char *dst, int cap, const char *src)   // whole UTF-8 characters
{
    int n = (int)strlen(src);
    if (n > cap - 1) { n = cap - 1; while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--; }
    memmove(dst, src, (size_t)n);
    dst[n] = 0;
}
static void osk_sync(void)
{
    char *field = text_active ? txt_buf : 0;
    if (osk_on && field != osk_on) { if (ui_osk_close) ui_osk_close(); osk_on = 0; }   // the field ended another way
    if (field && field != osk_seen && hint_pad && ui_osk_open && ui_osk_poll) {   // just activated, with a pad
        int kind = field == search_q || field == sp_q ? UI_OSK_SEARCH : field == add_url ? UI_OSK_URL : UI_OSK_TEXT;
        const char *title = field == search_q || field == sp_q ? "Search games" : field == cname_buf ? "Console name" :
                            field == add_url ? "Store address" : "Store name";
        if (ui_osk_open(kind, title, field, txt_cap - 1) == 0) osk_on = field;
    }
    osk_seen = field;
    if (!osk_on) return;
    static char t[1024];
    int type;
    while (osk_on && ui_osk_poll(&type, t, (int)sizeof t) == 1) {
        osk_copy(osk_on, txt_cap, t);
        if (type == UI_OSK_EV_DONE || type == UI_OSK_EV_CANCEL) {
            text_active = 0; search_dirty = 1;
            txt_esc = type == UI_OSK_EV_CANCEL;
            osk_seen = 0;
        }
        if (type != UI_OSK_EV_EDIT) osk_on = 0;    // (KEYBOARD: the field stays, typed into here)
    }
    memset(t, 0, sizeof t);
}

static char hid_char(unsigned u, int shift)
{
    if (u >= 0x04 && u <= 0x1D) return (char)((shift ? 'A' : 'a') + (int)(u - 0x04));
    if (u >= 0x1E && u <= 0x26) return (char)('1' + (int)(u - 0x1E));
    if (u == 0x27) return '0';
    if (u == 0x2C) return ' ';
    if (u == 0x2D) return '-';
    if (u == 0x37) return '.';
    if (u == 0x33 && shift) return ':';
    if (u == 0x38 && !shift) return '/';
    return 0;
}

static int hid_new(const unsigned char *hid, unsigned char *out, int max)
{
    int n = 0;
    if (!hid) return 0;
    for (int i = 2; i < 8; i++) {
        if (!hid[i]) continue;
        int was = 0;
        for (int j = 2; j < 8; j++) if (prev_hid[j] == hid[i]) was = 1;
        if (!was && n < max) out[n++] = hid[i];
    }
    return n;
}

// ------------------------------------------------------------------ data caches
static int catalog_cap;
static struct pin_app_info *games;
static int ngames, *recent, nrecent;
static int game_id_index(int id)
{
    int i = id >= 100000000 && id < 200000000 ? id - 100000000 :
            id >= 1200 && id < 1264 ? id - 1200 : -1;
    return i >= 0 && i < ngames ? i : -1;
}
static int shelf_id_index(int id)
{
    int i = id >= 200000000 && id < 300000000 ? id - 200000000 :
            id >= 1000 && id < 1064 ? id - 1000 : -1;
    return i >= 0 && i < ngames ? i : -1;
}
#define MAXG (catalog_cap ? catalog_cap : 1)
// Engines (6d): never shown as games; kept to tell "installed" in the store.
static char (*eng_id)[65];
static int *eng_ver, nengines;
// Engine/system counts grow as users install consoles. Do not silently drop
// metadata (and therefore wordmarks) after a fixed number of formats.
static struct pin_format_info *fmts;
static int nfmts;
static struct pin_system_info *systems;
static int *system_slots;               // SDK index, even when a metadata read is skipped
static int nsys;
static char (*gtags)[160];            // tags of games[i] (manifest + derived emulated/native), comma-separated
static int *gapp;                   // pin_shell_app_get index of games[i]
#define MAXA MAXG
static struct pin_app_info *apps;   // installed apps ("type": "app"), screensavers included
static int *aapp, napps;            // their pin_shell_app_get index
typedef struct { char id[65], title[64], type[8], category[32]; uint64_t size; long last_played; int app; } installed_t;   // app: pin_shell_app_get index
static installed_t *inst;   // everything installed but shells
static int ninst;
static int catalog_resize(int n)
{
    if (n <= catalog_cap) return 1;
    if (n > 10000000) return 0;
    int cap = catalog_cap ? catalog_cap * 2 : 64;
    if (cap < n) cap = n;
    // Allocate a complete new set before replacing the current catalog.
    struct pin_app_info *g = calloc(cap, sizeof *g), *a = calloc(cap, sizeof *a);
    int *r = malloc(cap * sizeof *r), *ga = malloc(cap * sizeof *ga),
        *aa = malloc(cap * sizeof *aa), *ev = malloc(cap * sizeof *ev);
    char (*tags)[160] = calloc(cap, sizeof *tags);
    char (*ei)[65] = calloc(cap, sizeof *ei);
    installed_t *in = calloc(cap, sizeof *in);
    if (!g || !a || !r || !ga || !aa || !ev || !tags || !ei || !in) {
        free(g); free(a); free(r); free(ga); free(aa); free(ev);
        free(tags); free(ei); free(in); return 0;
    }
    free(games); free(apps); free(recent); free(gapp); free(aapp); free(eng_ver);
    free(gtags); free(eng_id); free(inst);
    games=g; apps=a; recent=r; gapp=ga; aapp=aa; eng_ver=ev;
    gtags=tags; eng_id=ei; inst=in; catalog_cap=cap;
    return 1;
}

static int is_saver(const struct pin_app_info *a) { return !strcasecmp(a->category, "Screen savers") || !strcasecmp(a->category, "screensaver"); }
// ------------------------------------------------------------------ microapp tabs (the data)
// An app whose manifest names a "tab" (ui.h ui_app_tab) gets one; apps that
// name the same tab id share it. Its title: the built-in name of a known id,
// else what its earliest-installed app says (else that app's title). The
// tabs go before Settings, by title. More tabs than ATAB_MAX fold into
// a final "More" tab. Uninstalling a tab's last app removes the tab.
// "hide_from_apps" takes an app with a tab off the Apps tab (only then: an
// app is never left with no way in).
#define ATAB_APPS 8                              // apps on one tab
typedef struct { char id[24], title[24]; int icon, n, app[ATAB_APPS]; } atab_t;   // app[]: apps[] indices
static atab_t atabs[ATAB_MAX];
static int natabs;
#define ATAB_HIDDEN_MAX 32
static char atab_hidden[ATAB_HIDDEN_MAX][65];
static int natab_hidden;
int (*ui_app_tab)(const char *app_id, ui_app_tab_t *out);
static const struct { const char *id, *title; int icon; } atab_known[] = {
    { "media", "Media", UI_ICON_PLAY }, { "social", "Social", UI_ICON_USERS },
    { "music", "Music", UI_ICON_VOLUME }, { "video", "Video", UI_ICON_TV },
};
static const struct { const char *name; int icon; } atab_icons[] = {   // the manifest's "icon": a built-in glyph
    { "play", UI_ICON_PLAY }, { "media", UI_ICON_PLAY }, { "music", UI_ICON_VOLUME }, { "tv", UI_ICON_TV },
    { "video", UI_ICON_TV }, { "users", UI_ICON_USERS }, { "people", UI_ICON_USERS }, { "social", UI_ICON_USERS },
    { "chat", UI_ICON_MESSAGE }, { "message", UI_ICON_MESSAGE }, { "globe", UI_ICON_GLOBE }, { "star", UI_ICON_STAR },
    { "gamepad", UI_ICON_GAMEPAD }, { "camera", UI_ICON_CAMERA }, { "clock", UI_ICON_CLOCK }, { "sparkle", UI_ICON_SPARKLE },
};
// Screen ids are stable for saved focus and routes. Settings is always last.
static int tab_at(int pos)
{
    if (pos < SCR_SETTINGS) return pos;
    return pos == SCR_SETTINGS + natabs ? SCR_SETTINGS : SCR_ATAB0 + pos - SCR_SETTINGS;
}
static int adjacent_tab(int from, int step, int wrap)
{
    int count = SCR_BUILTIN_N + natabs;
    for (int i = 0; i < count; ++i) if (tab_at(i) == from) {
        int dest = i + step;
        if (!wrap && (dest < 0 || dest >= count)) return from;
        return tab_at((dest + count) % count);
    }
    return SCR_HOME;
}
static int scr_shown(int s) { return s >= 0 && (s < SCR_BUILTIN_N || (s >= SCR_ATAB0 && s - SCR_ATAB0 < natabs)); }
static const char *scr_name(int s) { return s < SCR_BUILTIN_N ? scr_builtin_name[s] : s - SCR_ATAB0 < natabs ? atabs[s - SCR_ATAB0].title : ""; }
static int atab_of_screen(int s) { return s >= SCR_ATAB0 && s - SCR_ATAB0 < natabs ? s - SCR_ATAB0 : -1; }
static int app_hidden(const char *id)
{
    for (int i = 0; i < natab_hidden; i++) if (!strcmp(atab_hidden[i], id)) return 1;
    return 0;
}

// A small JSON reader for the manifest (the fields above only; everything
// else is skipped, strictly enough that a broken file gives no tab).
typedef struct { const char *p, *e; } jcur_t;
static void js_ws(jcur_t *c) { while (c->p < c->e && (*c->p == ' ' || *c->p == '\t' || *c->p == '\n' || *c->p == '\r')) c->p++; }
static int js_str(jcur_t *c, char *out, size_t cap)      // a string (escapes simplified); 0 ok
{
    size_t n = 0;
    if (c->p >= c->e || *c->p != '"') return -1;
    c->p++;
    while (c->p < c->e && *c->p != '"') {
        char ch = *c->p++;
        if (ch == '\\') {
            if (c->p >= c->e) return -1;
            ch = *c->p++;
            if (ch == 'u') { if (c->e - c->p < 4) return -1; c->p += 4; ch = '?'; }
            else if (ch == 'n' || ch == 't' || ch == 'r' || ch == 'b' || ch == 'f') ch = ' ';
        }
        if (out && n + 1 < cap) out[n++] = ch;
    }
    if (c->p >= c->e) return -1;
    c->p++;
    if (out && cap) out[n] = 0;
    return 0;
}
static int js_skip(jcur_t *c, int depth)                 // any value; 0 ok
{
    js_ws(c);
    if (c->p >= c->e || depth > 32) return -1;
    char ch = *c->p;
    if (ch == '"') return js_str(c, 0, 0);
    if (ch == '{' || ch == '[') {
        char close = ch == '{' ? '}' : ']';
        c->p++; js_ws(c);
        if (c->p < c->e && *c->p == close) { c->p++; return 0; }
        for (;;) {
            if (ch == '{') {
                js_ws(c);
                if (js_str(c, 0, 0)) return -1;
                js_ws(c);
                if (c->p >= c->e || *c->p != ':') return -1;
                c->p++;
            }
            if (js_skip(c, depth + 1)) return -1;
            js_ws(c);
            if (c->p >= c->e) return -1;
            if (*c->p == ',') { c->p++; continue; }
            if (*c->p == close) { c->p++; return 0; }
            return -1;
        }
    }
    const char *s = c->p;                                // number, true, false, null
    while (c->p < c->e && ((*c->p >= 'a' && *c->p <= 'z') || (*c->p >= '0' && *c->p <= '9') ||
                           *c->p == '-' || *c->p == '+' || *c->p == '.' || *c->p == 'E')) c->p++;
    return c->p > s ? 0 : -1;
}
// Walk an object's members: cb(key, cursor at the value) consumes the value (0 ok).
static int js_object(jcur_t *c, int (*cb)(void *u, const char *key, jcur_t *c), void *u)
{
    js_ws(c);
    if (c->p >= c->e || *c->p != '{') return -1;
    c->p++; js_ws(c);
    if (c->p < c->e && *c->p == '}') { c->p++; return 0; }
    for (;;) {
        char key[32];
        js_ws(c);
        if (js_str(c, key, sizeof key)) return -1;
        js_ws(c);
        if (c->p >= c->e || *c->p != ':') return -1;
        c->p++; js_ws(c);
        if (cb(u, key, c)) return -1;
        js_ws(c);
        if (c->p >= c->e) return -1;
        if (*c->p == ',') { c->p++; continue; }
        if (*c->p == '}') { c->p++; return 0; }
        return -1;
    }
}
typedef struct { char id[64], title[96], icon[32]; int has_tab, hide, compact; char mini_id[64]; } atab_parse_t;
static int atab_tab_member(void *u, const char *key, jcur_t *c)
{
    atab_parse_t *t = u;
    char *dst = !strcmp(key, "id") ? t->id : !strcmp(key, "title") ? t->title : !strcmp(key, "icon") ? t->icon : 0;
    size_t cap = dst == t->id ? sizeof t->id : dst == t->title ? sizeof t->title : sizeof t->icon;
    if (dst && c->p < c->e && *c->p == '"') return js_str(c, dst, cap);
    return js_skip(c, 2);
}
static int atab_mini_member(void *u, const char *key, jcur_t *c)
{
    atab_parse_t *t = u;
    if (!strcmp(key, "id") && c->p < c->e && *c->p == '"') return js_str(c, t->mini_id, sizeof t->mini_id);
    if (!strcmp(key, "compact")) t->compact = c->e - c->p >= 4 && !strncmp(c->p, "true", 4);
    return js_skip(c, 2);
}
static int atab_top_member(void *u, const char *key, jcur_t *c)
{
    atab_parse_t *t = u;
    if (!strcmp(key, "tab") && c->p < c->e && *c->p == '{') { t->has_tab = 1; return js_object(c, atab_tab_member, t); }
    if (!strcmp(key, "minidash_tab") && c->p < c->e && *c->p == '{') return js_object(c, atab_mini_member, t);
    if (!strcmp(key, "hide_from_apps")) t->hide = c->e - c->p >= 4 && !strncmp(c->p, "true", 4);
    return js_skip(c, 1);
}
static void utf8_cut(char *s, size_t cap)                // fit cap - 1 bytes, never half a character
{
    size_t n = strlen(s);
    if (n < cap) return;
    n = cap - 1;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    s[n] = 0;
}
static int valid_tab_id(const char *s)
{
    size_t n = strlen(s);
    if (!n || n >= sizeof ((ui_app_tab_t *)0)->id) return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '_')) return 0;
    return 1;
}
int ui_app_tab_parse(const char *json, size_t len, ui_app_tab_t *out)
{
    atab_parse_t t;
    memset(&t, 0, sizeof t);
    memset(out, 0, sizeof *out);
    if (!json) return 0;
    jcur_t c = { json, json + len };
    if (js_object(&c, atab_top_member, &t)) return 0;
    // A compact mini-dash tab is also a valid way into an app. Only an
    // explicit dashboard "tab" contributes a screen to the dashboard.
    if (!t.has_tab) {
        out->hide_from_apps = t.hide && t.compact && valid_tab_id(t.mini_id);
        return 0;
    }
    if (!valid_tab_id(t.id)) return 0;
    size_t n = strlen(t.id);
    char *b = t.title;                                   // the title: trimmed, at most 23 bytes
    while (*b == ' ') b++;
    for (size_t k = strlen(b); k && b[k - 1] == ' '; k--) b[k - 1] = 0;
    utf8_cut(b, sizeof out->title);
    memcpy(out->id, t.id, n + 1);
    snprintf(out->title, sizeof out->title, "%s", b);
    if (strlen(t.icon) < sizeof out->icon) snprintf(out->icon, sizeof out->icon, "%s", t.icon);
    out->hide_from_apps = t.hide;
    return 1;
}

// The app last shown on each tab (tabs.json in the dashboard's folder:
// {"<tab id>": "<app id>", ...}), so a shared tab opens on it.
#define ATAB_MEM 16
static struct { char tab[24], app[65]; } atab_mem[ATAB_MEM];
static int natab_mem, atab_mem_loaded;
static long atab_mem_dirty;                    // changed at (ms), 0 = saved: written once the choice settles (atab_mem_flush)
static int atab_mem_member(void *u, const char *key, jcur_t *c)
{
    (void)u;
    char v[65];
    if (c->p >= c->e || *c->p != '"') return js_skip(c, 1);
    if (js_str(c, v, sizeof v)) return -1;
    if (natab_mem < ATAB_MEM && strlen(key) < sizeof atab_mem[0].tab) {
        snprintf(atab_mem[natab_mem].tab, sizeof atab_mem[0].tab, "%s", key);
        snprintf(atab_mem[natab_mem++].app, sizeof atab_mem[0].app, "%s", v);
    }
    return 0;
}
static void atab_mem_load(void)
{
    if (atab_mem_loaded) return;
    atab_mem_loaded = 1;
    char j[2048];
    int n = ui_store_read ? ui_store_read("tabs.json", j, (int)sizeof j - 1) : -1;
    if (n <= 0) return;
    jcur_t c = { j, j + n };
    if (js_object(&c, atab_mem_member, 0)) natab_mem = 0;
}
static const char *atab_mem_get(const char *tab)
{
    atab_mem_load();
    for (int i = 0; i < natab_mem; i++) if (!strcmp(atab_mem[i].tab, tab)) return atab_mem[i].app;
    return 0;
}
static void atab_mem_set(const char *tab, const char *app)
{
    const char *was = atab_mem_get(tab);
    if (was && !strcmp(was, app)) return;
    int i = 0;
    while (i < natab_mem && strcmp(atab_mem[i].tab, tab)) i++;
    if (i == natab_mem) {
        if (natab_mem == ATAB_MEM) { memmove(atab_mem, atab_mem + 1, sizeof atab_mem[0] * (ATAB_MEM - 1)); i = ATAB_MEM - 1; }
        else natab_mem++;
        snprintf(atab_mem[i].tab, sizeof atab_mem[0].tab, "%s", tab);
    }
    snprintf(atab_mem[i].app, sizeof atab_mem[0].app, "%s", app);
    atab_mem_dirty = now_ms ? now_ms : 1;
}
// Not a card write for every chip passed: 2 s after the last change, or now (force).
static void atab_mem_flush(int force)
{
    if (!atab_mem_dirty || (!force && now_ms - atab_mem_dirty < 2000)) return;
    atab_mem_dirty = 0;
    if (!ui_store_write) return;
    char j[2048];
    int n = snprintf(j, sizeof j, "{");
    for (int k = 0; k < natab_mem && n < (int)sizeof j - 160; k++)    // ids are [A-Za-z0-9._-]: nothing to escape
        n += snprintf(j + n, sizeof j - (size_t)n, "%s\"%s\": \"%s\"", k ? ", " : "", atab_mem[k].tab, atab_mem[k].app);
    n += snprintf(j + n, sizeof j - (size_t)n, "}");
    ui_store_write("tabs.json", j, n);
}
// The app a tab shows: the one last shown there, else its first.
static int atab_sel(int k)
{
    const char *m = atab_mem_get(atabs[k].id);
    for (int j = 0; m && j < atabs[k].n; j++) if (!strcmp(apps[atabs[k].app[j]].id, m)) return j;
    return 0;
}

static void go_screen(int s);
static void atabs_rebuild(void)
{
    char was[24] = "";                                   // the tab on screen keeps being on screen
    int cur = atab_of_screen(screen);
    if (cur >= 0) snprintf(was, sizeof was, "%s", atabs[cur].id);
    struct grp { char id[24], title[24]; int icon, n, app[ATAB_APPS]; long long t0; } g[16];
    int ng = 0;
    natabs = natab_hidden = 0;
    for (int k = 0; ui_app_tab && k < napps; k++) {
        if (is_saver(&apps[k])) continue;
        ui_app_tab_t t;
        memset(&t, 0, sizeof t);
        int has_tab = ui_app_tab(apps[k].id, &t);
        if (!has_tab && t.hide_from_apps && natab_hidden < ATAB_HIDDEN_MAX)
            snprintf(atab_hidden[natab_hidden++], 65, "%s", apps[k].id);
        if (has_tab != 1 || !t.id[0]) continue;
        int j = 0;
        while (j < ng && strcmp(g[j].id, t.id)) j++;
        if (j == ng) {
            if (ng == (int)(sizeof g / sizeof g[0])) continue;
            memset(&g[j], 0, sizeof g[j]);
            snprintf(g[j].id, sizeof g[j].id, "%s", t.id);
            g[j].icon = -1; g[j].t0 = -1;
            ng++;
        }
        if (g[j].n == ATAB_APPS) continue;
        long long when = ui_app_time ? ui_app_time(apps[k].id) : 0;
        if (g[j].t0 < 0 || when < g[j].t0) {             // the earliest installed app names the tab
            g[j].t0 = when;
            snprintf(g[j].title, sizeof g[j].title, "%s", t.title[0] ? t.title : apps[k].title);
            utf8_cut(g[j].title, sizeof g[j].title);
            g[j].icon = -1;
            for (size_t q = 0; q < sizeof atab_icons / sizeof atab_icons[0]; q++)
                if (!strcmp(t.icon, atab_icons[q].name)) g[j].icon = atab_icons[q].icon;
        }
        int at = g[j].n;                                 // the apps on a tab: by title
        while (at > 0 && strcasecmp(apps[g[j].app[at - 1]].title, apps[k].title) > 0) { g[j].app[at] = g[j].app[at - 1]; at--; }
        g[j].app[at] = k;
        g[j].n++;
        if (t.hide_from_apps && natab_hidden < ATAB_HIDDEN_MAX) snprintf(atab_hidden[natab_hidden++], 65, "%s", apps[k].id);
    }
    for (int j = 0; j < ng; j++)
        for (size_t q = 0; q < sizeof atab_known / sizeof atab_known[0]; q++)
            if (!strcmp(g[j].id, atab_known[q].id)) {
                snprintf(g[j].title, sizeof g[j].title, "%s", atab_known[q].title);
                if (g[j].icon < 0) g[j].icon = atab_known[q].icon;
            }
    for (int a = 1; a < ng; a++)                         // by title, then id: the same order every time
        for (int b = a; b > 0; b--) {
            int c = strcasecmp(g[b - 1].title, g[b].title);
            if (c < 0 || (c == 0 && strcmp(g[b - 1].id, g[b].id) <= 0)) break;
            struct grp x = g[b]; g[b] = g[b - 1]; g[b - 1] = x;
        }
    // Each app tab takes one icon slot. Only the active tab uses label space.
    int fit = ng <= ATAB_MAX ? ng : ATAB_MAX - 1;
    for (int j = 0; j < fit; j++) {
        atab_t *t = &atabs[natabs++];
        snprintf(t->id, sizeof t->id, "%s", g[j].id);
        snprintf(t->title, sizeof t->title, "%s", g[j].title);
        t->icon = g[j].icon;
        t->n = g[j].n;
        memcpy(t->app, g[j].app, sizeof t->app);
    }
    if (fit < ng) {
        atab_t *t = &atabs[natabs++];
        memset(t, 0, sizeof *t);
        snprintf(t->id, sizeof t->id, "more");
        snprintf(t->title, sizeof t->title, "More");
        t->icon = UI_ICON_MORE;
        for (int j = fit; j < ng; j++)
            for (int q = 0; q < g[j].n && t->n < ATAB_APPS; q++) t->app[t->n++] = g[j].app[q];
    }
    if (ui_log_hook && (natabs || natab_hidden)) {       // what the console made of the manifests (no screen needed to check)
        char l[256];
        int n = snprintf(l, sizeof l, "dashboard: app tabs:");
        for (int k = 0; k < natabs && n < (int)sizeof l; k++) n += snprintf(l + n, sizeof l - (size_t)n, " %s (%d)", atabs[k].title, atabs[k].n);
        if (n < (int)sizeof l) snprintf(l + n, sizeof l - (size_t)n, ", %d off Apps", natab_hidden);
        ui_log_hook(l);
    }
    if (cur >= 0) {                                      // where the tab on screen went (gone: Home)
        int to = -1;
        for (int k = 0; k < natabs; k++) if (!strcmp(atabs[k].id, was)) to = k;
        if (to >= 0) screen = SCR_ATAB0 + to;
        else { screen = SCR_HOME; npages = 0; trans_t0 = now_ms; focus = ID_TAB(SCR_HOME); }
    }
}
static int has_tag(const char *tags, const char *t);
static int emulated(const struct pin_app_info *g) { return has_tag(gtags[g - games], "emulated"); }   // a system's game (ROM)
static int cart(const struct pin_app_info *g) { return g->format[0] != 0; }   // needs an engine, any format (the Carts tab)
static int find_system(const char *format)
{
    for (int i = 0; i < nsys; i++) if (!strcmp(systems[i].format, format)) return i;
    return -1;
}
// tag t is in the comma-separated list
static int has_tag(const char *tags, const char *t)
{
    size_t n = strlen(t);
    for (const char *p = tags; p && *p; ) {
        const char *e = strchr(p, ',');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && !strncmp(p, t, n)) return 1;
        p = e ? e + 1 : 0;
    }
    return 0;
}
static uint32_t games_gen_seen = 0xFFFFFFFFu;
static struct pin_shell_card_info sinfo;
static int card_state(void) { return sinfo.state; }
static struct pin_suspended susp;
// Every suspended game (ui_susp_calls->list). The kernel reads the card for
// it (13 ms on a Pi 400: with the frame's own work, a missed refresh), and
// the cloud's conflicts (cloud_frame) read it too (21 ms). Read once a
// second and every two they cost about one and a half frames a second: every
// screen showed 58 fps. So both are read when something that can change them
// happened (scan_due), and otherwise now and then while nothing is pressed.
#define SCAN_IDLE_MS  30000              // nothing happened: this often (each read is a dropped frame or two)
#define SCAN_QUIET_MS 1500               // ... and not while the player moves around
#define SCAN_LATEST_MS 60000             // ... but never later than this
static int scan_due = 3;                 // bit 0 the suspended games, bit 1 the conflicts, bit 2 tell the cloud to look for a new suspend
static long press_ms = -100000;          // the last frame with something pressed or held
static int scan_now(long last, int bit, int force)
{
    if (force || (scan_due & bit)) return 1;
    long age = now_ms - last;
    if (age < SCAN_IDLE_MS) return 0;
    return now_ms - press_ms >= SCAN_QUIET_MS || age >= SCAN_LATEST_MS;
}
const ui_susp_calls_t *ui_susp_calls;
static ui_susp_t susl[16];
static int nsusl;
static long susl_t = -100000;
static unsigned susp_revision;  // invalidate the Suspended filter on completed reads
static int have_susl(void) { return ui_susp_calls && ui_susp_calls->list; }
// On a worker (a kernel worker request) when the shell can: the card walk is
// then never in a frame; the list read before stays until the new one is in.
// force (a resume, a delete: the answer is needed now) reads it here.
#ifdef PIN_SHELL_HAS_WORK2
static struct { struct pin_shell_work w; int live, n, stale; ui_susp_t out[16]; } susj;
static int susj_off;                     // the kernel has no such request after all
static void susj_run(void *a) { (void)a; susj.n = ui_susp_calls->list_worker(susj.out, 16); }
static void susj_poll(void)
{
    if (!susj.live || !pin_shell_work_done(&susj.w)) return;
    susj.live = 0;
    if (susj.stale) { susj.stale = 0; return; }   // read here meanwhile (force): that one is newer
    if (susj.n == UI_E_NOWORKER) { susj_off = 1; scan_due |= 1; return; }
    int n = susj.n;
    nsusl = n < 0 ? 0 : n > 16 ? 16 : n;
    memcpy(susl, susj.out, sizeof susl[0] * (size_t)nsusl);
    susp_revision++;
}
#endif
static void susl_refresh(int force)
{
    if (!have_susl()) { nsusl = 0; return; }
#ifdef PIN_SHELL_HAS_WORK2
    susj_poll();
#endif
    if (!scan_now(susl_t, 1, force)) return;
#ifdef PIN_SHELL_HAS_WORK2
    if (!force && ui_susp_calls->list_worker && !susj_off) {
        if (susj.live) return;           // one at a time: asked again once it is in
        scan_due &= ~1;
        susl_t = now_ms;
        susj.live = 1; susj.stale = 0;
        susj.w.fn = susj_run; susj.w.arg = 0;
        pin_shell_work_submit2(&susj.w, PIN_SHELL_WORK_VISIBLE | PIN_SHELL_WORK_F_IO);
        return;
    }
    if (susj.live) susj.stale = 1;       // (force: the worker's answer is older than this one)
#endif
    scan_due &= ~1;
    susl_t = now_ms;
    uint64_t pt = pf_now();
    int n = ui_susp_calls->list(susl, 16);
    pf_add(PF_SUSP, pt);
    susp_revision++;
    nsusl = n < 0 ? 0 : n > 16 ? 16 : n;
}
// The suspended entry of a game, NULL = not suspended. Without the list:
// pin_shell_suspended()'s one game (where it is unknown: in_ram -1).
static const ui_susp_t *susp_of(const char *id)
{
    static ui_susp_t one;
    if (!id || !id[0]) return 0;
    if (have_susl()) {
        for (int i = 0; i < nsusl; i++) if (!strcmp(susl[i].id, id)) return &susl[i];
        return 0;
    }
    if (!susp.present || strcmp(susp.id, id)) return 0;
    memset(&one, 0, sizeof one);
    snprintf(one.id, sizeof one.id, "%s", susp.id);
    one.in_ram = -1;
    return &one;
}
// The game held in RAM, if any.
static const ui_susp_t *susp_ram(void)
{
    for (int i = 0; i < nsusl; i++) if (susl[i].in_ram) return &susl[i];
    return 0;
}
// The one Home's hero shows when no tile is focused: the game in RAM, else
// the newest on the card.
static const char *susp_first(void)
{
    if (!have_susl()) return susp.present ? susp.id : 0;
    const ui_susp_t *b = susp_ram();
    if (!b) for (int i = 0; i < nsusl; i++) if (!b || susl[i].created_us > b->created_us) b = &susl[i];
    return b ? b->id : 0;
}
// Cloud suspends (ui_cloud, libpinshell): conflicts the player settles,
// read every 2 s (they live on the card), and the op we started.
const ui_cloud_t *ui_cloud;
static ui_cloud_conflict_t cfl[8];
static int ncfl;
static long cfl_t = -100000;
static char cfl_asked[8][72];               // prompted once this session (the hero keeps offering it)
static int ncfl_asked;
static ui_cloud_conflict_t cf_cur;          // DLG_CLOUD: the one on screen
static char cl_wait[72];                    // our resolve in progress (its game)
static int cl_keep;
static const ui_cloud_conflict_t *conflict_of(const char *id)
{
    for (int i = 0; id && i < ncfl; i++) if (!strcmp(cfl[i].id, id)) return &cfl[i];
    return 0;
}
static char saves_ok_id[72];                // "Resume anyway" chosen for this game: no question this time
// "Continue from the cloud": the last list (ui_cloud->list, read every 2 s),
// asked again from the network every 5 min on Home; the one we're getting.
static ui_cloud_entry_t ccl[16];
static int nccl;
static long ccl_t = -100000, ccl_net_t = -1000000;
static char cc_id[72];                      // continuing this game from the cloud
static int cc_phase;                        // 1 waiting for the cloud, 2 start, 3 saves then download, 4 got it
static char cname_buf[64];                  // Settings > System: this console's name (being typed)
static int game_index(const char *id);
// The cloud suspend Home offers for a game: another console's, not
// continued since, not on this card yet, and resumable here.
static const ui_cloud_entry_t *cloud_of(const char *id)
{
    for (int i = 0; id && id[0] && i < nccl; i++) {
        const ui_cloud_entry_t *e = &ccl[i];
        if (!strcmp(e->id, id) && !e->from_here && !e->claimed && !e->synced && e->same_kernel != 0) return e;
    }
    return 0;
}

static uint32_t st_gen_seen = 0xFFFFFFFFu;
static int st_prev = -1;
static int my_job;               // 1 format, 2 adopt, 3 inbox install (we started it)

static void refresh_system_cache(void)
{
    int nf = pin_shell_format_count(), ns = pin_shell_system_count();
    struct pin_format_info *next_formats = nf > 0 ? calloc((size_t)nf, sizeof *next_formats) : 0;
    struct pin_system_info *next_systems = ns > 0 ? calloc((size_t)ns, sizeof *next_systems) : 0;
    int *next_slots = ns > 0 ? calloc((size_t)ns, sizeof *next_slots) : 0;
    int formats_read = 0, systems_read = 0;
    for (int i = 0; next_formats && i < nf; i++)
        if (!pin_shell_format_get(i, &next_formats[formats_read])) formats_read++;
    if (next_systems && next_slots) {
        for (int i = 0; i < ns; i++)
            if (!pin_shell_system_get(i, &next_systems[systems_read])) next_slots[systems_read++] = i;
    } else {
        free(next_systems); free(next_slots);
        next_systems = 0; next_slots = 0;
    }
    free(fmts); free(systems); free(system_slots);
    fmts = next_formats; nfmts = formats_read;
    systems = next_systems; system_slots = next_slots; nsys = systems_read;
}

#define MAXBRAPP 16
static char brapp_id[MAXBRAPP][65];      // installed bridge packages and their app index (refresh_games)
static int brapp[MAXBRAPP], nbrapp;
static void tc_drop_prefix(char p);
static int recent_compare(const void *aa,const void *bb)
{
    int a=*(const int *)aa,b=*(const int *)bb;
    return games[a].last_played>games[b].last_played ? -1 :
           games[a].last_played<games[b].last_played ? 1 : (a>b)-(a<b);
}
// ---- library boot cache (lazy loading)
// With a lazy shell (pin_shell_lazy_apps) the installed list is read on a
// worker after boot, about a second on a full card. Until it is in, Home
// shows the list as it was last time, from a small cache file in the
// dashboard's save folder (read and written by worker jobs). Cached entries
// have no app index (-1): their art waits for the real list, which replaces
// them as soon as it is complete.
#ifdef PIN_SHELL_HAS_WORK2
#define LIB_CACHE "library.cache"
#define LIB_MAGIC 0x3142494Cu            // "LIB1"
struct lib_rec { struct pin_app_info a; char tags[160]; };
struct lib_hdr { uint32_t magic, rec_size, n, sum; };
static struct { struct pin_shell_work w; int state; char *data; size_t len; } lib_load;   // 0 not tried, 1 reading, 2 shown, 3 over
static struct { struct pin_shell_work w; int busy; char *data; size_t len; uint32_t sum; } lib_save;
static int lib_from_cache;
static uint32_t lib_sum(const void *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
    return h;
}
static void lib_load_run(void *arg) { (void)arg; lib_load.data = pin_shell_file_read(PIN_ROOT_SAVE, LIB_CACHE, &lib_load.len); }
static void lib_save_run(void *arg) { (void)arg; pin_shell_file_write(PIN_ROOT_SAVE, LIB_CACHE, lib_save.data, lib_save.len); }
static const struct lib_rec *lib_recs(int *n)
{
    const struct lib_hdr *h = (const void *)lib_load.data;
    *n = 0;
    if (!h || lib_load.len < sizeof *h || h->magic != LIB_MAGIC || h->rec_size != sizeof(struct lib_rec)) return 0;
    if (lib_load.len != sizeof *h + (size_t)h->n * sizeof(struct lib_rec)) return 0;
    if (lib_sum(h + 1, (size_t)h->n * sizeof(struct lib_rec)) != h->sum) return 0;
    *n = (int)h->n;
    return (const struct lib_rec *)(h + 1);
}
// Write the list just read when it differs from the file (on a worker; one at a time).
static void lib_cache_save(int n)
{
    if (lib_save.busy && !pin_shell_work_done(&lib_save.w)) return;
    if (lib_save.busy) { free(lib_save.data); lib_save.data = 0; lib_save.busy = 0; }
    size_t len = sizeof(struct lib_hdr) + (size_t)n * sizeof(struct lib_rec);
    char *b = calloc(1, len);
    if (!b) return;
    struct lib_rec *r = (struct lib_rec *)(b + sizeof(struct lib_hdr));
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (pin_shell_app_get(i, &r[k].a)) continue;
        char t[12][33];
        int nt = pin_shell_app_tags(i, t, 12);
        for (int j = 0; j < nt && j < 12; j++) {
            if (j) strncat(r[k].tags, ",", sizeof r[k].tags - strlen(r[k].tags) - 1);
            strncat(r[k].tags, t[j], sizeof r[k].tags - strlen(r[k].tags) - 1);
        }
        k++;
    }
    len = sizeof(struct lib_hdr) + (size_t)k * sizeof(struct lib_rec);
    struct lib_hdr *h = (struct lib_hdr *)b;
    h->magic = LIB_MAGIC; h->rec_size = sizeof(struct lib_rec); h->n = (uint32_t)k;
    h->sum = lib_sum(r, (size_t)k * sizeof(struct lib_rec));
    if (h->sum == lib_save.sum) { free(b); return; }
    lib_save.sum = h->sum;
    lib_save.data = b; lib_save.len = len; lib_save.busy = 1;
    lib_save.w.fn = lib_save_run; lib_save.w.arg = 0;
    pin_shell_work_submit2(&lib_save.w, PIN_SHELL_WORK_IDLE | PIN_SHELL_WORK_F_IO);
}
#endif
static int lib_cached_get(int i, struct pin_app_info *a);
static int lib_cached_tags(int i, char (*t)[33], int max);
static void refresh_games(void)
{
    int cached = 0;
#ifdef PIN_SHELL_HAS_WORK2
    uint32_t g = pin_shell_apps_generation();               // (starts the read-ahead)
    if (lib_load.state == 0) {
        lib_load.state = 3;
        if (pin_shell_apps_loading()) {                     // the real list is on its way: the cached one meanwhile
            lib_load.state = 1;
            lib_load.w.fn = lib_load_run; lib_load.w.arg = 0;
            pin_shell_work_submit2(&lib_load.w, PIN_SHELL_WORK_VISIBLE | PIN_SHELL_WORK_F_IO);
        }
    }
    if (lib_load.state == 1 || lib_load.state == 2) {
        if (!pin_shell_apps_loading()) {                    // the real one is in
            lib_load.state = 3; lib_from_cache = 0;
            if (lib_load.w.done) { free(lib_load.data); lib_load.data = 0; }
            games_gen_seen = 0xFFFFFFFFu;
        } else if (lib_load.state == 1 && pin_shell_work_done(&lib_load.w)) {
            lib_load.state = 2;
            cached = 1;
        } else return;
    }
#else
    uint32_t g = pin_shell_apps_generation();
#endif
    if (!cached && g == games_gen_seen) return;
    int n = cached ? 0 : pin_shell_app_count();
#ifdef PIN_SHELL_HAS_WORK2
    if (cached) { lib_recs(&n); if (!n) return; lib_from_cache = 1; }
#endif
    if (n < 0 || !catalog_resize(n)) return;
    if (!cached) games_gen_seen = g;
    ngames = nengines = napps = ninst = nbrapp = 0;
    for (int i = 0; i < n; i++) {
        struct pin_app_info *a = &games[ngames];
        if (cached ? lib_cached_get(i, a) : pin_shell_app_get(i, a)) continue;
        if (strcmp(a->type, "shell")) {
            snprintf(inst[ninst].id, sizeof inst[0].id, "%s", a->id);
            snprintf(inst[ninst].title, sizeof inst[0].title, "%s", a->title);
            snprintf(inst[ninst].type, sizeof inst[0].type, "%s", a->type);
            snprintf(inst[ninst].category, sizeof inst[0].category, "%s", a->category);
            inst[ninst].last_played = a->last_played;
            inst[ninst].app = i;
            inst[ninst++].size = a->size_bytes;
        }
        if (!strcmp(a->type, "app")) {
            apps[napps] = *a; aapp[napps++] = i;
            continue;
        }
        if (!strcmp(a->type, "bridge")) {                // not a game or an app: its own art is asked for by app index
            if (nbrapp < MAXBRAPP) { snprintf(brapp_id[nbrapp], 65, "%s", a->id); brapp[nbrapp++] = i; }
            continue;
        }
        if (!strcmp(a->type, "engine")) {
            snprintf(eng_id[nengines], 65, "%s", a->id); eng_ver[nengines++] = a->version;
            continue;
        }
        if (strcmp(a->type, "game")) continue;           // shells
        if (a->format[0] && !a->engine_name[0]) continue; // no engine for its format: not a game here (6d)
        char t[12][33];
        int nt = cached ? lib_cached_tags(i, t, 12) : pin_shell_app_tags(i, t, 12);
        gtags[ngames][0] = 0;
        for (int k = 0; k < nt && k < 12; k++) {
            if (k) strncat(gtags[ngames], ",", sizeof gtags[0] - strlen(gtags[ngames]) - 1);
            strncat(gtags[ngames], t[k], sizeof gtags[0] - strlen(gtags[ngames]) - 1);
        }
        gapp[ngames] = i;
        ngames++;
    }
    if (cached) {                                           // no app index yet: art and actions wait for the real list
        for (int i = 0; i < ngames; i++) gapp[i] = -1;
        for (int i = 0; i < napps; i++) aapp[i] = -1;
        for (int i = 0; i < ninst; i++) inst[i].app = -1;
        nbrapp = 0;
    } else {
        refresh_system_cache();
#ifdef PIN_SHELL_HAS_WORK2
        if (!pin_shell_apps_loading()) lib_cache_save(n);
#endif
    }

    atabs_rebuild();
    tc_drop_prefix('f');
    nrecent = 0;
    for (int i = 0; i < ngames; i++) if (games[i].last_played > 0) recent[nrecent++] = i;
    if (nrecent>1) qsort(recent,(size_t)nrecent,sizeof *recent,recent_compare);
}

static int lib_cached_get(int i, struct pin_app_info *a)
{
#ifdef PIN_SHELL_HAS_WORK2
    int n;
    const struct lib_rec *r = lib_recs(&n);
    if (r && i >= 0 && i < n) { *a = r[i].a; return 0; }
#endif
    (void)i; (void)a;
    return -1;
}
// The cached tags back in the shell's shape (comma-separated in the file).
static int lib_cached_tags(int i, char (*t)[33], int max)
{
#ifdef PIN_SHELL_HAS_WORK2
    int n, k = 0;
    const struct lib_rec *r = lib_recs(&n);
    if (!r || i < 0 || i >= n) return 0;
    const char *s = r[i].tags;
    while (*s && k < max) {
        const char *e = strchr(s, ',');
        size_t l = e ? (size_t)(e - s) : strlen(s);
        snprintf(t[k++], 33, "%.*s", (int)l, s);
        s += l + (e ? 1 : 0);
    }
    return k;
#else
    (void)i; (void)t; (void)max;
    return 0;
#endif
}

static int game_index(const char *id)
{
    if (!id) return -1;
    for (int i = 0; i < ngames; i++) if (!strcmp(games[i].id, id)) return i;
    return -1;
}

// ------------------------------------------------------------------ texture cache
// Every image becomes one GPU texture, made once (resampled to a power of
// two, rounded corners baked in, mipmapped) and kept until it is the least
// recently used of TCN. "Missing" results are cached too, for a while.
typedef struct { char key[112]; utex t, halo; float halo_x, halo_y, aspect; size_t bytes; long used; long miss_until; long made; } tce_t;   // made: when it arrived (fade-in)
#define TCN 256
static tce_t tc[TCN];
static int uploads_left;

static tce_t *tc_slot(const char *key)
{
    for (int i = 0; i < TCN; i++)
        if ((tc[i].t.id || tc[i].miss_until > now_ms) && !strcmp(tc[i].key, key)) { tc[i].used = frame_no; return &tc[i]; }
    return 0;
}

// Budget the complete mip chain conservatively (including per-level padding).
// Entry count alone permits dozens of full-size cards to exhaust the GPU pool.
#define TC_BYTES (64u * 1024u * 1024u)
static size_t tc_bytes_limit = TC_BYTES;
static size_t tc_image_bytes(int w, int h, int max_side)
{
    int tw = 1, th = 1;
    while (tw < w && tw < max_side) tw *= 2;
    while (th < h && th < max_side) th *= 2;
    size_t bytes = 0;
    for (;;) {
        bytes += ((size_t)tw * th * 4 + 4095) & ~(size_t)4095;
        if (tw == 1 && th == 1) return bytes;
        if (tw > 1) tw /= 2;
        if (th > 1) th /= 2;
    }
}
static void tc_free(tce_t *e)
{
    ugfx_tex_free(&e->t); ugfx_tex_free(&e->halo);
    e->bytes = 0; e->miss_until = 0;
}
static tce_t *tc_oldest(void)
{
    tce_t *oldest = 0;
    for (int i = 0; i < TCN; i++)
        if ((tc[i].t.id || tc[i].miss_until > now_ms) && tc[i].used < frame_no && (!oldest || tc[i].used < oldest->used)) oldest = &tc[i];
    return oldest;
}
static int tc_reserve(size_t need)
{
    size_t used = 0;
    for (int i = 0; i < TCN; i++) used += tc[i].bytes;
    if (need > tc_bytes_limit) return 0;
    while (used > tc_bytes_limit - need) {
        tce_t *e = tc_oldest();
        if (!e) return 0; // Do not invalidate textures already drawn this frame.
        used -= e->bytes; tc_free(e);
    }
    return 1;
}
static tce_t *tc_take(void)
{
    for (int i = 0; i < TCN; i++) if (!tc[i].t.id && tc[i].miss_until <= now_ms) return &tc[i];
    tce_t *lru = tc_oldest();
    if (lru) tc_free(lru);
    return lru;
}

static void tc_miss(const char *key, long ms)
{
    tce_t *e = tc_take();
    if (!e) return;
    snprintf(e->key, sizeof e->key, "%s", key);
    e->miss_until = now_ms + ms;
    e->used = frame_no;
}

static tce_t *tc_add(const char *key, struct pin_image img, float round_frac, int max_side, size_t extra)
{
    if (!img.pixels || img.w <= 0 || img.h <= 0) return 0;
    size_t bytes = tc_image_bytes(img.w, img.h, max_side) + extra;
    if (!tc_reserve(bytes)) return 0;
    tce_t *e = tc_take();
    if (!e) return 0;
    if (ugfx_tex_argb(&e->t, img.pixels, img.w, img.h, img.w, round_frac * img.w, max_side)) return 0;
    snprintf(e->key, sizeof e->key, "%s", key);
    e->bytes = bytes;
    e->aspect = (float)img.w / (float)img.h;
    e->used = frame_no;
    e->miss_until = 0;
    e->made = now_ms;
    return e;
}

static void tc_drop_prefix(char p)
{
    for (int i = 0; i < TCN; i++)
        if (tc[i].key[0] == p) tc_free(&tc[i]);
}

// An independent, bounded CPU cache contains already resized RGBA tiles, so
// a GPU eviction never means decoding and resampling the original again.
#define THUMB_N 384
#define THUMB_BYTES (96u * 1024u * 1024u)
typedef struct { char key[112]; uint32_t *px; int tw,th,w,h; long used; } thumb_t;
static thumb_t thumbs[THUMB_N];
static size_t thumb_bytes;
static size_t thumb_bytes_limit = THUMB_BYTES;
static thumb_t *thumb_find(const char *key)
{
    for (int i=0;i<THUMB_N;i++) if (thumbs[i].px && !strcmp(thumbs[i].key,key)) {
        thumbs[i].used=frame_no; return &thumbs[i];
    }
    return 0;
}
static void thumb_free(thumb_t *a)
{
    if (a->px) { thumb_bytes-=(size_t)a->tw*a->th*4; free(a->px); }
    memset(a,0,sizeof *a);
}
static thumb_t *thumb_oldest(void)
{
    thumb_t *old=0;
    for (int i=0;i<THUMB_N;i++) if (thumbs[i].px && (!old || thumbs[i].used<old->used)) old=&thumbs[i];
    return old;
}
static thumb_t *thumb_prepare(const char *key, struct pin_image im, float round, int max_side)
{
    int tw,th;
    uint32_t *px=ugfx_prepare_thumb(im.pixels,im.w,im.h,im.w,round*im.w,max_side,&tw,&th);
    if (!px) return 0;
    size_t bytes=(size_t)tw*th*4;
    if (bytes>thumb_bytes_limit) { free(px); return 0; }
    while (thumb_bytes>thumb_bytes_limit-bytes) { thumb_t *old=thumb_oldest(); if (!old) break; thumb_free(old); }
    thumb_t *a=0;
    for (int i=0;i<THUMB_N;i++) if (!thumbs[i].px) { a=&thumbs[i]; break; }
    if (!a) { a=thumb_oldest(); thumb_free(a); }
    snprintf(a->key,sizeof a->key,"%s",key);
    a->px=px; a->tw=tw; a->th=th; a->w=im.w; a->h=im.h; a->used=frame_no; thumb_bytes+=bytes;
    return a;
}
static tce_t *tc_add_thumb(const char *key, thumb_t *p)
{
    // A host GPU may reserve a full mip chain even for level-zero-only
    // textures (the Pi 400's does), so account for the allocation rather than just the uploaded pixels.
    size_t bytes=tc_image_bytes(p->tw,p->th,512);
    if (!tc_reserve(bytes)) return 0;
    tce_t *e=tc_take(); if (!e) return 0;
    if (ugfx_tex_prepared(&e->t,p->px,p->tw,p->th,p->w,p->h,0)) return 0;
    snprintf(e->key,sizeof e->key,"%s",key);
    e->bytes=bytes; e->aspect=(float)p->w/p->h; e->used=frame_no; e->miss_until=0; e->made=now_ms;
    return e;
}
// Game art (PLATFORM_PLAN 4a). Corner radius baked in as a fraction of the
// width (DS: card radius-lg at ~384px, cover radius-lg at ~260px, icon
// radius-md at 72px), and the largest texture side.
static const struct { float round; int max_side; } art_spec[PIN_ART_KINDS] = {
    { (float)TK_RADIUS_MD / 72, 512 },    // icon 512x512
    { 0, 2048 },                          // hero 1920x620
    { 0, 1024 },                          // logo <= 1280x400, alpha
    { (float)TK_RADIUS_LG / 384, 512 },  // card 1280x720
    { (float)TK_RADIUS_LG / 260, 512 },  // cover 600x900
};

static void art_key(char key[112], char src, const char *id, int gi, int kind)
{
    uint64_t rev=src=='g' ? pin_shell_app_art_revision(gapp[gi],kind) :
                 src=='a' ? pin_shell_app_art_revision(aapp[gi],kind) : 0;
    snprintf(key,112,"%c%d:%s:%08lx%08lx",src,kind,id,
             (unsigned long)(rev>>32),(unsigned long)(rev&0xffffffffu));
}
// No pixels yet: retry soon when libpinshell is still decoding art on its
// worker (pin_shell_art_pending), else after `ms`.
static int art_waiting(void)
{
#ifdef PIN_SHELL_HAS_WORK
    return pin_shell_art_waiting();
#else
    return 0;
#endif
}
static long art_retry(long ms)
{
#ifdef PIN_SHELL_HAS_WORK
    if (pin_shell_art_pending()) return 60;
#endif
    return ms;
}
static const tce_t *art_get(char src, const char *id, int gi, int kind)
{
    if ((src == 'g' && gapp[gi] < 0) || (src == 'a' && aapp[gi] < 0)) return 0;   // the cached list (boot): art comes with the real one
    char key[112]; art_key(key,src,id,gi,kind);
    const tce_t *e = tc_slot(key);
    if (e) return e->t.id ? e : 0;
    if (uploads_left <= 0) return 0;
    uploads_left--;
    int tile_art = kind==PIN_ART_COVER || kind==PIN_ART_CARD;
    thumb_t *prepared=tile_art ? thumb_find(key) : 0;
    if (prepared) { tce_t *t=tc_add_thumb(key,prepared); if (t) t->made=0; return t; }   // seen before: no fade
    struct pin_image im = src == 'g' ? pf_app_art(gapp[gi], kind) :          // app index, not games[] index
                          src == 'a' ? pf_app_art(aapp[gi], kind) : pf_store_art(id, kind);
    if (!im.pixels) { tc_miss(key, src == 'g' ? art_retry(5000) : 500); return 0; }
    if (tile_art) {
        prepared=thumb_prepare(key,im,art_spec[kind].round,art_spec[kind].max_side);
        return prepared ? tc_add_thumb(key,prepared) : 0;
    }
    return tc_add(key, im, art_spec[kind].round, art_spec[kind].max_side, 0);
}
static const tce_t *game_art(int gi, int kind) { return gi >= 0 && gi < ngames ? art_get('g', games[gi].id, gi, kind) : 0; }
// A bridge package's own icon (media/icon.png): from the card when it is
// installed, else (or when it has none there) the store's picture of it.
static const tce_t *bridge_icon(const char *pkg)
{
    int bi = -1;
    for (int k = 0; k < nbrapp; k++) if (!strcmp(brapp_id[k], pkg)) bi = k;
    if (bi >= 0) {
        uint64_t rev = pin_shell_app_art_revision(brapp[bi], PIN_ART_ICON);
        char key[112];
        snprintf(key, sizeof key, "b%d:%s:%08lx%08lx", PIN_ART_ICON, pkg, (unsigned long)(rev >> 32), (unsigned long)(rev & 0xffffffffu));
        const tce_t *e = tc_slot(key);
        if (e && e->t.id) return e;
        if (!e) {
            if (uploads_left <= 0) return 0;
            uploads_left--;
            struct pin_image im = pf_app_art(brapp[bi], PIN_ART_ICON);
            if (im.pixels) return tc_add(key, im, art_spec[PIN_ART_ICON].round, art_spec[PIN_ART_ICON].max_side, 0);
            tc_miss(key, art_retry(5000));
        }
    }
    return art_get('s', pkg, -1, PIN_ART_ICON);
}
static const tce_t *any_art(const char *id, int kind)
{
    int gi = game_index(id);
    const tce_t *e = gi >= 0 ? game_art(gi, kind) : 0;
    if (!e && gi < 0)
        for (int k = 0; k < napps; k++) if (!strcmp(apps[k].id, id)) { return art_get('a', id, k, kind); }
    return e || gi >= 0 ? e : art_get('s', id, -1, kind);
}

static int prefetch_idx=-1, prefetch_kind;
static float prefetch_dist;
static void prefetch_consider(int gi, int kind, float dist, float range)
{
    if (gi<0 || gi>=ngames || dist<0 || dist>range || (prefetch_idx>=0 && dist>=prefetch_dist)) return;
    char key[112]; art_key(key,'g',games[gi].id,gi,kind);
    if (tc_slot(key)) return;
    prefetch_idx=gi; prefetch_kind=kind; prefetch_dist=dist;
}
static void prefetch_run(void)
{
    // Cooperatively stream one low-priority tile after the visible frame
    // was submitted, only when visible artwork needed no upload this frame.
    if (prefetch_idx>=0 && uploads_left==2) (void)game_art(prefetch_idx,prefetch_kind);
}
// The app index (pin_shell_app_get) of the engine that runs `format` (its default), else -1.
static int fmt_engine_app(const char *format)
{
    for (int i = 0; i < nfmts; i++) {
        const struct pin_format_info *f = &fmts[i];
        if (strcmp(f->format, format) || f->default_engine < 0 || f->default_engine >= f->n_engines) continue;
        for (int k = 0; k < ninst; k++) if (!strcmp(inst[k].id, f->engines[f->default_engine].id)) return inst[k].app;
    }
    return -1;
}
static const tce_t *engine_art(const char *format, const char *engine, int kind)
{
    int def = fmt_engine_app(format), ai = def;
    if (engine && engine[0])
        for (int i = 0; i < ninst; i++) if (!strcmp(engine, inst[i].id)) { ai = inst[i].app; break; }
    char key[96];
    // The app slot only identifies a provider within one registry generation.
    snprintf(key, sizeof key, "f%d:%s:%d:%x", kind, format, ai, games_gen_seen);
    const tce_t *e = tc_slot(key);
    if (e) return e->t.id ? e : 0;
    if (uploads_left <= 0) return 0;
    uploads_left--;
    int si = find_system(format);
    struct pin_image im = { 0, 0, 0 };
    if (ai >= 0 && ai != def) {
        im = pin_shell_provider_art(format, engine, kind);
        if (!im.pixels && !art_waiting()) im = pf_app_art(ai, kind);
    }
    // A queued decode is not missing art. Never cache another provider's
    // logo while the selected one is still being decoded.
    if (!im.pixels && (ai == def || !art_waiting())) {
        if (si >= 0) im = pf_sys_art(system_slots[si], kind);
        if (!im.pixels && def >= 0 && (si < 0 || !art_waiting())) im = pf_app_art(def, kind);
    }
    if (!im.pixels) { tc_miss(key, art_retry(5000)); return 0; }
    int hw = 0, hh = 0;
    uint32_t *mask = kind == PIN_ART_LOGO ? ui_wordmark_halo(im.pixels, im.w, im.h, &hw, &hh) : 0;
    size_t extra = mask ? tc_image_bytes(hw, hh, 512) : 0;
    tce_t *added = tc_add(key, im, art_spec[kind].round, art_spec[kind].max_side, extra);
    if (added && mask) {
        ugfx_tex_argb(&added->halo, mask, hw, hh, hw, 0, 512);
        added->halo_x = 8.0f / (hw - 16);
        added->halo_y = 8.0f / (hh - 16);
    }
    free(mask);
    return added;
}

// A cached Gaussian blur of the alpha silhouette behind the intact
// wordmark. Theme changes only change its tint; no texture rebuild is needed.
static const tce_t *fmt_art(const char *format, int kind)
{
    return engine_art(format, 0, kind);
}

static void system_wordmark_halo(const tce_t *logo, float x, float y, float w, float h, ucol shadow)
{
    float px = w * logo->halo_x, py = h * logo->halo_y;
    ugfx_image(&logo->halo, x - px, y - py, w + 2 * px, h + 2 * py, ucol_a(shadow, 0.8f));
    ugfx_image(&logo->t, x, y, w, h, TK_WHITE);
}
static void system_wordmark(const tce_t *logo, float x, float y, float w, float h)
{
    system_wordmark_halo(logo, x, y, w, h, th_light ? 0xFF000000u : 0xFFFFFFFFu);
}

static const tce_t *store_img(const char *kind, const char *id, struct pin_image img, float round_frac, int max_side)
{
    char key[80];
    snprintf(key, sizeof key, "s%s:%s", kind, id);
    const tce_t *e = tc_slot(key);
    if (e || uploads_left <= 0) return e && e->t.id ? e : 0;
    uploads_left--;
    return tc_add(key, img, round_frac, max_side, 0);
}
// The same, cropped to `aspect` (w/h) first, so a picture of any shape fills a
// slot of that shape (screenshot thumbnails), anchored top-right like hero art
// (SDK hero art guide: wider loses its left side, taller its bottom; never
// stretched), and the corners are baked on what is shown. The crop is a view
// of the pixels (a stride), no copy.
static const tce_t *store_img_fill(const char *kind, const char *id, struct pin_image img, float aspect, float round_frac, int max_side)
{
    char key[80];
    snprintf(key, sizeof key, "s%s:%s", kind, id);
    const tce_t *e = tc_slot(key);
    if (e || uploads_left <= 0) return e && e->t.id ? e : 0;
    if (!img.pixels || img.w <= 0 || img.h <= 0) return 0;
    uploads_left--;
    int x0 = 0, w = img.w, h = img.h;
    if ((float)w / h > aspect + 0.01f) { w = (int)(h * aspect + 0.5f); x0 = img.w - w; }   // keep the right
    else if ((float)w / h < aspect - 0.01f) h = (int)(w / aspect + 0.5f);                  // keep the top
    size_t bytes = tc_image_bytes(w, h, max_side);
    if (!tc_reserve(bytes)) return 0;
    tce_t *t = tc_take();
    if (!t) return 0;
    if (ugfx_tex_argb(&t->t, img.pixels + x0, w, h, img.w, round_frac * w, max_side)) return 0;
    snprintf(t->key, sizeof t->key, "%s", key);
    t->bytes = bytes; t->aspect = (float)w / h; t->used = frame_no; t->miss_until = 0; t->made = now_ms;
    return t;
}

// ------------------------------------------------------------------ toasts
// README: slide in from the top right over 240 ms, stay for 4 s.
enum { TO_OK, TO_WARN, TO_INFO };

// ------------------------------------------------------------------ settings kept between starts
// system/config/dashboard.json through the shell's hooks (ui.h); without
// them (kernel built-in, host) the defaults are used and nothing is kept.
int (*ui_store_read)(const char *name, char *buf, int cap);
static int pf_store_read(const char *name, char *buf, int cap) { uint64_t t = pf_now(); int r = ui_store_read(name, buf, cap); pf_add(PF_STORE_IO, t); return r; }
int (*ui_store_write)(const char *name, const char *buf, int len);
int (*ui_saver_cfg_read)(char *buf, int cap);
int (*ui_saver_cfg_write)(const char *buf, int len);
const struct ui_auto_games_api *ui_auto_games;
static int auto_games_on = 1, auto_games_save_error;
static int auto_games_working, auto_games_progress = -1;
static char auto_games_text[96];
static int snd_on = 1, snd_vol = 80;       // UI sounds (Settings > System)
static int cloud_auto = 1;                 // send new suspends to the cloud (Settings > Account)
static int games_covers;                   // shared by every game collection; saved in dashboard.json
static int keep_live = 1;                  // Settings > System: keep games running in the background (on by default, opt-out)
static int cloud_auto_sent;                // cloud_auto handed to ui_cloud->set_auto
static int pref_int(const char *js, const char *key, int def)
{
    char k[40];
    snprintf(k, sizeof k, "\"%s\":", key);
    const char *p = strstr(js, k);
    return p ? atoi(p + strlen(k)) : def;
}
static int pref_flag(const char *js, const char *key, int def)
{
    char k[40]; snprintf(k, sizeof k, "\"%s\"", key);
    const char *p = strstr(js, k);
    if (!p) return def;
    p += strlen(k);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p++ != ':') return def;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (!strncmp(p, "true", 4)) return 1;
    if (!strncmp(p, "false", 5)) return 0;
    char *end; long v = strtol(p, &end, 10);
    return end == p ? def : v != 0;
}

// Developer builds (kernel sysupdate.c): system/config/dev_builds.json
// {"keep": 0|1} is the setting (Settings > Developer, absent = on);
// dev_builds_state.json is what the kernel found at boot: the running OS
// and/or dashboard came from a PC, not the store.
static struct { int os_dev, shell_dev, keep, loaded; long at; char os_name[64], shell_name[64]; } devb;
// "key": "value" -> out (empty if absent). The kernel writes these names as
// semver ("7.0.0", "7.0.0-dev.20261212+948f949"): no escapes to undo.
static void pref_str(const char *js, const char *key, char *out, size_t n)
{
    char k[48];
    out[0] = 0;
    snprintf(k, sizeof k, "\"%s\"", key);
    const char *p = strstr(js, k);
    if (!p) return;
    p += strlen(k);
    while (*p == ' ' || *p == ':') p++;
    if (*p++ != '"') return;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < n) out[i++] = *p++;
    out[i] = 0;
}
static void devb_load(void)
{
    if (devb.loaded && now_ms - devb.at < 2000) return;
    devb.loaded = 1; devb.at = now_ms;
    devb.os_dev = devb.shell_dev = 0; devb.keep = 1;
    devb.os_name[0] = devb.shell_name[0] = 0;
    char js[320];
    int n = ui_store_read ? pf_store_read("dev_builds_state.json", js, (int)sizeof js - 1) : -1;
    if (n > 0) {
        js[n] = 0;
        devb.os_dev = pref_int(js, "os_dev", 0) != 0; devb.shell_dev = pref_int(js, "shell_dev", 0) != 0;
        pref_str(js, "os_name", devb.os_name, sizeof devb.os_name);
        pref_str(js, "shell_name", devb.shell_name, sizeof devb.shell_name);
    }
    n = ui_store_read ? pf_store_read("dev_builds.json", js, (int)sizeof js - 1) : -1;
    if (n > 0) { js[n] = 0; devb.keep = pref_flag(js, "keep", 1); }
}
static int devb_set_keep(int on)
{
    char js[32];
    int n = snprintf(js, sizeof js, "{\"keep\": %d}\n", on ? 1 : 0);
    if (!ui_store_write || ui_store_write("dev_builds.json", js, n) != 0) return -1;
    devb.keep = on;
    return 0;
}
static void prefs_apply(void)
{
    pin_shell_ui_sound_level(snd_on ? snd_vol : 0);
    if (has_service(PIN_DASH_AUTO_UPDATE) && ui_auto_games && ui_auto_games->set_enabled) ui_auto_games->set_enabled(auto_games_on);
}
static int keep_vers;                    // dashboard.json "keep_versions": 0 all (default), 1 the previous one, 2 none
static void prefs_load(void)
{
    char js[512];
    auto_games_on = 1; // new/old/missing preferences all default to enabled
    auto_games_save_error = 0;
    games_covers = 0;
    int n = ui_store_read ? pf_store_read("dashboard.json", js, (int)sizeof js - 1) : -1;
    if (n > 0) {
        js[n] = 0;
        snd_on = pref_int(js, "sounds", snd_on) != 0;
        snd_vol = pref_int(js, "sound_volume", snd_vol);
        keep_vers = pref_int(js, "keep_versions", 0);
        cloud_auto = pref_int(js, "cloud_auto", 1) != 0;
        auto_games_on = pref_flag(js, "auto_update_games", 1);
        games_covers = pref_flag(js, "game_covers", 0);
        keep_live = pref_flag(js, "keep_games_running", 1);
        if (keep_vers < 0 || keep_vers > 2) keep_vers = 0;
        if (snd_vol < 10) snd_vol = 10;
        if (snd_vol > 100) snd_vol = 100;
    }
    prefs_apply();
}
static int prefs_write(void)
{
    if (!ui_store_write) return -1;
    char js[288];
    int n = snprintf(js, sizeof js, "{\"sounds\": %d, \"sound_volume\": %d, \"keep_versions\": %d, \"cloud_auto\": %d, \"auto_update_games\": %d, \"game_covers\": %d, \"keep_games_running\": %d}\n",
                     snd_on, snd_vol, keep_vers, cloud_auto, auto_games_on, games_covers, keep_live);
    return ui_store_write("dashboard.json", js, n);
}
static void prefs_save(void)
{
    prefs_apply();
    cloud_auto_sent = 0;
    (void)prefs_write();
}
static int auto_games_set(int enabled)
{
    int previous = auto_games_on;
    auto_games_on = enabled != 0;
    if (prefs_write() != 0) {
        auto_games_on = previous; // backend never sees an unsaved policy change
        auto_games_save_error = 1;
        return -1;
    }
    auto_games_save_error = 0;
    prefs_apply();
    return 0;
}
static void auto_games_poll(void)
{
    auto_games_working = 0;
    auto_games_progress = -1;
    auto_games_text[0] = 0;
    if (!has_service(PIN_DASH_AUTO_UPDATE) || !ui_auto_games || !ui_auto_games->status) return;
    auto_games_working = ui_auto_games->status(auto_games_text, (int)sizeof auto_games_text, &auto_games_progress) > 0;
    auto_games_text[sizeof auto_games_text - 1] = 0;
    if (auto_games_progress < 0) auto_games_progress = -1;
    else if (auto_games_progress > 1000) auto_games_progress = 1000;
    if (!auto_games_working) auto_games_text[0] = 0;
    else if (!auto_games_text[0]) snprintf(auto_games_text, sizeof auto_games_text, "Updating games");
}

static void snd(int id) { if (has_service(PIN_DASH_UI_SOUND) && snd_on) pin_shell_ui_sound(id); }

// Background (Settings > Theme): plain, a gradient from the accent, or a
// picture saved in system/config. A picture is cropped, scaled, blurred and
// dimmed once, when it is chosen; each frame then draws it as one quad where
// the plain background was.
enum { BG_PLAIN, BG_GRADIENT, BG_PICTURE };
static int bg_kind = BG_PICTURE, bg_dim = 50, bg_blur = 1, text_scale = 100;   // default: the built-in night city
static char bg_name[48] = UI_BG_BUILTIN;
static utex bg_tex;
// The shader overrides the static theme. Its own dimmer leaves the picture
// settings intact, including when changing from one shader to another.
int (*ui_shader_frame)(const char *id, unsigned texture, float *u, float *v, ui_shader_size_t *sz);
static char bg_shader[65], bg_running[65];
static int shader_dim = 40, shader_trial, shader_drawn;
static utex shader_tex;
static float shader_u, shader_v;
static float perf_cpu_ms, perf_frame_ms;  // the dashboard's own frame (ui_frame): CPU work, time between frames
// Its size: the host picks it from the wallpaper's own work against a budget that is a
// share of the dashboard's frame, so the dashboard keeps its frame rate. Settings >
// Theme > "Shader frame rate": every frame (60) or every other frame (30, twice the budget
// on the frames it renders).
#define WALL_BUDGET_MS      5.0f    // of a 16.7 ms frame
#define WALL_BUDGET_BUSY_MS 2.0f    // while the dashboard itself is busy (glass, blur, a heavy page)
#define WALL_MAX_W 1280             // the largest wallpaper picture (or the display, if smaller)
#define WALL_MAX_H 720
static int shader_fps = 60;         // 60 or 30
static ui_shader_size_t shader_sz;
static float shader_ms;             // the wallpaper's own time in the dashboard's frame (recent average)
static long shader_busy_until;      // now_ms until which the budget stays low
static unsigned shader_saved_w;     // the width remembered for bg_running
static long shader_saved_at;
#define WALL_SIZES "wallpaper_sizes.txt"   // "<shader id> <width>" lines: the size each shader settled at
static int theme_save(void);
static void toast(int kind, int icon, const char *title, const char *sub);

static int shader_index(void)
{
    if (bg_shader[0]) for (int i = 0; i < napps; ++i)
        if (!strcmp(bg_shader, apps[i].id) && is_saver(&apps[i]) && !strcmp(apps[i].format, "shadertoy")) return i;
    return -1;
}
static void shader_disarm(void)
{
    if (shader_trial && ui_store_write) ui_store_write("wallpaper_trial", "0", 1);
    shader_trial = 0;
}
static void shader_stop(void)
{
    if (bg_running[0]) {
        ugfx_tex_free(&shader_tex);
        ui_shader_frame(NULL, 0, NULL, NULL, NULL);
        bg_running[0] = 0;
        memset(&shader_sz, 0, sizeof shader_sz);
        shader_ms = 0;
    }
    shader_disarm();
}
static void shader_revert(void)
{
    bg_shader[0] = 0;
    theme_save();
    toast(TO_WARN, UI_ICON_ALERT, "Shader unavailable", "Restored the previous background.");
}
// The width a shader settled at last time (0: none).
static unsigned shader_size_load(const char *id)
{
    char b[1024];
    int n = ui_store_read ? pf_store_read(WALL_SIZES, b, (int)sizeof b - 1) : -1;
    if (n <= 0) return 0;
    b[n] = 0;
    size_t k = strlen(id);
    for (char *l = b; l && *l; l = strchr(l, '\n'), l = l ? l + 1 : 0)
        if (!strncmp(l, id, k) && l[k] == ' ') return (unsigned)strtoul(l + k + 1, 0, 10);
    return 0;
}
static void shader_size_save(const char *id, unsigned w)
{
    if (!ui_store_write || !ui_store_read) return;
    char b[1024], o[1100];
    int n = pf_store_read(WALL_SIZES, b, (int)sizeof b - 1), m = 0, lines = 0;
    b[n > 0 ? n : 0] = 0;
    m = snprintf(o, sizeof o, "%s %u\n", id, w);
    size_t k = strlen(id);
    for (char *l = b; *l && lines < 15; ) {       // the others, newest first; at most 16 shaders
        char *e = strchr(l, '\n');
        size_t len = e ? (size_t)(e - l) : strlen(l);
        if (len && !(len > k && !strncmp(l, id, k) && l[k] == ' ') && m + (int)len + 1 < (int)sizeof o) {
            memcpy(o + m, l, len); m += (int)len; o[m++] = '\n'; lines++;
        }
        if (!e) break;
        l = e + 1;
    }
    ui_store_write(WALL_SIZES, o, m);
}
// The wallpaper's share of this frame: WALL_BUDGET_MS, or WALL_BUDGET_BUSY_MS for a second
// after the dashboard's frames got late: 3 of the last 8 missed their display refresh. A lone
// stall (a rescan in poll) does not count. (Its CPU time is no guide: ui_frame's time includes
// pgl_swap's wait for the display.) Changes are logged.
static float shader_budget(void)
{
    static uint64_t last_t;
    static unsigned late_bits;
    static int was_busy = -1;
    uint64_t t = ui_clock_us ? ui_clock_us() : 0;
    float gap = last_t && t > last_t ? (float)((t - last_t) / 1000.0) : 16.7f;
    last_t = t;
    float per = shader_fps == 30 ? 2.0f : 1.0f;   // at 30 fps a call spans two frames
    late_bits = (late_bits << 1) | (gap > 18.5f * per && gap < 250.0f);
    int late = 0;
    for (unsigned b = late_bits & 0xFF; b; b &= b - 1) late++;
    if (late >= 3) shader_busy_until = now_ms + 1000;
    int busy = now_ms < shader_busy_until;
    if (busy != was_busy && ui_log_hook) {
        char m[160];
        snprintf(m, sizeof m, "dashboard: wallpaper budget %.0f ms (%s: %d of the last 8 frames late; wallpaper %.1f ms)",
                 (double)((busy ? WALL_BUDGET_BUSY_MS : WALL_BUDGET_MS) * per), busy ? "busy" : "calm", late, (double)shader_ms);
        ui_log_hook(m);
    }
    was_busy = busy;
    return (busy ? WALL_BUDGET_BUSY_MS : WALL_BUDGET_MS) * per;
}
static void shader_prepare(void)
{
    if (!bg_running[0]) return;
    // 30 fps: every other frame keeps the last picture (the texture holds it)
    if (shader_fps == 30 && shader_tex.id && shader_sz.w && (frame_no & 1)) { shader_drawn = 1; return; }
    if (!shader_tex.id) {
        // A GPU crash before the first successful frames must never trap
        // the next dashboard launch in a loop.
        if (!ui_store_write || ui_store_write("wallpaper_trial", "1", 1) < 0) goto fail;
        shader_trial = 8;
        if (ugfx_stream_name(&shader_tex, W, H)) goto fail;
    }
    if (!shader_sz.w) {                           // starting: the size it settled at last time
        shader_saved_w = shader_size_load(bg_running);
        shader_saved_at = now_ms;
    }
    shader_sz.budget_ms = shader_budget();
    shader_sz.max_w = W < WALL_MAX_W ? (unsigned)W : WALL_MAX_W;
    shader_sz.max_h = H < WALL_MAX_H ? (unsigned)H : WALL_MAX_H;
    shader_sz.start_w = shader_saved_w;
    uint64_t t = ui_clock_us ? ui_clock_us() : 0;
    if (ui_shader_frame(bg_running, shader_tex.id, &shader_u, &shader_v, &shader_sz) < 0) goto fail;
    float ms = t ? (float)((ui_clock_us() - t) / 1000.0) : 0;
    shader_ms = shader_ms > 0 ? shader_ms * 0.9f + ms * 0.1f : ms;
    // remember the size it runs at, at most every 10 s and only when it changed
    if (shader_sz.dyn && shader_sz.w != shader_saved_w && now_ms - shader_saved_at > 10000) {
        shader_size_save(bg_running, shader_sz.w);
        shader_saved_w = shader_sz.w;
        shader_saved_at = now_ms;
    }
    shader_drawn = 1;
    return;
fail:
    shader_stop();
    shader_revert();
}
static int bg_dirty = 1;
static uint32_t *bg_src;                  // the decoded picture (bg_src_name), kept while Theme is in use
static int bg_src_w, bg_src_h;
static char bg_src_name[48];
int (*ui_bg_list)(char (*names)[48], int max);
uint32_t *(*ui_bg_load)(const char *name, int *w, int *h);
long long (*ui_app_time)(const char *id);
static long long pf_app_time(const char *id) { uint64_t t = pf_now(); long long r = ui_app_time(id); pf_add(PF_APP_TIME, t); return r; }
static uint32_t *pf_bg_load(const char *name, int *w, int *h) { uint64_t t = pf_now(); uint32_t *r = ui_bg_load(name, w, h); pf_add(PF_BG_LOAD, t); return r; }
static void box_blur(uint32_t *p, int w, int h, int r, int passes)
{
    uint32_t *t = malloc((size_t)(w > h ? w : h) * 4);
    if (!t) return;
    for (int pass = 0; pass < passes; pass++)
        for (int dir = 0; dir < 2; dir++) {
            int n = dir ? h : w, lines = dir ? w : h;
            for (int l = 0; l < lines; l++) {
                uint32_t *base = dir ? p + l : p + (size_t)l * w;
                size_t st = dir ? (size_t)w : 1;
                int sr = 0, sg = 0, sb = 0, cnt = 0;
                for (int i = -r; i <= r; i++) {
                    int k = i < 0 ? 0 : i >= n ? n - 1 : i;
                    uint32_t c = base[k * st]; sr += c >> 16 & 255; sg += c >> 8 & 255; sb += c & 255; cnt++;
                }
                for (int i = 0; i < n; i++) {
                    t[i] = 0xFF000000u | (uint32_t)(sr / cnt) << 16 | (uint32_t)(sg / cnt) << 8 | (uint32_t)(sb / cnt);
                    int ko = i - r < 0 ? 0 : i - r, ki = i + r + 1 >= n ? n - 1 : i + r + 1;
                    uint32_t co = base[ko * st], ci = base[ki * st];
                    sr += (int)(ci >> 16 & 255) - (int)(co >> 16 & 255);
                    sg += (int)(ci >> 8 & 255) - (int)(co >> 8 & 255);
                    sb += (int)(ci & 255) - (int)(co & 255);
                }
                for (int i = 0; i < n; i++) base[i * st] = t[i];
            }
        }
    free(t);
}
// The picture cropped to 16:9 and scaled to ow x oh (box average, up to 4x4 samples).
static uint32_t *bg_scaled(const uint32_t *px, int w, int h, int ow, int oh)
{
    uint32_t *o = malloc((size_t)ow * oh * 4);
    if (!o) return 0;
    float sa = (float)w / h, da = 16.0f / 9;
    int cw = sa > da ? (int)(h * da) : w, ch = sa > da ? h : (int)(w / da), cx = (w - cw) / 2, cy = (h - ch) / 2;
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++) {
            int x0 = cx + x * cw / ow, x1 = cx + (x + 1) * cw / ow, y0 = cy + y * ch / oh, y1 = cy + (y + 1) * ch / oh;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            int sx = (x1 - x0 + 3) / 4, sy = (y1 - y0 + 3) / 4;
            unsigned r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < y1; yy += sy)
                for (int xx = x0; xx < x1; xx += sx) { uint32_t c = px[(size_t)yy * w + xx]; r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255; n++; }
            o[(size_t)y * ow + x] = 0xFF000000u | (r / n) << 16 | (g / n) << 8 | (b / n);
        }
    return o;
}
static int bg_source(const char *name)
{
    if (bg_src && !strcmp(bg_src_name, name)) return 1;
    free(bg_src);
    bg_src = 0;
    bg_src_name[0] = 0;
    if (!ui_bg_load || !name[0] || !(bg_src = pf_bg_load(name, &bg_src_w, &bg_src_h))) return 0;
    snprintf(bg_src_name, sizeof bg_src_name, "%s", name);
    return 1;
}
// A picture decoded on a worker (lazy loading): the built-in one, or a
// file in backgrounds/ read with worker requests (pin_shell_file_read).
static int bg_lazy(void)
{
#ifdef PIN_SHELL_HAS_WORK2
    return pin_shell_work_io();
#else
    return 0;
#endif
}
#ifdef PIN_SHELL_HAS_WORK2
static uint32_t *bg_load_worker(const char *name, int *w, int *h)
{
    struct pin_image im = { 0, 0, 0 };
    if (!strcmp(name, UI_BG_BUILTIN)) {
        size_t n = 0;
        const unsigned char *d = ui_bg_builtin(&n);
        im = pin_shell_image_decode(d, n);
    }
    else {
        char p[80];
        size_t n = 0;
        snprintf(p, sizeof p, "backgrounds/%s", name);
        void *d = pin_shell_file_read(PIN_ROOT_SAVE, p, &n);
        if (!d) return 0;
        im = pin_shell_image_decode(d, n);
        free(d);
    }
    *w = im.w; *h = im.h;
    return (uint32_t *)im.pixels;
}
#endif
static utex bg_blur_tex;                 // the same picture, heavily blurred: what card glass shows
// The bake (scale, blur, dim, and the textures' resampling) is pure work on
// the decoded picture, so it runs on the shell's worker (pin_shell_work,
// libpinshell): the frame loop goes on drawing the old background until the
// new one is ready, then uploads it. Decoding the picture itself (a phone
// photo can take a second) stays here, in bg_source.
static struct bg_job {
#ifdef PIN_SHELL_HAS_WORK
    struct pin_shell_work w;
#endif
    const uint32_t *src; int sw, sh;     // bg_src: kept as it is while the job runs
    char load[48];                       // lazy: decode this picture first (into src; it becomes bg_src)
    uint32_t *loaded;
    int keep_picture;
    int blur, dim, gblur; ucol voidc;    // gblur: Glass blur, 0 to 100
    uint32_t *o, *b;                     // prepared (power-of-two) texels
    int ow, oh, otw, oth, btw, bth;
    int live;
} bgj;
// Four separable three-tap filters approximate a Gaussian. The side weight
// varies continuously with the slider. One scan line of scratch, worker only.
#define GLASS_W 480
#define GLASS_H 270
static void soften_glass(uint32_t *p, int pct)
{
    uint32_t line[GLASS_W];
    int side = (pct * 1024 + 150) / 300, centre = 1024 - 2 * side;
    for (int pass = 0; pass < 4; pass++) {
        for (int axis = 0; axis < 2; axis++) {
            int n = axis ? GLASS_H : GLASS_W, stride = axis ? GLASS_W : 1;
            for (int row = 0; row < (axis ? GLASS_W : GLASS_H); row++) {
                uint32_t *base = p + (axis ? row : row * GLASS_W);
                for (int i = 0; i < n; i++) {
                    uint32_t a = base[(i ? i-1 : 0) * stride], b = base[i * stride];
                    uint32_t c = base[(i+1 < n ? i+1 : i) * stride], pixel = 0xff000000u;
                    for (int sh = 0; sh <= 16; sh += 8) {
                        unsigned sum = ((a >> sh & 255) + (c >> sh & 255)) * side + (b >> sh & 255) * centre;
                        pixel |= ((sum + 512) >> 10) << sh;
                    }
                    line[i] = pixel;
                }
                for (int i = 0; i < n; i++) base[i * stride] = line[i];
            }
        }
    }
}
static void bg_job_run(void *arg)
{
    struct bg_job *j = arg;
#ifdef PIN_SHELL_HAS_WORK2
    if (j->load[0]) {
        j->loaded = bg_load_worker(j->load, &j->sw, &j->sh);
        j->src = j->loaded;
        if (!j->src) return;
    }
#endif
    float d = j->dim / 100.0f;
    uint32_t *b = j->gblur > 0 ? bg_scaled(j->src, j->sw, j->sh, GLASS_W, GLASS_H) : 0;
    if (b) {
        soften_glass(b, j->gblur);
        for (size_t i = 0; i < (size_t)GLASS_W * GLASS_H; i++) b[i] = mixc(b[i], j->voidc, d);
        j->b = ugfx_prepare_thumb(b, GLASS_W, GLASS_H, GLASS_W, 0, 512, &j->btw, &j->bth);
        free(b);
    }
    if (j->keep_picture) return;
    j->ow = j->blur ? 480 : 1920; j->oh = j->blur ? 270 : 1080;   // blurred: a small texture, scaled up smoothly
    uint32_t *o = bg_scaled(j->src, j->sw, j->sh, j->ow, j->oh);
    if (!o) return;
    if (j->blur) box_blur(o, j->ow, j->oh, j->blur == 1 ? 3 : 8, 3);
    for (size_t i = 0; i < (size_t)j->ow * j->oh; i++) o[i] = mixc(o[i], j->voidc, d);   // dim towards the theme's background
    j->o = ugfx_prepare_thumb(o, j->ow, j->oh, j->ow, 0, 2048, &j->otw, &j->oth);
    free(o);
}
static void bg_bake(void)
{
    if (bgj.live) {
#ifdef PIN_SHELL_HAS_WORK
        if (!pin_shell_work_done(&bgj.w)) return;
#endif
        bgj.live = 0;
        if (bgj.load[0]) {                                // the picture it decoded is the source from now on
            free(bg_src);
            bg_src = bgj.loaded; bg_src_w = bgj.sw; bg_src_h = bgj.sh;
            snprintf(bg_src_name, sizeof bg_src_name, "%s", bg_src ? bgj.load : "");
            bgj.load[0] = 0; bgj.loaded = 0;
        }
        if (!bgj.keep_picture) ugfx_tex_free(&bg_tex);
        ugfx_tex_free(&bg_blur_tex);
        ugfx_blur_bg(0);
        if (bgj.o) ugfx_tex_prepared(&bg_tex, bgj.o, bgj.otw, bgj.oth, bgj.ow, bgj.oh, 1);
        if (bgj.b && ugfx_tex_prepared(&bg_blur_tex, bgj.b, bgj.btw, bgj.bth, GLASS_W, GLASS_H, 0) == 0) ugfx_blur_bg(&bg_blur_tex);
        free(bgj.o); free(bgj.b);
        bgj.o = bgj.b = 0;
    }
    if (!bg_dirty) return;
    bg_dirty = 0;
    bgj.load[0] = 0;
    int same_source = bg_src && !strcmp(bg_src_name, bg_name);
    if (bg_kind == BG_PICTURE && bg_name[0] && bg_lazy() && !same_source)
        snprintf(bgj.load, sizeof bgj.load, "%s", bg_name);   // decoded on the worker too; the old picture stays meanwhile
    else if (bg_kind != BG_PICTURE || !bg_source(bg_name)) {
        ugfx_tex_free(&bg_tex);
        ugfx_tex_free(&bg_blur_tex);
        ugfx_blur_bg(0);
        return;
    }
    bgj.src = bgj.load[0] ? 0 : bg_src; bgj.sw = bg_src_w; bgj.sh = bg_src_h; bgj.loaded = 0;
    // Adjusting glass shouldn't rescale and upload the whole wallpaper.
    bgj.keep_picture = bg_tex.id && !bgj.load[0] && same_source &&
                       bgj.blur == bg_blur && bgj.dim == bg_dim && bgj.voidc == TK_VOID;
    bgj.blur = bg_blur; bgj.dim = bg_dim; bgj.voidc = TK_VOID;
    bgj.gblur = look_glass == UGLASS_OFF ? 0 : look_blur;
    bgj.o = bgj.b = 0;
    bgj.live = 1;
#ifdef PIN_SHELL_HAS_WORK
    bgj.w.fn = bg_job_run; bgj.w.arg = &bgj;
#ifdef PIN_SHELL_HAS_WORK2
    pin_shell_work_submit2(&bgj.w, PIN_SHELL_WORK_VISIBLE | (bgj.load[0] ? PIN_SHELL_WORK_F_IO : 0));
#else
    pin_shell_work_submit(&bgj.w);                       // no worker: baked here and now
#endif
#else
    bg_job_run(&bgj);
#endif
}
// The background, all but the band [skip0, skip1) (rows an opaque hero covers).
static void bg_draw_rows(float y0, float y1)
{
    if (y1 <= y0) return;
    if (shader_drawn) {
        ugfx_image_uv(&shader_tex, 0, y0, W, y1 - y0, 0, shader_v * y0 / H, shader_u, shader_v * y1 / H, 0xFFFFFFFFu);
        if (shader_dim) ugfx_rect(0, y0, W, y1 - y0, ucol_a(TK_VOID, shader_dim * .01f));
    } else if (bg_kind == BG_GRADIENT) {
        ucol top = th_light ? mixc(TK_VOID, TK_RASPBERRY_LIGHT, 0.22f) : mixc(TK_VOID, TK_RASPBERRY_DEEP, 0.75f);
        ugfx_rect_grad(0, y0, (float)W, y1 - y0, mixc(top, TK_VOID, y0 / H), mixc(top, TK_VOID, y1 / H));
    } else if (bg_kind == BG_PICTURE && bg_tex.id)
        ugfx_image_uv(&bg_tex, 0, y0, (float)W, y1 - y0, 0, y0 / H, 1, y1 / H, 0xFFFFFFFFu);
}
static void bg_draw_except(float skip0, float skip1)
{
    if (skip0 < 0) skip0 = 0;
    if (skip1 > H) skip1 = (float)H;
    if (skip0 <= 0 && skip1 >= H) return;
    shader_prepare();
    if (skip1 <= skip0) bg_draw_rows(0, (float)H);
    else {
        bg_draw_rows(0, skip0);
        bg_draw_rows(skip1, (float)H);
    }
    if (shader_drawn) ugfx_art_backdrop();
}
static void bg_draw_all(void) { bg_draw_except(0, 0); }
// The frame starts the theme's void (a free clear); the background itself is
// drawn just before the frame's first draw, or by an opaque hero drawn first,
// which leaves out the rows it covers (hero_art).
static void draw_background(void)
{
    if (bg_dirty || bgj.live) bg_bake();
    shader_drawn = 0;
    if (bg_running[0] && (strcmp(bg_running, bg_shader) || shader_index() < 0)) shader_stop();
    if (bg_shader[0] && !bg_running[0] && ui_shader_frame && shader_index() >= 0)
        snprintf(bg_running, sizeof bg_running, "%s", bg_shader);
    ugfx_pre_draw = bg_running[0] || bg_kind == BG_GRADIENT || (bg_kind == BG_PICTURE && bg_tex.id) ? bg_draw_all : 0;
}
// GPU effects and restarts. A GPU fault restarts the console and the
// dashboard never sees an error, so effects are on trial for their first
// frames after a start: "fx_trial" holds 1 from just before the first frame
// that can use them until FX_TRIAL_FRAMES frames that did have been shown.
// A dashboard that starts and finds 1 was restarted during a trial: it
// starts with Simple glass and the outline, saves that, and says so.
// The marker is cleared when a game takes the screen and when effects stop
// being drawn (switched off, or a theme that does not use them), and one
// completed trial is enough for the rest of the run. What is left: switching
// the console off within the trial's few seconds reads as a fault at the
// next start.
#define FX_TRIAL_FRAMES 300
#define FX_IDLE_FRAMES 120
static int fx_trial, fx_trial_left, fx_idle, fx_proven, fx_tripped;
static int fx_wanted(void)                            // the look uses a GPU effect
{
    return look_glass == UGLASS_BLUR || look_ring == URING_SMOKE;
}
static void fx_trial_write(int on)
{
    if (ui_store_write) ui_store_write("fx_trial", on ? "1" : "0", 1);
    fx_trial = on;
}
static void fx_trial_arm(void)                        // effects are about to be used
{
    if (fx_proven || !fx_wanted()) return;
    if (!fx_trial) fx_trial_write(1);
    fx_trial_left = FX_TRIAL_FRAMES;
    fx_idle = 0;
}
static void fx_trial_frame(void)                      // once per frame, before it is drawn
{
    if (!fx_trial) return;
    if (!ugfx_fx_used()) {                            // nothing drew with them lately: not on trial
        if (!fx_wanted() || ++fx_idle >= FX_IDLE_FRAMES) fx_trial_write(0);
        return;
    }
    fx_idle = 0;
    if (fx_trial_left > 0 && --fx_trial_left == 0) { fx_trial_write(0); fx_proven = 1; }
}
static void fx_trial_check(void)                      // at start, after theme_load()
{
    char c[4];
    int n = ui_store_read ? pf_store_read("fx_trial", c, sizeof c) : -1;
    if (n > 0 && c[0] == '1') {
        fx_tripped = look_glass == UGLASS_BLUR || look_ring == URING_SMOKE;
        if (look_glass == UGLASS_BLUR) { look_glass = UGLASS_SIMPLE; look_blur = 0; }
        if (look_hl == HL_SMOKE) hl_set(HL_OUTLINE);
        fx_trial_write(0);
    } else fx_trial_arm();
}
// system/config/theme.json, shared with the kernel (modal apps and the
// mini-dash read mode, accent, text_scale, reduce_motion; docs/modal-apps.md).
static void theme_load(void)
{
    char js[640];
    int light = 0, acc = 0;
    int scale = ui_scale_load ? ui_scale_load() : (int)host.default_scale;
    int n = ui_store_read ? pf_store_read("theme.json", js, (int)sizeof js - 1) : -1;
    if (n > 0) {
        js[n] = 0;
        light = strstr(js, "\"mode\": \"light\"") || strstr(js, "\"mode\":\"light\"");
        const char *a = strstr(js, "\"accent\"");
        a = a ? strchr(a + 8, '#') : 0;
        if (a) {
            unsigned v = (unsigned)strtoul(a + 1, 0, 16) | 0xFF000000u;
            for (int i = 0; i < TK_ACCENT_COUNT; i++) if (accents[i].core == v) acc = i;
        }
        text_scale = pref_int(js, "text_scale", 100);
        scale = pref_int(js, "ui_scale", scale);
        reduce_motion = strstr(js, "\"reduce_motion\": true") != 0;
        if (strstr(js, "\"glass\": \"off\"")) look_glass = UGLASS_OFF;
        else if (strstr(js, "\"glass\": \"simple\"")) look_glass = UGLASS_SIMPLE, look_blur = 0;   // older files:
        else if (strstr(js, "\"glass\": \"blur\"")) look_glass = UGLASS_BLUR, look_blur = 100;   // Simple 0%, Blurred 100%
        if (strstr(js, "\"glass_blur\"")) {                                                         // see look_blur
            int legacy = pref_int(js, "glass_blur", 30);
            int exact = pref_int(js, "glass_blur_pct", -1);
            look_blur = exact >= 0 && exact <= 100 && blur_legacy(exact) == legacy ? exact : blur_migrate(legacy);
            if (look_glass != UGLASS_OFF) look_glass = look_blur ? UGLASS_BLUR : UGLASS_SIMPLE;
        }
        look_dim = pref_int(js, "glass_dim", 75) / 5 * 5;
        look_dim = look_dim < 50 ? 50 : look_dim > 100 ? 100 : look_dim;
        {
            int hs = HL_SMOKE;                                                                // no key: the default
            char want[32];
            for (int i = 0; i < HL_N; i++) { snprintf(want, sizeof want, "\"highlight\": \"%s\"", hl_key[i]); if (strstr(js, want)) hs = i; }
            hl_set(hs);
        }
        look_quality = strstr(js, "\"effects\": \"balanced\"") ? UQUALITY_BALANCED : UQUALITY_HIGH;   // no key: the default
        const char *b = strstr(js, "\"background\"");
        if (b) {
            bg_kind = strstr(b, "\"gradient\"") ? BG_GRADIENT : strstr(b, "\"image\"") ? BG_PICTURE : BG_PLAIN;
            const char *p = strstr(b, "\"path\": \"");
            if (p) { p += 9; int k = 0; while (p[k] && p[k] != '"' && k < 47) { bg_name[k] = p[k]; k++; } bg_name[k] = 0; }
            const char *s = strstr(b, "\"shader\": \"");
            if (s) {
                s += 11;
                size_t size = strcspn(s, "\"");
                if (size > 0 && size < sizeof bg_shader && s[size] == '"' &&
                    strspn(s, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._-") == size) {
                    memcpy(bg_shader, s, size); bg_shader[size] = 0;
                }
            }
            shader_dim = pref_int(b, "shader_dim", 40);
            if (shader_dim < 0 || shader_dim > 80) shader_dim = 40;
            shader_fps = pref_int(b, "shader_fps", 60) == 30 ? 30 : 60;
            bg_dim = pref_int(b, "dim", bg_dim);
            bg_blur = pref_int(b, "blur", bg_blur);
        }
        if (bg_kind == BG_PICTURE && !bg_name[0]) bg_kind = BG_PLAIN;
    }
    ui_scale = scale >= 100 && scale <= 200 && scale % 25 == 0 ? scale : (int)host.default_scale;
    layout_size();
    theme_apply(light, acc);
    bg_dirty = 1;
}
static int theme_save(void)
{
    bg_dirty = 1;
    if (!ui_store_write) return -1;
    char js[768];
    int n = snprintf(js, sizeof js,
        "{\"mode\": \"%s\", \"accent\": \"#%06x\", \"accent_id\": \"%s\", \"text_scale\": %d, \"ui_scale\": %d, \"reduce_motion\": %s,\n"
        " \"glass\": \"%s\", \"glass_blur\": %d, \"glass_blur_pct\": %d, \"glass_dim\": %d, \"highlight\": \"%s\", \"effects\": \"%s\",\n"
        " \"background\": {\"kind\": \"%s\", \"path\": \"%s\", \"dim\": %d, \"blur\": %d, \"shader\": \"%s\", \"shader_dim\": %d, \"shader_fps\": %d}}\n",
        th_light ? "light" : "dark", (unsigned)(accents[th_accent].core & 0xFFFFFFu), accents[th_accent].id, text_scale, ui_scale,
        reduce_motion ? "true" : "false", look_glass == UGLASS_OFF ? "off" : look_glass == UGLASS_BLUR ? "blur" : "simple", blur_legacy(look_blur), look_blur, look_dim,
        hl_key[look_hl], look_quality == UQUALITY_HIGH ? "high" : "balanced", bg_kind == BG_GRADIENT ? "gradient" : bg_kind == BG_PICTURE ? "image" : "solid",
        bg_kind == BG_PICTURE ? bg_name : "", bg_dim, bg_blur, bg_shader, shader_dim, shader_fps);
    return n > 0 && n < (int)sizeof js ? ui_store_write("theme.json", js, n) : -1;
}
typedef struct { char title[64], sub[80]; int icon, kind; long t0; } toast_t;
static toast_t toasts[3];
static int ntoasts;
static void toast(int kind, int icon, const char *title, const char *sub)
{
    if (kind == TO_WARN) snd(PIN_SHELL_SOUND_ERROR);
    if (ntoasts == 3) { toasts[0] = toasts[1]; toasts[1] = toasts[2]; ntoasts = 2; }
    toast_t *t = &toasts[ntoasts++];
    snprintf(t->title, sizeof t->title, "%s", title ? title : "");
    snprintf(t->sub, sizeof t->sub, "%s", sub ? sub : "");
    t->icon = icon; t->kind = kind; t->t0 = now_ms;
}

// ------------------------------------------------------------------ dashboard versions
// Older installed versions of this dashboard (system/shells/<id>/<n>/). They
// stay unless the player chooses otherwise (Keep older versions, or Remove
// older versions once). Never the running, the next-start or a pinned one,
// nor anything newer than what runs. The shell's remove call is newer than
// the rest (weak: without it, these options are hidden).
int pin_shell_version_remove(const char *version) __attribute__((weak));
static long ver_number(const struct pin_shell_version *v) { return v->number > 0 ? v->number : atol(v->version); }
// How many versions policy 1 (keep the previous) / 2 (keep none) would remove,
// their bytes; removes them when go.
static int prune_versions(int policy, int go, uint64_t *bytes)
{
    if (bytes) *bytes = 0;
    if (!pin_shell_version_remove || policy <= 0) return 0;
    struct pin_shell_version v;
    int nv = pin_shell_version_count(), n = 0, kept = 0;
    long run = -1;
    for (int i = 0; i < nv; i++) if (pin_shell_version_get(i, &v) == 0 && v.running) run = ver_number(&v);
    if (run < 0) return 0;
    char gone[16][32];
    for (int i = 0; i < nv; i++) {                 // newest first
        if (pin_shell_version_get(i, &v) || !v.installed || v.running || v.active || v.pinned || ver_number(&v) >= run) continue;
        if (policy == 1 && !kept) { kept = 1; continue; }   // the one before the running version
        if (bytes) *bytes += v.size_bytes;
        if (n < 16) snprintf(gone[n], sizeof gone[n], "%s", v.version);
        n++;
    }
    if (go) for (int i = 0; i < n && i < 16; i++) pin_shell_version_remove(gone[i]);
    return n;
}
// The chosen policy, applied when the list changes (e.g. a new version arrived).
static void versions_policy(void)
{
    static uint32_t seen;
    if (!has_service(PIN_DASH_VERSIONS) || !keep_vers || !pin_shell_version_remove) return;
    uint32_t g = pin_shell_versions_generation();
    if (g == seen) return;
    seen = g;
    if (prune_versions(keep_vers, 1, 0)) seen = pin_shell_versions_generation();
}

// ------------------------------------------------------------------ dialogs
enum { DLG_NONE, DLG_FOREIGN, DLG_UNREADABLE, DLG_FORMAT1, DLG_FORMAT2, DLG_PROGRESS,
       DLG_NEWER, DLG_CARD_ERROR, DLG_LAUNCH_ERR, DLG_SIGNOUT, DLG_INFO,
       DLG_STORE, DLG_STORE_REMOVE, DLG_ADD_STORE, DLG_DASHBOARD, DLG_VERSIONS, DLG_REMOTE,
       DLG_SAVER, DLG_APP, DLG_APP_CONFIRM, DLG_APP_JOB, DLG_SWITCH, DLG_DUO, DLG_PHONE, DLG_SAVES, DLG_CLOUD, DLG_DEVMODE, DLG_ADOPT_UPDATE,
       DLG_QR,                           // a web link as a QR code (until there is a browser)
       DLG_JUMP_SYS,                     // Carts: jump to a system's section
       DLG_ENGINE,                       // a system's page: choose the engine its games run on
       DLG_PSET };                       // Settings > <platform>: a host setting that asks first (PIN_PSET_F_CONFIRM)
static int dev_want;                       // DLG_DEVMODE: 1 turning developer mode on, 0 off
const ui_storage_t *ui_storage;          // Settings > Storage (the shell sets it; NULL = not available)
int (*ui_launch_quit_ok)(const char *id);  // launch, quitting a game that can't be suspended (NULL = not available)
static char duo_id[65];
int (*ui_duo_launch)(const char *id, int alternate);
int (*ui_duo_ready)(void);
static char sw_id[65], sw_title[64];       // DLG_SWITCH: the game to start
static int sw_resume;                      // DLG_SWITCH: 1 = continue sw_id (suspended), not start it
static char sto_id[65], sto_title[64];   // DLG_APP*: the app
static int sto_pending;                  // DLG_APP_CONFIRM: 1 uninstall keep saves, 2 uninstall + saves, 3 clear saves, 4 delete suspend, 5 delete suspend then uninstall (keep), 6 ... (delete saves)
static struct {int store,from,to;char id[65],title[64],store_id[40],store_name[64],version_name[32];} adopt_update;
static int dlg;
static long dlg_t0;
static char dlg_text[200], dlg_title[96];
enum { DLG_MIGRATE_PLAN = 1000, DLG_MIGRATE_CONFIRM, DLG_MIGRATE_RUN, DLG_MIGRATE_STOP };
static int dlg_return_focus;

static void open_dlg(int type)
{
    if (dlg == DLG_NONE) dlg_return_focus = focus;
    dlg = type;
    dlg_t0 = now_ms;
    focus = 0;                           // chosen by the dialog (Cancel / the safe choice)
}
static int input_holder(void) { return dlg != DLG_NONE ? 2 : osk_on ? 0 : 1; }
static void close_dlg(void)
{
    dlg = DLG_NONE;
    focus = dlg_return_focus;
}

// ------------------------------------------------------------------ formatting
static void fmt_size(char *b, int n, uint64_t v)
{
    if (v >= (1ull << 30)) snprintf(b, (size_t)n, "%.1f GB", (double)v / (double)(1ull << 30));
    else if (v >= (1ull << 20)) snprintf(b, (size_t)n, "%d MB", (int)((v + (1ull << 19)) >> 20));
    else snprintf(b, (size_t)n, "%d KB", (int)((v + 1023) >> 10));
}
// A game's or store item's size: "" when it is 0 (not known, e.g. a bridged
// item whose source gives no size), never "0 KB". Free space keeps fmt_size.
static void fmt_item_size(char *b, int n, uint64_t v)
{
    if (!v) { if (n > 0) b[0] = 0; return; }
    fmt_size(b, n, v);
}
// " · " before a size that is there, nothing before an empty one
static const char *size_sep(const char *sz) { return sz[0] ? " \xC2\xB7 " : ""; }

// "5 min ago", "2 hours ago", "yesterday", "3 days ago", else the date.
static void fmt_when(char *b, int n, int64_t t)
{
    int64_t now = pin_shell_time();
    if (now > 0 && t <= now) {
        int64_t d = now / 86400 - t / 86400, s = now - t;
        if (s < 3600) { int m = (int)(s / 60); snprintf(b, (size_t)n, "%d min ago", m < 1 ? 1 : m); return; }
        if (d == 0) { snprintf(b, (size_t)n, "%d hour%s ago", (int)(s / 3600), s / 3600 == 1 ? "" : "s"); return; }
        if (d == 1) { snprintf(b, (size_t)n, "yesterday"); return; }
        if (d < 7) { snprintf(b, (size_t)n, "%d days ago", (int)d); return; }
    }
    long z = (long)(t / 86400) + 719468;                       // civil-from-days (H. Hinnant)
    long era = (z >= 0 ? z : z - 146096) / 146097;
    long doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1, m = mp + (mp < 10 ? 3 : -9);
    static const char *mn[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    snprintf(b, (size_t)n, "%ld %s %ld", d, mn[(m - 1) % 12], y + (m <= 2));
}

static const char *fs_text(int fs)
{
    switch (fs) { case PIN_FS_FAT12: return "FAT12"; case PIN_FS_FAT16: return "FAT16"; case PIN_FS_FAT32: return "FAT32"; case PIN_FS_EXFAT: return "exFAT"; }
    return "";
}
static const char *card_name(void) { return sinfo.label[0] ? sinfo.label : "Game card"; }

// ------------------------------------------------------------------ text helpers
static float text_c(int font, float cx, float y, ucol c, const char *s)
{
    float w = ugfx_text_w(font, s);
    ugfx_text(font, cx - w / 2, y, c, s);
    return w;
}
static float text_r(int font, float rx, float y, ucol c, const char *s)
{
    float w = ugfx_text_w(font, s);
    ugfx_text(font, rx - w, y, c, s);
    return w;
}
static float vc(int font, float y, float h) { return y + (h - ugfx_line(font)) / 2; }   // centre a line box

// ------------------------------------------------------------------ components
static void spinner(float cx, float cy, float s, ucol c)
{
    ugfx_icon_rot(UI_ICON_REFRESH, cx, cy, s, (float)now_ms * 0.006f, c);
}

// .ps-bar: slate track, gradient fill (deep -> core 55% -> light), or success / error.
enum { BAR_BRAND, BAR_SYNC, BAR_DANGER };
static void bar(float x, float y, float w, float h, int permille, int kind)
{
    float r = fminf((float)TK_RADIUS_SM, h / 2);
    ugfx_rrect(x, y, w, h, r, TK_SLATE);
    if (permille <= 0) return;
    float fw = w * clampf(permille / 1000.0f, 0, 1);
    if (fw < 2 * r) fw = 2 * r;
    if (kind != BAR_BRAND) { ugfx_rrect(x, y, fw, h, r, kind == BAR_SYNC ? TK_SUCCESS : TK_ERROR); return; }
    float m = x + r + (fw - 2 * r) * 0.55f;
    ugfx_rrect(x, y, 2 * r, h, r, TK_RASPBERRY_DEEP);
    ugfx_rrect(x + fw - 2 * r, y, 2 * r, h, r, TK_RASPBERRY_LIGHT);
    ugfx_rect_hgrad(x + r, y, m - (x + r), h, TK_RASPBERRY_DEEP, TK_RASPBERRY_CORE);
    ugfx_rect_hgrad(m, y, x + fw - r - m, h, TK_RASPBERRY_CORE, TK_RASPBERRY_LIGHT);
}

// .ps-badge: always an icon and a word (README rule 4).
enum { BD_PLAIN, BD_UPDATE, BD_NEW, BD_SUSPENDED, BD_FREE, BD_AGE, BD_INSTALLED, BD_DANGER };
typedef struct { int kind, icon; const char *text; } badge_t;
static float badge_w(const badge_t *b)
{
    return 12 + (b->icon >= 0 ? 18 + 6 : 0) + ugfx_text_w(UI_FONT_CAPTION_BOLD, b->text) + 12;
}
static float badge(float x, float y, const badge_t *b)
{
    float w = badge_w(b), h = 34, r = TK_RADIUS_SM;
    ucol bg = TK_CARBON, fg = INK, ol = 0;
    switch (b->kind) {
    case BD_UPDATE:    bg = TK_INFO; fg = TK_ON_STATUS; break;
    case BD_NEW:       bg = TK_SUCCESS; fg = TK_ON_STATUS; break;
    case BD_SUSPENDED: bg = GLASS; ol = 0x59FFFFFFu; break;
    case BD_FREE:      bg = INK; fg = th_light ? TK_WHITE : TK_ON_STATUS; break;
    case BD_AGE:       bg = TK_VOID; ol = INK; break;
    case BD_INSTALLED: bg = 0; fg = TK_SUCCESS; ol = TK_SUCCESS; break;
    case BD_DANGER:    bg = 0; fg = TK_ERROR; ol = TK_ERROR; break;
    }
    if (bg) ugfx_rrect(x, y, w, h, r, bg);
    if (ol) ugfx_rrect_line(x, y, w, h, r, 2, ol);
    float tx = x + 12;
    if (b->icon >= 0) { ugfx_icon(b->icon, tx, y + 8, 18, fg); tx += 24; }
    ugfx_text(UI_FONT_CAPTION_BOLD, tx, vc(UI_FONT_CAPTION_BOLD, y, h), fg, b->text);
    return w;
}
static void badges(float x, float y, const badge_t *b, int n)
{
    for (int i = 0; i < n; i++) if (b[i].text) x += badge(x, y, &b[i]) + 8;
}
static int age_badge(badge_t *b, char *buf, int n, const char *sys, int v)
{
    if (v <= 0) return 0;
    snprintf(buf, (size_t)n, "%s %d", sys && sys[0] ? sys : "PEGI", v);
    b->kind = BD_AGE; b->icon = -1; b->text = buf;
    return 1;
}

// .ps-btn: 72 high (sm 56), radius-md, label 24/700, icon 28.
enum { BTN, BTN_PRIMARY, BTN_GLASS, BTN_DANGER, BTN_DISABLED };
// BTN_DISABLED: dimmed glass that keeps the focus but does nothing (an
// Install button while its game installs); the hint bar offers no Select.
static int inert_focus;          // this frame's disabled button, if focused
static float btn_w(const char *label, int icon, int sm)
{
    float pad = sm ? 24 : 36;
    return 2 * pad + ugfx_text_w(sm ? UI_FONT_BODY_BOLD : UI_FONT_LABEL, label) + (icon >= 0 ? (sm ? 24 : 28) + TK_SPACE_1 : 0);
}
static int button_ex(int id, float x, float y, float w, const char *label, int icon, int style, int sm)
{
    float h = sm ? 56 : 72, r = TK_RADIUS_MD;
    float bw = btn_w(label, icon, sm);
    if (w < bw) w = bw;
    int f = focusable(id, x, y, w, h, r, 0);
    ucol fg = style == BTN_DANGER ? TK_ON_STATUS : style == BTN_PRIMARY ? thm.on_acc : style == BTN_DISABLED ? MUTED : INK;
    if (style == BTN_DISABLED && f) { inert_focus = id; f = 1; }   // focused, never activated
    if (style != BTN_GLASS && style != BTN_DISABLED && !(style == BTN && ugfx_glass()))     // (a shadow would show through glass)
        ugfx_glow(x, y + TK_SHADOW_TILE_Y, w, h, r, TK_SHADOW_TILE_BLUR / 2.0f, TK_SHADOW_TILE_COLOR);
    switch (style) {
    case BTN_PRIMARY: ugfx_rrect_grad(x, y, w, h, r, thm.grad_l, thm.grad_c, 0.55f, thm.grad_d); break;
    case BTN_GLASS:   ugfx_surface(x, y, w, h, r, USURF_BUTTON, GLASS); break;
    case BTN_DISABLED: ugfx_surface(x, y, w, h, r, USURF_BUTTON, ucol_a(GLASS, 0.5f)); break;
    case BTN_DANGER:  ugfx_rrect(x, y, w, h, r, TK_ERROR); break;
    default:          ugfx_surface(x, y, w, h, r, USURF_BUTTON, TK_GRAPHITE); break;
    }
    int font = sm ? UI_FONT_BODY_BOLD : UI_FONT_LABEL;
    float is = sm ? 24 : 28;
    float cw = ugfx_text_w(font, label) + (icon >= 0 ? is + TK_SPACE_1 : 0);
    float tx = x + (w - cw) / 2;
    if (icon >= 0) { ugfx_icon(icon, tx, y + (h - is) / 2, is, fg); tx += is + TK_SPACE_1; }
    ugfx_text(font, tx, vc(font, y, h), fg, label);
    fx_end();
    return f;
}
static int button(int id, float x, float y, const char *label, int icon, int style)
{
    return button_ex(id, x, y, 0, label, icon, style, 0);
}

// Placeholder colour for a game without art (stable per title).
static ucol title_col(const char *t)
{
    const ucol pal[] = { TK_RASPBERRY_CORE, TK_INFO, TK_SUCCESS, TK_WARNING, TK_RASPBERRY_LIGHT, TK_ERROR };
    unsigned h = 2166136261u;
    for (; *t; t++) { h ^= (unsigned char)*t; h *= 16777619u; }
    return pal[h % 6];
}

// Stand-in for missing art: graphite with a soft light in the game's colour
// (like the spec's .ps-art placeholders).
static void art_placeholder(float x, float y, float w, float h, float r, const char *title, ucol tint)
{
    float a = (tint >> 24) / 255.0f;
    ucol c = title_col(title);
    ugfx_rrect(x, y, w, h, r, ucol_a(TK_GRAPHITE, a));
    ugfx_glow(x + w * 0.62f, y + h * 0.35f, w * 0.2f, h * 0.3f, h * 0.15f, h * 0.35f, ucol_a(ucol_mix(TK_GRAPHITE, c, 0.7f), a * 0.8f));
}

// ------------------------------------------------------------------ live view
// The last picture of a suspended game (ui_live->still, 960x540), one
// texture with the card's corners baked in (512 wide, like card artwork) and
// one square for the hero and the morph (1024 wide). Keyed by when it was
// suspended: a newer suspend is a new picture. The pixels read last stay in
// still_px, so the two textures of a game cost one read. On the heap, and
// given back with the GPU objects (ui_suspend): 2 MB is too much to hold as
// static data (the kernel's embedded fallback dashboard links this file).
const ui_live_t *ui_live;
#define STILL_MAX_PX (960 * 540)
static uint32_t *still_px;
static char still_px_key[112];
static int still_px_w, still_px_h;
static const tce_t *still_art_ex(const char *id, int rounded, int now)
{
    const ui_susp_t *s = susp_of(id);
    if (!s || !s->has_still || !ui_live || !ui_live->still) return 0;
    char key[112];
    snprintf(key, sizeof key, "l%d:%s:%llx", rounded, id, (unsigned long long)s->created_us);
    const tce_t *e = tc_slot(key);
    if (e) return e->t.id ? e : 0;
    if (!now) {
        if (uploads_left <= 0) return 0;
        uploads_left--;
    }
    if (!still_px && !(still_px = malloc((size_t)STILL_MAX_PX * 4))) return 0;
    if (strcmp(still_px_key, key + 3)) {                // key + 3: without the "l0:" / "l1:" variant
        ui_still_t st;
        memset(&st, 0, sizeof st);
        still_px_key[0] = 0;
        if (ui_live->still(id, still_px, STILL_MAX_PX, &st) != 0 || st.w <= 0 || st.h <= 0 || (long)st.w * st.h > STILL_MAX_PX) {
            tc_miss(key, 5000);
            return 0;
        }
        for (int i = 0; i < st.w * st.h; i++) still_px[i] |= 0xFF000000u;      // XRGB: opaque
        snprintf(still_px_key, sizeof still_px_key, "%s", key + 3);
        still_px_w = st.w; still_px_h = st.h;
    }
    struct pin_image im = { still_px, still_px_w, still_px_h };
    return tc_add(key, im, rounded ? (float)TK_RADIUS_LG / 384 : 0, rounded ? 512 : 1024, 0);   // a card's texture is 512 wide like its artwork
}
static const tce_t *still_art(const char *id, int rounded) { return still_art_ex(id, rounded, 0); }
// The kept screenshot of a game without art (ui_live->art): after the
// manifest's art, before the placeholder. A miss is asked again every 10 s
// (a quit writes one in the background a moment after the dashboard is back).
static const tce_t *kept_art(const char *id, int rounded)
{
    if (!id || !ui_live || !ui_live->art) return 0;
    char key[112];
    snprintf(key, sizeof key, "k%d:%s", rounded, id);
    const tce_t *e = tc_slot(key);
    if (e) return e->t.id ? e : 0;
    if (uploads_left <= 0) return 0;
    uploads_left--;
    if (!still_px && !(still_px = malloc((size_t)STILL_MAX_PX * 4))) return 0;
    ui_still_t st;
    memset(&st, 0, sizeof st);
    still_px_key[0] = 0;                                 // still_px holds this picture now, not a still
    if (ui_live->art(id, still_px, STILL_MAX_PX, &st) != 0 || st.w <= 0 || st.h <= 0 || (long)st.w * st.h > STILL_MAX_PX) {
        tc_miss(key, 10000);
        return 0;
    }
    for (int i = 0; i < st.w * st.h; i++) still_px[i] |= 0xFF000000u;
    struct pin_image im = { still_px, st.w, st.h };
    return tc_add(key, im, rounded ? (float)TK_RADIUS_LG / 384 : 0, rounded ? 512 : 1024, 0);
}

// Where each suspended game's card was drawn this frame: the morph's small end.
static struct { char id[72]; float x, y, w, h; long frame;
                float sx, sy, sw, sh, sr; int whole; } live_cards[16];   // as drawn (the focus scale applied); whole = nothing clips it
static int direct_card;
static void live_card_texture(const char *id, float x, float y, float w, float h);
static void live_card_note(const char *id, float x, float y, float w, float h)
{
    if (!id || !susp_of(id)) return;
    int k = -1;
    for (int i = 0; i < 16; i++) {
        if (!strcmp(live_cards[i].id, id)) { k = i; break; }
        if (k < 0 && live_cards[i].frame < frame_no - 1) k = i;
    }
    if (k < 0) return;
    if (live_cards[k].frame == frame_no && !strcmp(live_cards[k].id, id)) return;   // the first one drawn (the shelf) wins
    snprintf(live_cards[k].id, sizeof live_cards[k].id, "%s", id);
    live_cards[k].x = x; live_cards[k].y = y; live_cards[k].w = w; live_cards[k].h = h;
    live_cards[k].frame = frame_no;
    // where it really is on the screen: the focused card is drawn larger, about its middle
    float s = 1, cx = x + w / 2, cy = y + h / 2;
    if (nfx > 0) {
        const fx_t *f = &fxs[nfx - 1 < 4 ? nfx - 1 : 3];
        if (f->on) { s = f->s; cx = f->x + f->w / 2; cy = f->y + f->h / 2; }
    }
    float X = cx + (x - cx) * s, Y = cy + (y - cy) * s, Wd = w * s, Hd = h * s;
    live_cards[k].sx = X; live_cards[k].sy = Y; live_cards[k].sw = Wd; live_cards[k].sh = Hd; live_cards[k].sr = TK_RADIUS_LG * s;
    int whole = X >= 0 && Y >= 0 && X + Wd <= W && Y + Hd <= H;
    if (whole && nclip > 0 && nclip <= 4) {
        const int *c = clip_stack[nclip - 1];
        whole = X >= c[0] && Y >= c[1] && X + Wd <= c[0] + c[2] && Y + Hd <= c[1] + c[3];
    }
    live_cards[k].whole = whole;
    if ((!whole || !direct_card) && X < W && Y < H && X + Wd > 0 && Y + Hd > 0)
        live_card_texture(id, x, y, w, h);
}

static int art_visible(float x,float y,float w,float h)
{
    if (x+w<=0 || x>=W || y+h<=0 || y>=H) return 0;
    if (nclip>0 && nclip<=4) {
        const int *c=clip_stack[nclip-1];
        if (x+w<=c[0] || x>=c[0]+c[2] || y+h<=c[1] || y>=c[1]+c[3]) return 0;
    }
    return 1;
}
// Art that has just arrived fades in over its placeholder (ART_FADE_MS)
// instead of popping; art already in the cache is drawn at once.
#define ART_FADE_MS 160
static float art_in(const tce_t *e)
{
    long d = now_ms - e->made;
    return !e->made || d < 0 || d >= ART_FADE_MS ? 1.0f : (float)d / ART_FADE_MS;
}
static ucol fade_tint(ucol c, float k) { return (c & 0xFFFFFFu) | (ucol)((float)(c >> 24) * k + 0.5f) << 24; }
static void card_art(const char *id, float x, float y, float w, float h, const char *title, ucol tint)
{
    if (!art_visible(x,y,w,h)) return;
    const tce_t *e = still_art(id, 1);               // suspended: where it stopped
    if (e) { ugfx_image(&e->t, x, y, w, h, tint); return; }
    e = any_art(id, PIN_ART_CARD);
    if (e) {
        float k = art_in(e);
        if (k < 1) art_placeholder(x, y, w, h, TK_RADIUS_LG, title, tint);
        ugfx_image(&e->t, x, y, w, h, fade_tint(tint, k));
        return;
    }
    if ((e = kept_art(id, 1))) { ugfx_image_cover(&e->t, x, y, w, h, e->aspect, tint); return; }   // no art: its kept screenshot
    art_placeholder(x, y, w, h, TK_RADIUS_LG, title, tint);
}
static void cover_art(const char *id, float x, float y, float w, float h, const char *title, ucol tint)
{
    if (!art_visible(x,y,w,h)) return;
    const tce_t *e = any_art(id, PIN_ART_COVER);
    if (e) {
        float k = art_in(e);
        if (k < 1) art_placeholder(x, y, w, h, TK_RADIUS_LG, title, tint);
        ugfx_image(&e->t, x, y, w, h, fade_tint(tint, k));
        return;
    }
    if ((e = any_art(id, PIN_ART_CARD))) { ugfx_image_cover(&e->t, x, y, w, h, e->aspect, tint); return; }   // 4a fallback
    if ((e = kept_art(id, 1))) { ugfx_image_cover(&e->t, x, y, w, h, e->aspect, tint); return; }      // no art: its kept screenshot
    art_placeholder(x, y, w, h, TK_RADIUS_LG, title, tint);
}

// Game logo (max 640x220, DS), else the title in display type. Returns the height used.
static float game_logo(const char *id, const char *title, float x, float y, float maxw, float maxh, float a)
{
    const tce_t *e = id ? any_art(id, PIN_ART_LOGO) : 0;
    if (e) {
        float lw = maxw, lh = maxw / e->aspect;
        if (lh > maxh) { lh = maxh; lw = maxh * e->aspect; }
        ugfx_image(&e->t, x, y, lw, lh, ucol_a(TK_WHITE, a));
        return lh;
    }
    ugfx_text_fit(UI_FONT_DISPLAY, x, y, ucol_a(INK, a), title, maxw);
    return ugfx_line(UI_FONT_DISPLAY);
}

// Hero art across (x, y, w, h): hero, else the card cropped, else a placeholder.
// Developer measurement (perfmode in the dashboard's saves, read every 2 s
// in developer mode): bits switch layers off to see what each costs.
// 1 the glass cards' panels, 2 the fades (hero, tail, top bar, bottom), 4 the hero art.
static int perf_mode;
static void hero_art(const char *id, const char *title, float x, float y, float w, float h, float a)
{
    if (perf_mode & 4) return;
    const tce_t *e = id ? still_art(id, 0) : 0;     // suspended: where it stopped
    if (!e && id) e = any_art(id, PIN_ART_HERO);
    if (!e && id) e = any_art(id, PIN_ART_CARD);
    if (!e && id) e = kept_art(id, 0);              // no art: its kept screenshot
    if (e) {
        float k = a * art_in(e);
        if (ugfx_pre_draw == bg_draw_all && e->t.opaque && k >= 1 && x <= 0 && x + w >= W && ugfx_plain()) {
            ugfx_pre_draw = 0;                            // the first draw, opaque across: the background only around it
            ugfx_image_cover(&e->t, x, y, w, h, e->aspect, TK_WHITE);
            bg_draw_except(ceilf(y), floorf(y + h));
            return;
        }
        ugfx_image_cover(&e->t, x, y, w, h, e->aspect, ucol_a(TK_WHITE, k));
        return;
    }
    if (id) {
        ugfx_rect(x, y, w, h, ucol_a(TK_GRAPHITE, a));
        ucol c = title_col(title);
        ugfx_glow(x + w * 0.66f, y + h * 0.3f, w * 0.12f, h * 0.3f, h * 0.15f, h * 0.4f, ucol_a(ucol_mix(TK_GRAPHITE, c, 0.6f), a * 0.7f));
    }
}
// .ps-art-fade: void from the left (to 0 at 62%) and from the bottom (to 0 at 40%).
static void art_fade(float x, float y, float w, float h)
{
    if (perf_mode & 2) return;
    ucol v = TK_VOID, v85 = ucol_a(TK_VOID, 0.85f), v0 = CLEAR(TK_VOID);
    ugfx_rect_hgrad(x, y, w * 0.28f, h, v, v85);
    ugfx_rect_hgrad(x + w * 0.28f, y, w * 0.34f, h, v85, v0);
    // eased (0 -> 25% -> 70% -> 100%), so the art melts rather than stops
    ugfx_rect_grad(x, y + h * 0.5f, w, h * 0.2f, v0, ucol_a(v, 0.25f));
    ugfx_rect_grad(x, y + h * 0.7f, w, h * 0.17f, ucol_a(v, 0.25f), ucol_a(v, 0.7f));
    ugfx_rect_grad(x, y + h * 0.87f, w, h * 0.13f + 1, ucol_a(v, 0.7f), v);
    if (th_light && y <= 0) ugfx_rect_grad(x, y, w, 200, ucol_a(v, 0.84f), v0);   // light: the top bar's text sits on the light fade
}
// ---- The selected item's hero as the page's background (James, 2026-12-13):
// whenever the focused thing is a game, cart or app (or a system on Carts) that
// has art, its hero fills the screen, 16:9 cover-scaled with the top right kept
// (the SDK hero art guide: wider art loses its left side, taller art its
// bottom), darkened under the left and the bottom where the page's text is,
// and crossfading when it changes. It replaces the old top bands (Home 700,
// detail pages 600). It is the frame's first draw: opaque, it stands in for
// the background (no extra full-screen pass, hero_cover); without art the
// normal background shows.
// Keys: "i<id>" an installed or store item, "f<format>" a system.
// A page names its default (a detail page: its item) and/or follows the focus:
// card_open and the Carts system tiles note what is focused (bgh_note), and the
// next frame shows it. The last one stays while the focus is elsewhere on the
// same page (tabs, chips, a toolbar); a new page starts from its default.
static char bgh_next[80];               // noted while drawing this frame
static char bgh_pick[80];               // shown on this page
static int bgh_place = -1;
static void bgh_note(char kind, const char *id)
{
    if (id && id[0]) snprintf(bgh_next, sizeof bgh_next, "%c%s", kind, id);
}
static const tce_t *bgh_tex(const char *key)
{
    if (!key || !key[0]) return 0;
    const char *id = key + 1;
    const tce_t *e;
    if (key[0] == 'f') return (e = fmt_art(id, PIN_ART_HERO)) ? e : fmt_art(id, PIN_ART_CARD);
    if ((e = still_art(id, 0))) return e;               // suspended: where it stopped
    if ((e = any_art(id, PIN_ART_HERO))) return e;
    if ((e = any_art(id, PIN_ART_CARD))) return e;
    if ((e = kept_art(id, 0))) return e;
    int gi = game_index(id);
    if (gi < 0 || !games[gi].format[0]) return 0;
    const struct pin_app_info *g = &games[gi];
    e = engine_art(g->format, g->engine_id, PIN_ART_HERO);
    return e ? e : engine_art(g->format, g->engine_id, PIN_ART_CARD);
}
// One full-screen picture at alpha a; the first, opaque one replaces the background.
static void hero_cover(const tce_t *e, float a)
{
    if ((perf_mode & 4) || a <= 0.004f) return;
    a *= art_in(e);
    if (ugfx_pre_draw == bg_draw_all && e->t.opaque && a >= 1 && ugfx_plain()) {
        ugfx_pre_draw = 0;                              // nothing of the background shows: not drawn at all
        ugfx_image_cover_at(&e->t, 0, 0, (float)W, (float)H, e->aspect, 1, 0, TK_WHITE);
        return;
    }
    ugfx_image_cover_at(&e->t, 0, 0, (float)W, (float)H, e->aspect, 1, 0, ucol_a(TK_WHITE, a));
}
// The darkening: Home's art_fade spread over the screen. From the left (void
// to 85% by 28% of the width, clear by 62%) and from the bottom (clear at 40%
// of the height, 85% at the bottom); on light themes the top bar's band too.
static void hero_scrim(float a)
{
    if ((perf_mode & 2) || a <= 0.004f) return;
    ucol v = TK_VOID, v0 = CLEAR(TK_VOID);
    float w = (float)W, h = (float)H;
    ugfx_rect_hgrad(0, 0, w * 0.28f, h, ucol_a(v, a), ucol_a(v, 0.85f * a));
    ugfx_rect_hgrad(w * 0.28f, 0, w * 0.34f, h, ucol_a(v, 0.85f * a), v0);
    ugfx_rect_grad(0, h * 0.4f, w, h * 0.3f, v0, ucol_a(v, 0.45f * a));
    ugfx_rect_grad(0, h * 0.7f, w, h * 0.3f + 1, ucol_a(v, 0.45f * a), ucol_a(v, 0.85f * a));
    if (th_light) ugfx_rect_grad(0, 0, w, 200, ucol_a(v, 0.84f * a), v0);
}
static page_t *top_page(void);
static int bg_place(void)                         // which page is drawn: a new one starts from its default
{
    page_t *p = top_page();
    return npages * 64 + screen + (p ? p->type * 4096 : 0);
}
// place: which page this is (a new one starts from def); def: its own item, or
// 0; follow: the focused card's item replaces it. Returns 1 if a hero is shown.
static int bg_hero(int place, const char *def, int follow)
{
    static char cur[80], prev[80];
    static long t0;
    if (place != bgh_place) {
        bgh_place = place;
        snprintf(bgh_pick, sizeof bgh_pick, "%s", def ? def : "");
        bgh_next[0] = 0;
    }
    if (follow && bgh_next[0]) snprintf(bgh_pick, sizeof bgh_pick, "%s", bgh_next);
    else if (!follow && def) snprintf(bgh_pick, sizeof bgh_pick, "%s", def);
    bgh_next[0] = 0;
    if (strcmp(cur, bgh_pick)) {
        snprintf(prev, sizeof prev, "%s", cur);
        snprintf(cur, sizeof cur, "%s", bgh_pick);
        t0 = now_ms;
    }
    float ht = reduce_motion || !prev[0] ? 1 : bez((now_ms - t0) / (float)TK_MOTION_HERO);
    const tce_t *ec = bgh_tex(cur), *ep = ht < 1 ? bgh_tex(prev) : 0;
    float shown = 0;
    if (ec && ep) { hero_cover(ep, 1); hero_cover(ec, ht); shown = 1; }
    else if (ec) { shown = prev[0] ? ht : 1; hero_cover(ec, shown); }     // from no art: fades in over the background
    else if (ep) { shown = 1 - ht; hero_cover(ep, shown); }               // to no art: fades out
    hero_scrim(shown);
    if (shown > 0) ugfx_art_backdrop();
    return shown > 0;
}

// Mask the corners of (x,y,w,h) to radius r with the background colour (for
// art without baked corners, e.g. a hero inside a radius-xl panel).
static void round_corners(float x, float y, float w, float h, float r, ucol bg)
{
    ugfx_rrect_line(x - r, y - r, w + 2 * r, h + 2 * r, 2 * r, r + 1, bg);
}

// .ps-tile: 16:9 card art, radius-lg, shadow-tile; optional shade + title
// inside and badges top-left. Returns the item state.
// Cards: the artwork alone (user: nothing drawn on it but the focus glow);
// title, system, state and tags go in card_info() below it.
// Shared artwork geometry and control for game collections (apps keep their cards).
static float game_art_height(float w) { return w * (games_covers ? 1.5f : 9.0f / 16); }
// Grids of cards (Games, Carts, a system's page, Apps, the Store, the library):
// 20 px between two cards' panels across and down (James, 2026-12-13: the same
// both ways, 10 px more than before). The card's glass reaches CARD_PAD (7)
// past its art on each side, so the art is 20 + 2 * 7 apart across.
#define CARD_COL_GAP (20 + 2 * 7)
// Columns for a grid that had `want` across the content width: fewer, bigger
// cards rather than smaller ones than the old 24 px gap gave (James: fewer
// cards on the screen is fine; the tiles are never shrunk).
static int grid_cols(int want)
{
    float avail = (float)W - 2 * SX, was = (avail - (want - 1) * TK_SPACE_3) / want;
    while (want > 1 && (avail - (want - 1) * CARD_COL_GAP) / want < was) want--;
    return want;
}
static int game_columns(int cards) { return grid_cols(games_covers ? 6 : cards); }
static float game_view_switch(float y)
{
    const char *lab = games_covers ? "Covers" : "Cards";
    // Fixed width prevents the control moving when its label changes.
    float w = 184, x = (float)W - SX - w;
    int f = focusable(69, x, y, w, 52, 26, 0);
    ugfx_rrect(x, y, w, 52, 26, INK);
    ugfx_icon(games_covers ? UI_ICON_FOLDER_PLUS : UI_ICON_TV, x + 20, y + 14, 24, TK_VOID);
    ugfx_text(UI_FONT_BODY_BOLD, x + 56, vc(UI_FONT_BODY_BOLD, y, 52), TK_VOID, lab);
    fx_end();
    if (f == 2) {
        games_covers = !games_covers;
        if (prefs_write() != 0 && ui_store_write)
            toast(TO_WARN, UI_ICON_ALERT, "View changed", "Could not save this preference. Try again.");
    }
    return x;
}
#define CARD_INFO_H 92               // card_info's height under the art
// A state badge (installed, update, downloading, suspended, sideloaded, in
// library, engine, needs...) is shown as an icon; the rest (age rating, store,
// new/free) as text on the muted line.
static int badge_is_state(const badge_t *b)
{
    return b->icon == UI_ICON_CHECK || b->icon == UI_ICON_UPDATE || b->icon == UI_ICON_DOWNLOAD || b->icon == UI_ICON_PAUSE ||
           b->icon == UI_ICON_CLOUD || b->icon == UI_ICON_CODE || b->icon == UI_ICON_ALERT;
}
// Info under a card's art: the system's icon (format given: emulated games,
// store games of a system), the title with the state icons on its right, and
// a muted line (l1, then text badges and, without a system icon, the system's
// name). Returns the x where the text column starts.
static int card_shadow;   // 1: the text sits on a see-through game card: a soft shadow keeps it readable
static float card_reserve;          // the open card's bottom line: px kept free on the right for the wordmark
static int card_meta_bottom;        // 1: card_info's muted line is the card's bottom line
static struct { float x, w, line_y; const char *fmt, *name, *engine; } card_cur;   // the open card's wordmark
static float card_info(float x, float y, float w, const char *title, const char *l1,
                       const badge_t *b, int nb, const char *format, const char *format_name)
{
    y += 14;
    float tx = x;
    int sys_named = 0;
    // the engine's wordmark at the card's bottom right (card_close) is enough: no icon here too (James, 12-13)
    if (format && format[0] && !(card_cur.fmt && card_cur.fmt[0])) {
        const tce_t *e = engine_art(format, card_cur.engine, PIN_ART_ICON);
        if (e) {
            float is = 64;
            ugfx_image(&e->t, x, y, is, is, TK_WHITE);
            tx += is + 16;
        } else sys_named = format_name && format_name[0];
    }
    // state icons, right-aligned on the title line
    float rx = x + w;
    for (int i = nb - 1; i >= 0; i--) {
        if (!b[i].text || !badge_is_state(&b[i])) continue;
        ucol c = b[i].kind == BD_INSTALLED ? TK_SUCCESS : b[i].kind == BD_UPDATE ? TK_INFO :
                 b[i].icon == UI_ICON_ALERT ? TK_WARNING : b[i].icon == UI_ICON_DOWNLOAD ? TK_RASPBERRY_LIGHT : MUTED;
        rx -= 28;
        ugfx_icon(b[i].icon, rx, y + 4, 28, c);
        const char *pc = strrchr(b[i].text, ' ');                       // "Downloading 42%": the figure too
        if (b[i].icon == UI_ICON_DOWNLOAD && pc && strchr(pc, '%')) {
            ugfx_tnum(1);
            float pw = ugfx_text_w(UI_FONT_META_BOLD, pc + 1);
            rx -= pw + 6;
            ugfx_text(UI_FONT_META_BOLD, rx, y + 5, TK_RASPBERRY_LIGHT, pc + 1);
            ugfx_tnum(0);
        }
        rx -= 10;
    }
    if (card_shadow) ugfx_text_fit(UI_FONT_TAB, tx + 1, y + 5, ucol_a(TK_VOID, 0.55f), title, rx - tx - 4);
    ugfx_text_fit(UI_FONT_TAB, tx, y + 3, INK, title, rx - tx - 4);
    char line[192];
    int n = snprintf(line, sizeof line, "%s", sys_named ? format_name : "");
    for (int i = 0; i < nb && n < (int)sizeof line - 1; i++)       // "from <bridge>" first: it must not be the part cut off
        if (b[i].text && b[i].icon == UI_ICON_LINK)
            n += snprintf(line + n, sizeof line - (size_t)n, "%s%s", n ? " \xC2\xB7 " : "", b[i].text);
    if (l1 && l1[0] && n < (int)sizeof line - 1) n += snprintf(line + n, sizeof line - (size_t)n, "%s%s", n ? " \xC2\xB7 " : "", l1);
    for (int i = 0; i < nb && n < (int)sizeof line - 1; i++)
        if (b[i].text && !badge_is_state(&b[i]) && b[i].icon != UI_ICON_GAMEPAD && b[i].icon != UI_ICON_LINK)
            n += snprintf(line + n, sizeof line - (size_t)n, "%s%s", n ? " \xC2\xB7 " : "", b[i].text);
    float lw = x + w - tx - (card_shadow && card_meta_bottom ? card_reserve : 0);   // (a card's wordmark on the right)
    if (line[0] && card_shadow) ugfx_text_fit(UI_FONT_META, tx + 1, y + 38, ucol_a(TK_VOID, 0.5f), line, lw);
    if (line[0]) ugfx_text_fit(UI_FONT_META, tx, y + 36, MUTED, line, lw);
    return tx;
}
// THE card for a game or an app, on every page (Home, Games, Carts, a
// system's page, Apps, the Store, the library, screen savers), so they
// cannot drift apart: one glass card (USURF_CARD: a faint frosted white and
// the rim, never blurred, so a big library costs a rounded rect per tile)
// round the art and its text. The card is the focusable: the focus ring,
// glow and scale-up take the whole card. card_open() draws the card and the
// art and opens the focus scope; the page draws its text (card_info, with
// text shadows on); card_close() adds a cart's engine wordmark and closes
// the scope. The wordmark (format passed to card_open; 0 for none, e.g. on
// Carts where the heading has it) sits in the card's bottom-right corner,
// right-aligned on the bottom text line; card_reserve is the width that
// line's text leaves free for it.
// Grids leave a 20 px gap between cards both ways: columns CARD_COL_GAP apart,
// rows CARD_ROW_GAP (+ extra) under the art.
static int test_card_panels, test_cart_badges;   // drawn last frame (host tours)
static int test_cards_off;                         // host tours: 1 = draw neither (to time them)
#define CARD_PAD 7
#define CARD_ROW_GAP 122   // row pitch past the art: CARD_INFO_H + 2 * CARD_PAD - 4 + 20 px between cards
#define HOME_LINE2 30      // Home cards: a third line (the category) under card_info's two
#define STORE_LINE2 34     // Store cards: the stars / age / size line
static float card_art_h(float w, int covers) { return w * (covers ? 1.5f : 9.0f / 16); }
static void cart_badge(float x, float y, float w, float h, const char *format, const char *format_name, const char *engine);
// Host tours: the art's rect of the card asked about (ui_test_card_art), as laid out last frame
// (the focusable is the whole card, art and text).
static int test_art_id = -1, ntest_art;
static float test_art[4];
static void test_art_note(int id, float x, float y, float w, int covers)
{
    if (id != test_art_id) return;
    test_art[0] = x; test_art[1] = y; test_art[2] = w; test_art[3] = w * (covers ? 1.5f : 9.0f / 16);
    ntest_art = 1;
}
// The card's rect for (x, y, w): the art's.
static void card_rect(float x, float y, float w, int covers, float extra, float *cx, float *cy, float *cw, float *ch)
{
    *cx = x - CARD_PAD; *cy = y - CARD_PAD; *cw = w + 2 * CARD_PAD;
    *ch = card_art_h(w, covers) + CARD_INFO_H + extra + CARD_PAD - 4 + CARD_PAD;
}
// Off screen: just the focusable, the same rect.
static int card_item(int id, float x, float y, float w, int covers, float extra)
{
    float cx, cy, cw, ch;
    card_rect(x, y, w, covers, extra, &cx, &cy, &cw, &ch);
    test_art_note(id, x, y, w, covers);
    return item(id, cx, cy, cw, ch, TK_RADIUS_LG + CARD_PAD / 2);
}
#define CARD_MARK_H 24   // the engine wordmark's height (was 18; the only engine mark on a card since 12-13)
// The wordmark's size for `format` (the engine's art, else its name in small bold).
static float card_mark_w(const char *format, const char *name, float maxw, const tce_t **logo)
{
    *logo = 0;
    if (!format || !format[0] || test_cards_off) return 0;
    const tce_t *l = engine_art(format, card_cur.engine, PIN_ART_LOGO);
    if (l) { *logo = l; return fminf(CARD_MARK_H * l->aspect, maxw); }
    const char *t = name && name[0] ? name : format;
    return fminf(ugfx_text_w(UI_FONT_CAPTION_BOLD, t), maxw);
}
// The art card_art / cover_art will draw at full size (ugfx_image over the
// whole rect), when it is fully faded in: its opaque rows let the card's glass
// leave out what the art covers (ugfx_surface_hole).
static void card_art_hole(const char *gid, int covers, float x, float y, float w, float h)
{
    if (!gid || !art_visible(x, y, w, h)) return;
    const tce_t *e = covers ? any_art(gid, PIN_ART_COVER) : still_art(gid, 1);
    if (!e && !covers) e = any_art(gid, PIN_ART_CARD);
    if (!e || art_in(e) < 1 || !(e->t.op1 > e->t.op0) || ugfx_alpha() < 1) return;
    ugfx_surface_hole(ceilf(x) + 1, ceilf(y + e->t.op0 * h) + 4, floorf(x + w) - 1, floorf(y + e->t.op1 * h) - 4);
}
static int card_open(int id, float x, float y, float w, const char *gid, const char *title, int covers, float extra,
                     const char *mark, const char *mark_name)
{
    float cx, cy, cw, ch, r = TK_RADIUS_LG + CARD_PAD / 2, h = card_art_h(w, covers);
    const tce_t *lg;
    int gi = gid && gid[0] ? game_index(gid) : -1;
    card_cur.engine = gi >= 0 ? games[gi].engine_id : 0;
    card_cur.x = x; card_cur.w = w; card_cur.fmt = mark; card_cur.name = mark_name;
    card_cur.line_y = y + h + 14 + (extra > 0 ? 66 : 36);               // the bottom text line's top
    float mw = card_mark_w(mark, mark_name, w * 0.35f, &lg);
    card_reserve = mw > 0 ? mw + 14 : 0;
    card_meta_bottom = extra <= 0;
    card_rect(x, y, w, covers, extra, &cx, &cy, &cw, &ch);
    int f = focusable(id, cx, cy, cw, ch, r, 0);
    if (f) bgh_note('i', gid);                                          // the page's background shows it next frame
    test_art_note(id, x, y, w, covers);
    if (!test_cards_off && !(perf_mode & 1)) { card_art_hole(gid, covers, x, y, w, h); ugfx_surface(cx, cy, cw, ch, r, USURF_CARD, TK_GRAPHITE); test_card_panels++; }
    ugfx_glow(x, y + TK_SHADOW_TILE_Y, w, h, TK_RADIUS_LG, TK_SHADOW_TILE_BLUR / 2.0f, TK_SHADOW_TILE_COLOR);
    if (covers) {
        cover_art(gid, x, y, w, h, title, TK_WHITE);
        live_card_note(gid, x, y + (h - w * 9 / 16) / 2, w, w * 9 / 16);     // a 16:9 picture: the middle of the cover
    } else {
        card_art(gid, x, y, w, h, title, TK_WHITE);
        live_card_note(gid, x, y, w, h);
    }
    card_shadow = 1;
    return f;
}
static void card_close(void)
{
    card_shadow = 0;
    const tce_t *l;
    float mw = card_mark_w(card_cur.fmt, card_cur.name, card_cur.w * 0.35f, &l);
    if (mw > 0) {
        float rx = card_cur.x + card_cur.w, ly = card_cur.line_y, lh = ugfx_line(UI_FONT_META);
        if (l) {
            float h = mw / l->aspect;
            system_wordmark_halo(l, rx - mw, ly + (lh - h) / 2, mw, h, TK_VOID);
        } else {
            const char *t = card_cur.name && card_cur.name[0] ? card_cur.name : card_cur.fmt;
            ugfx_text_fit(UI_FONT_CAPTION_BOLD, rx - mw, vc(UI_FONT_CAPTION_BOLD, ly, lh), MUTED, t, mw);
        }
        test_cart_badges++;
    }
    card_reserve = 0; card_meta_bottom = 0; card_cur.fmt = 0;
    fx_end();
}
// The engine a cart runs on, as a small badge in the tile's bottom-right
// corner: the system's wordmark (as in the Carts jump list), else its name.
// The pill is nearly opaque with a faint rim, and the wordmark's halo on it
// is always dark, so a white wordmark reads over any art (Doom's status bar).
static void cart_pill(float px, float py, float pw, float ph)
{
    ugfx_rrect(px, py, pw, ph, ph / 2, ucol_a(TK_VOID, 0.9f));
    ugfx_rrect_line(px, py, pw, ph, ph / 2, 1.5f, ucol_a(TK_WHITE, 0.22f));
}
static void cart_badge(float x, float y, float w, float h, const char *format, const char *format_name, const char *engine)
{
    if (!format || !format[0] || test_cards_off) return;
    const tce_t *l = engine_art(format, engine, PIN_ART_LOGO);
    float ph = 40, pad = 12, py = y + h - ph - 10;
    if (l) {
        float lh = 22, lw = lh * l->aspect;
        if (lw > w * 0.4f) { lw = w * 0.4f; lh = lw / l->aspect; }
        float pw = lw + 2 * pad, px = x + w - pw - 10;
        cart_pill(px, py, pw, ph);
        system_wordmark_halo(l, px + pad, py + (ph - lh) / 2, lw, lh, TK_VOID);
    } else {
        const char *t = format_name && format_name[0] ? format_name : format;
        float tw = fminf(ugfx_text_w(UI_FONT_META_BOLD, t), w * 0.5f), pw = tw + 2 * pad, px = x + w - pw - 10;
        cart_pill(px, py, pw, ph);
        ugfx_text_fit(UI_FONT_META_BOLD, px + pad, vc(UI_FONT_META_BOLD, py, ph), INK, t, tw);
    }
    test_cart_badges++;
}
int ui_test_cards(int what) { if (what >= 2) test_cards_off = what == 3; return what == 1 ? test_cart_badges : test_card_panels; }   // 0 panels, 1 badges; 2/3 on/off
// .ps-tile-meta under a tile: bold title (26/32) and up to two muted lines (20/26).
static void tile_meta(float x, float y, float w, const char *title, const char *l1, const char *l2)
{
    y += 14;
    ugfx_text_fit(UI_FONT_TAB, x, y + 3, INK, title, w);
    if (l1) ugfx_text_fit(UI_FONT_META, x, y + 36, MUTED, l1, w);
    if (l2) ugfx_text_fit(UI_FONT_META, x, y + 66, MUTED, l2, w);
}

// .ps-shelf-h: "Title <small>note</small>" on one baseline.
static void shelf_head(float x, float y, const char *t, const char *small)
{
    float w = ugfx_text(UI_FONT_SHELF, x, y, INK, t);
    if (small && small[0]) ugfx_text(UI_FONT_META, x + w + 18, y + 9, MUTED, small);
}

// .ps-stars: a star and the average in raspberry, count muted.
static float stars(float x, float y, int rating_x10, int count)
{
    char b[24];
    ugfx_icon(UI_ICON_STAR, x, y + 3, 18, TK_FOCUS);
    snprintf(b, sizeof b, "%d.%d", rating_x10 / 10, rating_x10 % 10);
    float w = 24 + ugfx_text(UI_FONT_META_BOLD, x + 24, y, TK_FOCUS, b);
    if (count > 0) {
        snprintf(b, sizeof b, " (%d)", count);
        w += ugfx_text(UI_FONT_META, x + w, y, MUTED, b);
    }
    return w;
}

static float row_reserve;        // width kept free on the right of the next row() (its control)
// .ps-row: carbon, radius-md, main text + small line, value on the right.
// id 0 = information only (not focusable).
static int row(int id, float x, float y, float w, float h, int icon, ucol icol, const char *main, ucol mcol,
               const char *small, const char *val)
{
    int f = id ? focusable(id, x, y, w, h, TK_RADIUS_MD, 1) : 0;
    ugfx_surface(x, y, w, h, TK_RADIUS_MD, USURF_ROW, TK_CARBON);
    float tx = x + 28;
    if (icon >= 0) { ugfx_icon(icon, tx, y + (h - 28) / 2, 28, icol); tx += 28 + TK_SPACE_3; }
    float vw = val ? ugfx_text_w(UI_FONT_ROW, val) : 0;
    float mw = w - (tx - x) - 28 - (vw ? vw + TK_SPACE_3 : 0) - row_reserve;
    row_reserve = 0;
    if (small && small[0]) {
        float th = ugfx_line(UI_FONT_ROW) + ugfx_line(UI_FONT_META);
        float ty = y + (h - th) / 2;
        ugfx_text_fit(UI_FONT_ROW, tx, ty, mcol, main, mw);
        ugfx_text_fit(UI_FONT_META, tx, ty + ugfx_line(UI_FONT_ROW), MUTED, small, mw);
    } else ugfx_text_fit(UI_FONT_ROW, tx, vc(UI_FONT_ROW, y, h), mcol, main, mw);
    if (val) text_r(UI_FONT_ROW, x + w - 28, vc(UI_FONT_ROW, y, h), MUTED, val);
    if (id) fx_end();
    return f;
}

// ---- widget toolkit for setting lists (Settings, and the engines' declarative
// overlay tab later, 6d): button = button()/row(), info line = row(id 0),
// plus toggle, choice, slider and save-state slots below. Each returns
// nonzero when the value changed (or the slot was chosen).

// .ps-toggle: 88x48 pill, slate / raspberry-core with a light outline, 36px knob.
static void toggle_switch(float x, float y, int on, float k)
{
    ugfx_rrect(x, y, 88, 48, 24, on ? TK_RASPBERRY_CORE : TK_SLATE);
    ugfx_rrect_line(x, y, 88, 48, 24, 2, on ? TK_RASPBERRY_LIGHT : TK_SLATE);
    float kx = x + 6 + 40 * k;
    ugfx_circle(kx + 18, y + 24, 18, on ? thm.on_acc : MUTED);
}
static int toggle_row(int id, float x, float y, float w, float h, const char *main, const char *small, int *on)
{
    row_reserve = 88 + TK_SPACE_3;
    int f = row(id, x, y, w, h, -1, 0, main, INK, small, 0);
    int ch = f == 2;
    if (ch) *on = !*on;
    float s = 1 + (TK_FOCUS_SCALE_ROW - 1) * focus_k(id);       // the row is scaled about its centre
    ugfx_push_scale(x + w / 2, y + h / 2, s);
    toggle_switch(x + w - 28 - 88, y + (h - 48) / 2, *on, *on ? 1 : 0);
    ugfx_pop();
    return ch;
}
// A text field row: the value in a field on the right. Enter types; Enter
// again (or moving away) keeps it, Esc (or an empty field) puts the old
// one back. 1 = a new value was kept.
static int txt_esc;              // the last typing ended with Esc
static int was_id;               // text_row being typed into (until it has seen the end)
static int text_row(int id, float x, float y, float w, float h, const char *main, const char *small, char *buf, int cap)
{
    static char old[96];
    float fw = 360, fh = 56;
    row_reserve = fw + TK_SPACE_3;
    int f = row(id, x, y, w, h, -1, 0, main, INK, small, 0);
    int on = text_active && txt_buf == buf;
    if (f == 2 && !on) {
        snprintf(old, sizeof old, "%s", buf);
        text_active = 1; txt_buf = buf; txt_cap = cap < (int)sizeof old ? cap : (int)sizeof old; txt_esc = 0;
        on = 1; was_id = id;
    }
    if (!f && on) { text_active = 0; on = 0; }
    int ch = 0;
    if (was_id == id && !on) {                     // typing ended
        was_id = 0;
        if (txt_esc || !buf[0]) snprintf(buf, (size_t)cap, "%s", old);
        else ch = strcmp(buf, old) != 0;
    }
    float s = 1 + (TK_FOCUS_SCALE_ROW - 1) * focus_k(id);
    ugfx_push_scale(x + w / 2, y + h / 2, s);
    float fx = x + w - 28 - fw, fy = y + (h - fh) / 2;
    ugfx_rrect(fx, fy, fw, fh, fh / 2, TK_GRAPHITE);
    ugfx_rrect_line(fx, fy, fw, fh, fh / 2, 2, on ? TK_RASPBERRY_LIGHT : TK_SLATE);
    ugfx_icon(UI_ICON_KEYBOARD, fx + 20, fy + 16, 24, MUTED);
    float qw = ugfx_text_fit(UI_FONT_BODY, fx + 58, vc(UI_FONT_BODY, fy, fh), buf[0] ? INK : MUTED, buf[0] || on ? buf : "Press Enter to type", fw - 80);
    if (on && ((now_ms / 500) & 1)) ugfx_rect(fx + 60 + (buf[0] ? qw : 0), fy + 14, 2, 28, TK_RASPBERRY_LIGHT);
    ugfx_pop();
    return ch;
}
// Choice: the value between chevrons; Enter steps to the next value. With
// lr (overlay lists) Left/Right step too.
static int choice_row_ex(int id, float x, float y, float w, float h, const char *main, const char *small,
                         const char *const *vals, int n, int *cur, int lr)
{
    if (n <= 0) return 0;
    take_lr = lr;
    row_reserve = ugfx_text_w(UI_FONT_BODY_BOLD, vals[*cur]) + 24 + 10 + 24 + 10 + TK_SPACE_3;
    int f = row(id, x, y, w, h, -1, 0, main, INK, small, 0);
    int old = *cur;
    float rx = x + w - 28, lcx = rx - 24 - 10 - ugfx_text_w(UI_FONT_BODY_BOLD, vals[*cur]) - 10 - 12;
    if (f == 2) *cur = (*cur + (ptr_click && ptr_x < lcx + 18 && ptr_x > lcx - 40 ? n - 1 : 1)) % n;   // click on <: back
    if (f && lr && adj) *cur = (*cur + adj + n) % n;
    float s = 1 + (TK_FOCUS_SCALE_ROW - 1) * focus_k(id);
    ugfx_push_scale(x + w / 2, y + h / 2, s);
    const char *v = vals[*cur];
    float vw = ugfx_text_w(UI_FONT_BODY_BOLD, v);
    ucol cc = n > 1 ? (f ? TK_RASPBERRY_LIGHT : MUTED) : CLEAR(MUTED);
    ugfx_icon_rot(UI_ICON_CHEVRON, rx - 12, y + h / 2, 24, 0, cc);
    ugfx_text(UI_FONT_BODY_BOLD, rx - 24 - 10 - vw, vc(UI_FONT_BODY_BOLD, y, h), INK, v);
    ugfx_icon_rot(UI_ICON_CHEVRON, rx - 24 - 10 - vw - 10 - 12, y + h / 2, 24, 3.14159265f, cc);
    ugfx_pop();
    return *cur != old;
}
static int choice_row(int id, float x, float y, float w, float h, const char *main, const char *small,
                      const char *const *vals, int n, int *cur)
{
    return choice_row_ex(id, x, y, w, h, main, small, vals, n, cur, 0);
}
// Slider: Left/Right change the value in steps; the track uses .ps-bar.
static const char *slider_unit = "";     // shown after a slider_row's value ("%"): set round the call
static int slider_row(int id, float x, float y, float w, float h, const char *main, int *val, int lo, int hi, int step)
{
    take_lr = 1;
    row_reserve = fminf(420, w * 0.4f) + 64 + TK_SPACE_3;
    int f = row(id, x, y, w, h, -1, 0, main, INK, 0, 0);
    int old = *val;
    if (f && adj) *val = (int)clampf((float)(*val + adj * step), (float)lo, (float)hi);
    float tw = fminf(420, w * 0.4f), tx = x + w - 28 - 64 - tw;
    // the mouse: press on the track (or anywhere on the row) and drag
    if (f && ptr_click && ptr_y >= y && ptr_y < y + h && ptr_x >= tx - 24) ptr_drag = id;
    if (ptr_drag == id && !(ptr_held & 1)) ptr_drag = 0;
    if (f && ptr_drag == id && hi > lo) {
        float u = clampf((ptr_x - tx) / tw, 0, 1) * (hi - lo) / step;
        *val = (int)clampf((float)(lo + (int)(u + 0.5f) * step), (float)lo, (float)hi);
    }
    float s = 1 + (TK_FOCUS_SCALE_ROW - 1) * focus_k(id);
    ugfx_push_scale(x + w / 2, y + h / 2, s);
    bar(tx, y + h / 2 - 7, tw, 14, hi > lo ? (*val - lo) * 1000 / (hi - lo) : 0, BAR_BRAND);
    char b[16];
    snprintf(b, sizeof b, "%d%s", *val, slider_unit);
    ugfx_tnum(1);
    text_r(UI_FONT_BODY_BOLD, x + w - 28, vc(UI_FONT_BODY_BOLD, y, h), INK, b);
    ugfx_tnum(0);
    ugfx_pop();
    return *val != old;
}
// Save-state slots: 16:9 thumbnails (or an empty slot) with a name and time.
typedef struct { const utex *thumb; const char *name, *when; } slot_t;
static int slot_list(int id0, float x, float y, float w, const slot_t *sl, int n)
{
    float gap = TK_SPACE_3, sw = 288, sh = sw * 9 / 16;
    int cols = (int)((w + gap) / (sw + gap)), chosen = -1;
    if (cols < 1) cols = 1;
    for (int i = 0; i < n; i++) {
        float sx = x + (i % cols) * (sw + gap), sy = y + (i / cols) * (sh + 84);
        int f = focusable(id0 + i, sx, sy, sw, sh, TK_RADIUS_MD, 0);
        if (sl[i].thumb && sl[i].thumb->id) ugfx_image(sl[i].thumb, sx, sy, sw, sh, TK_WHITE);
        else {
            ugfx_rrect(sx, sy, sw, sh, TK_RADIUS_MD, TK_GRAPHITE);
            ugfx_rrect_line(sx, sy, sw, sh, TK_RADIUS_MD, 2, TK_SLATE);
            ugfx_icon(UI_ICON_PLUS, sx + sw / 2 - 18, sy + sh / 2 - 18, 36, MUTED);
        }
        fx_end();
        ugfx_text_fit(UI_FONT_TAB, sx, sy + sh + 12, INK, sl[i].name, sw);
        if (sl[i].when) ugfx_text_fit(UI_FONT_META, sx, sy + sh + 46, MUTED, sl[i].when, sw);
        if (f == 2) chosen = i;
    }
    return chosen;
}

// Icon in a rounded box (dialogs, summary cards, empty states, toasts).
static void icon_box(float x, float y, float s, float r, ucol bg, int icon, float is, ucol fg)
{
    ugfx_rrect(x, y, s, s, r, bg);
    ugfx_icon(icon, x + (s - is) / 2, y + (s - is) / 2, is, fg);
}

// Empty state: icon box, title-2, body-lg; returns y below it.
static float empty_state(float x, float y, float w, int icon, ucol ic, const char *title, const char *body)
{
    icon_box(x, y, 88, TK_RADIUS_LG, TK_GRAPHITE, icon, 48, ic);
    y += 88 + TK_SPACE_4;
    ugfx_text_fit(UI_FONT_TITLE_2, x, y, INK, title, w);
    y += ugfx_line(UI_FONT_TITLE_2) + TK_SPACE_1;
    if (body) y += ugfx_text_wrap(UI_FONT_BODY_LG, x, y, MUTED, body, w, 3) * ugfx_line(UI_FONT_BODY_LG);
    return y + TK_SPACE_4;
}

// ------------------------------------------------------------------ navigation helpers
static void go_screen(int s)
{
    if (s == screen && !npages) return;
    const item_t *ff = find_item(pit, npit, focus);
    if (focus && !want_tabs && cur_zone != 0 && ff && ff->zone != 0) scr_focus[screen] = focus;   // never a tab (Down from the tab bar would stay on it)
    screen = s;
    npages = 0;
    trans_t0 = now_ms;
    text_active = 0;
}

static void push_page(int type, const char *id)
{
    if (npages >= MAXPAGES) return;
    page_t *p = &pages[npages++];
    memset(p, 0, sizeof *p);
    p->type = type;
    if (id) snprintf(p->id, sizeof p->id, "%s", id);
    p->focus = focus;
    focus = 0;
    trans_t0 = now_ms;
    text_active = 0;
}

static void pop_page(void)
{
    if (!npages) return;
    npages--;
    focus = pages[npages].focus;
    trans_t0 = now_ms;
}

static page_t *top_page(void) { return npages ? &pages[npages - 1] : 0; }

static void keep_visible(float *target, float top, float bottom, float view_top, float view_bot)
{
    if (scroll_hold) return;
    float margin = ui_scale == 100 ? 40 : clampf((view_bot - view_top - (bottom - top)) / 2, 0, 40);
    if (top - *target < view_top + margin) *target = top - view_top - margin;
    if (bottom - *target > view_bot - margin) *target = bottom - view_bot + margin;
    if (*target < 0) *target = 0;
}

// A focusable first row is not necessarily the top of its scroll panel:
// restore the title/wordmark above it, rather than merely revealing the row.
// Fixed sidebars and mouse hover are not part of the scrolled content.
static void restore_panel_top(float *target, float min_x)
{
    if (scroll_hold || dlg != DLG_NONE) return;
    const item_t *f = find_item(it, nit, focus);
    if (!f || f->zone != 1 || f->x < min_x) return;
    for (int i = 0; i < nit; i++)
        if (it[i].zone == 1 && it[i].id && it[i].x >= min_x && it[i].y < f->y - 1)
            return;
    *target = 0;
}

#include "ui_list.h"
#include "ui_textbox.h"
static unsigned frame_pressed;           // this frame's key presses (draw_frame), for the lists

// ------------------------------------------------------------------ launching
static void resume_id(const char *gid, const char *gtitle);
static void resume_now(const char *gid, const char *gtitle);

// ---- the morph between a suspended game's card and the whole screen (ui_morph.h)
static struct {
    int on, dir;                 // dir +1: card -> screen, then the game resumes; -1: screen -> card
    long t0;                     // -1 = starts at the first frame it is drawn
    char id[72], title[64];
    int view;                    // the kernel shows the game's own picture under a hole in our plane
    int live;                    // ... and the game is still running: the picture moves (ui_live->view = 2)
    int min_w, min_h;            // ... no smaller than this
    int alpha;                   // our plane is presented with per-pixel alpha
    int done, frames;
    long first_ms, last_ms;      // closing: the clock starts when our frames come steadily (the shell has
    int fast, steady;            // just been loaded and its first frames stall on artwork)
    ui_mrect_t rect;             // last drawn (tests)
    float k;
    float cpu_sum, cpu_max;      // CPU per frame while it runs (ms; the log line)
    int cpu_n;
    float place_max;             // the longest place call (ms)
} morph;
void (*ui_log_hook)(const char *line);
static int lrun_morphing(const char *id) { return morph.on && morph.live && !strcmp(morph.id, id); }
static void morph_note(const char *what)
{
    if (!ui_log_hook) return;
    char b[160];
    snprintf(b, sizeof b, "dashboard: morph %s: %d f %ld ms cpu %.1f/%.1f pl %.1f %s %s%s", morph.dir > 0 ? "open" : "close",
        morph.frames, morph.first_ms ? now_ms - morph.first_ms : 0, morph.cpu_n ? morph.cpu_sum / morph.cpu_n : 0.0f,
        morph.cpu_max, morph.place_max, what, morph.id, morph.live ? " (running)" : "");
    ui_log_hook(b);
}
static int morph_plane_alpha(int on)
{
    if (!ui_live || !ui_live->plane_alpha) return -1;
    int r = ui_live->plane_alpha(on);
    if (r == 0) morph.alpha = on;
    return r;
}
static void morph_view_off(void)
{
    if (morph.view && ui_live && ui_live->place) ui_live->place(0, 0, 0, 0, 0);
    if (morph.alpha) morph_plane_alpha(0);
    morph.view = 0;
}

// ---- a game that keeps running under the dashboard: its card is a window
// onto its live picture (the kernel places the game's planes under ours).
// The card's artwork (the still of the moment it went under) is drawn as
// ever; at the end of the frame a hole is cut where the card is, when the
// card is whole on a plain screen. Anything else (a page, a dialog, a
// screen change, a card half off the screen) shows the still.
static struct {
    int on;
    char id[72];
    int min_w, min_h;
    int shown;                   // the view is placed this frame
    int rx, ry, rw, rh;          // the last rectangle
    long same_ms;                // ... and since when it has not changed (0 = not shown)
    long check_ms;
    int frames;                  // frames the window was open (tests)
} lrun;
// Alternate textures so an outstanding submission never reads a surface
// while the GPU resolves the next frame. Reuse the current texture on a hit.
static struct {
    utex tex[2];
    uint64_t serial;
    int width, radius, front, drawn, textured;
} stream;

static void stream_drop(void)
{
    for (int i = 0; i < 2; i++) ugfx_tex_free(&stream.tex[i]);
    memset(&stream, 0, sizeof stream);
}

static const utex *game_texture(const char *id, int w, int radius)
{
    if (!lrun.on || morph.on || !ui_live || !ui_live->resolve_texture || !id || strcmp(lrun.id, id)) return 0;
    if (stream.drawn == frame_no && stream.textured) return &stream.tex[stream.front];
    int h = w * 9 / 16;
    if (w != stream.width) {
        stream_drop();
        stream.width = w;
    }
    if (radius != stream.radius) { stream.serial = 0; stream.radius = radius; }
    int next = stream.front ^ 1;
    utex *t = &stream.tex[next];
    if (!t->id && ugfx_stream_name(t, w, h)) return 0;
    int rc = ui_live->resolve_texture(t->id, w, h, radius, &stream.serial);
    if (rc < 0) return 0;
    if (!rc) {
        t->opaque = radius == 0;
        t->op0 = (float)(radius + 2) / h;
        t->op1 = 1.0f - t->op0;
        stream.front = next;
    }
    if (lrun.shown) morph_plane_alpha(0);
    lrun.shown = 0;
    stream.drawn = frame_no;
    stream.textured = 1;
    return &stream.tex[stream.front];
}

static void live_card_texture(const char *id, float x, float y, float w, float h)
{
    if (w <= 0 || h <= 0) return;
    int tw = w <= 480 ? 480 : 960;
    int r = (int)(TK_RADIUS_LG * tw / w + 0.5f);
    const utex *t = game_texture(id, tw, r > tw/4 ? tw/4 : r);
    if (t) ugfx_image(t, x, y, w, h, TK_WHITE);
}

static void lrun_hide(void)
{
    if (!lrun.shown && !stream.textured) return;
    stream.textured = 0;
    lrun.shown = 0;
    lrun.same_ms = 0;
    if (ui_live && ui_live->place) ui_live->place(0, 0, 0, 0, 0);
    morph_plane_alpha(0);
}
static void lrun_stop(void) { lrun_hide(); lrun.on = 0; stream_drop(); }
static int lrun_morphing(const char *id);
static int lrun_is(const char *id) { return id && ((lrun.on && !strcmp(lrun.id, id)) || lrun_morphing(id)); }   // `id` runs on under the dashboard
static void lrun_start(const char *id)
{
    int mw = 0, mh = 0;
    if (!ui_live || !ui_live->view || !ui_live->place || !ui_live->plane_alpha || ui_live->view(id, &mw, &mh) != 2) return;
    memset(&lrun, 0, sizeof lrun);
    lrun.on = 1;
    snprintf(lrun.id, sizeof lrun.id, "%s", id);
    lrun.min_w = mw; lrun.min_h = mh;
    lrun.check_ms = now_ms;
}
// Last thing of the frame but the pointer and the morph.
static void lrun_draw(int plain)
{
    if (!lrun.on) return;
    if (now_ms - lrun.check_ms >= 500) {                 // it may have ended by itself, or been frozen
        lrun.check_ms = now_ms;
        int mw = 0, mh = 0;
        if (ui_live->view(lrun.id, &mw, &mh) != 2) { lrun_stop(); susl_refresh(1); return; }
        lrun.min_w = mw; lrun.min_h = mh;
    }
    if (morph.on) { lrun.shown = 0; lrun.same_ms = 0; return; }   // the morph has the view
    if (stream.textured && stream.drawn == frame_no) { lrun.frames++; return; }
    int k = -1;
    for (int i = 0; i < 16 && k < 0; i++)
        if (live_cards[i].frame == frame_no && !strcmp(live_cards[i].id, lrun.id)) k = i;
    if (!plain || k < 0 || !live_cards[k].whole) { lrun_hide(); return; }
    int x = (int)(live_cards[k].sx + 0.5f), y = (int)(live_cards[k].sy + 0.5f);
    int w = (int)(live_cards[k].sw + 0.5f), h = (int)(live_cards[k].sh + 0.5f);
    if (w < lrun.min_w || h < lrun.min_h || x < 0 || y < 0 || x + w > W || y + h > H) { lrun_hide(); return; }
    if (!(lrun.same_ms && x == lrun.rx && y == lrun.ry && w == lrun.rw && h == lrun.rh)) lrun.same_ms = now_ms ? now_ms : 1;
    lrun.rx = x; lrun.ry = y; lrun.rw = w; lrun.rh = h;
    // at rest (the card has not moved for a moment): the game may render that small
    if (ui_live->place(x, y, w, h, now_ms - lrun.same_ms >= 200) != 0 || morph_plane_alpha(1) != 0) { lrun_hide(); return; }
    stream.textured = 0;
    lrun.shown = 1;
    lrun.frames++;
    ugfx_noclip();
    ugfx_set_alpha(1);
    ugfx_hole((float)x, (float)y, (float)w, (float)h, live_cards[k].sr);
}
int ui_test_live_run(int r[4], int *frames)
{
    if (!lrun.on) return 0;
    if (r) { r[0] = lrun.rx; r[1] = lrun.ry; r[2] = lrun.rw; r[3] = lrun.rh; }
    if (frames) *frames = lrun.frames;
    return lrun.shown ? 2 : stream.textured ? 3 : 1;
}
// 1 = started. Not with reduce motion, and not without a picture to show.
static int morph_start(const char *id, const char *title, int dir)
{
    if (morph.on || reduce_motion || !ui_live) return 0;
    const ui_susp_t *s = susp_of(id);
    if (!s) return 0;
    int view = 0, mw = 0, mh = 0;
    if (s->in_ram == 1 && ui_live->view && ui_live->place && ui_live->plane_alpha) view = ui_live->view(id, &mw, &mh);
    else if (ui_log_hook) { char l[96]; snprintf(l, sizeof l, "dashboard: morph %s: not in memory (%d)", id, s->in_ram); ui_log_hook(l); }
    if (view < 0) view = 0;
    if (!view && !still_art_ex(id, 0, 1)) return 0;
    memset(&morph, 0, sizeof morph);
    morph.live = view == 2;
    if (view) view = 1;
    morph.on = 1; morph.dir = dir; morph.t0 = -1;
    if (dir < 0) { morph.k = 1; morph.rect = (ui_mrect_t){ 0, 0, W, H }; }   // until its first frame is drawn it covers the screen (the resident dashboard starts it mid-frame)
    snprintf(morph.id, sizeof morph.id, "%s", id);
    snprintf(morph.title, sizeof morph.title, "%s", title ? title : "");
    morph.view = view; morph.min_w = mw; morph.min_h = mh;
    if (view && morph_plane_alpha(1) != 0) {
        morph.view = 0;
        if (ui_log_hook) ui_log_hook("dashboard: morph: no plane alpha, the still instead");
    }
    if (!morph.view && !still_art_ex(id, 0, 1)) { morph.on = 0; return 0; }
    return 1;
}
static ui_mrect_t morph_card(void)
{
    for (int i = 0; i < 16; i++)
        if (live_cards[i].frame == frame_no && !strcmp(live_cards[i].id, morph.id) &&
            live_cards[i].x + live_cards[i].w > 0 && live_cards[i].x < W && live_cards[i].y + live_cards[i].h > 0 && live_cards[i].y < H)
            return (ui_mrect_t){ live_cards[i].sx, live_cards[i].sy, live_cards[i].sw, live_cards[i].sh };   // as drawn (the focused card is larger)
    // its card is not on this screen (a details page): the first place of Home's shelf
    return (ui_mrect_t){ SX, 588 + 40 + TK_SPACE_3, 384, 216 };
}
// Over everything but the pointer. The dashboard behind dims as the picture grows.
static void morph_draw(void)
{
    if (!morph.on) return;
    if (morph.t0 < 0) { morph.t0 = now_ms; morph.first_ms = now_ms ? now_ms : 1; }
    if (morph.dir < 0 && !morph.steady) {
        // whole screen until two frames in a row came on time (at most 1.5 s)
        morph.fast = morph.last_ms && now_ms - morph.last_ms <= 34 ? morph.fast + 1 : 0;
        if (morph.fast >= 2 || now_ms - morph.first_ms > 1500) morph.steady = 1;
        morph.t0 = now_ms;
    }
    morph.last_ms = now_ms;
    long ms = now_ms - morph.t0;
    float k = ui_morph_open(ms, morph.dir, 0);
    ui_mrect_t r = ui_morph_rect(morph_card(), W, H, k, morph.view ? morph.min_w : 0, morph.view ? morph.min_h : 0);
    float rad = ui_morph_radius(TK_RADIUS_LG, k);
    const tce_t *st = 0;
    uint64_t pt0 = ui_clock_us ? ui_clock_us() : 0;
    int pr = morph.view ? ui_live->place((int)r.x, (int)r.y, (int)r.w, (int)r.h, 0) : 0;
    if (pt0) { float pm = (float)(ui_clock_us() - pt0) / 1000.0f; if (pm > morph.place_max) morph.place_max = pm; }
    if (pr != 0) {                                     // the kernel can't: the still
        if (ui_log_hook) { char l[112]; snprintf(l, sizeof l, "dashboard: morph: place %d,%d %dx%d refused (%d), the still instead", (int)r.x, (int)r.y, (int)r.w, (int)r.h, pr); ui_log_hook(l); }
        morph_view_off();
    }
    if (!morph.view && !(st = still_art_ex(morph.id, 0, 1))) { morph.done = 1; return; }
    ugfx_noclip();
    ugfx_set_alpha(1);
    ugfx_rect(0, 0, (float)W, (float)H, ucol_a(TK_VOID, ui_morph_dim(k)));
    ugfx_glow(r.x, r.y + TK_SHADOW_TILE_Y, r.w, r.h, rad, TK_SHADOW_TILE_BLUR / 2.0f, TK_SHADOW_TILE_COLOR);
    ugfx_hole(r.x, r.y, r.w, r.h, rad);
    if (!morph.view) { ugfx_hole_image(&st->t, r.x, r.y, r.w, r.h); ugfx_hole_end(); }
    morph.rect = r; morph.k = k; morph.frames++;
    if (ui_morph_done(ms, morph.dir, 0)) morph.done = 1;
}
// After the frame: the end of a morph. Opening: the game takes the screen
// (resume_now does not come back when it works; the kernel keeps the picture
// up until the game's first frame).
static void morph_finish(void)
{
    if (!morph.on || !morph.done) return;
    char id[72], title[64];
    snprintf(id, sizeof id, "%s", morph.id);
    snprintf(title, sizeof title, "%s", morph.title);
    int dir = morph.dir, live = morph.live && morph.view;
    morph_note(morph.view ? "the game's picture" : "its still");
    morph.on = 0;
    if (dir > 0) {
        resume_now(id, title);
        // It did not resume: back to the dashboard. A resident dashboard also
        // gets here when the game is done; the closing morph that started in
        // the meantime keeps its view.
        if (!morph.on) morph_view_off();
    } else if (live) {
        // it is still running: its picture stays in its card (the view and
        // the alpha plane carry straight on, so nothing blinks)
        morph.view = 0; morph.alpha = 0;
        lrun_start(id);
        if (lrun.on) lrun.shown = 1;
        else { morph.view = 1; morph.alpha = 1; morph_view_off(); }
    } else morph_view_off();
}
void ui_live_returned(const char *id)
{
    if (!up || !id || !id[0]) return;
    refresh_games(); susl_refresh(1);
    int gi = game_index(id);
    if (!morph_start(id, gi >= 0 ? games[gi].title : id, -1)) {
        if (ui_log_hook) ui_log_hook(reduce_motion ? "dashboard: morph close: off (reduce motion)" : "dashboard: morph close: no picture to show");
        lrun_start(id);                  // straight to its live card
    }
}
int ui_live_morphing(void) { return morph.on; }
void ui_test_reduce_motion(int on) { reduce_motion = on; }
int ui_test_morph(float r[4], float *k, int *view)
{
    if (!morph.on) return 0;
    r[0] = morph.rect.x; r[1] = morph.rect.y; r[2] = morph.rect.w; r[3] = morph.rect.h;
    *k = morph.k; *view = morph.view;
    return 1;
}

// Handing the screen to a game and getting it back. Not resident: every
// GPU object is freed first and rebuilt if the call comes back (it failed,
// or a modal app ran and closed). Resident (ui_stay): nothing is freed; the
// call returns 1 when the game is done and the shell hook starts the way
// back at once. Either way the caller sees < 0 for a failure and 0 otherwise.
int ui_stay;
void (*ui_stay_returned)(void);
int (*ui_stay_set)(int on);
int ui_keep_games_running(void) { return keep_live; }
static void hand_over(void) { if (!ui_stay) ui_suspend(); }
static int handed_back(int r)
{
    if (!ui_stay) { ui_resume(); return r; }
    if (r > 0) {
        if (ui_log_hook) ui_log_hook("dashboard: back from the game, still loaded");
        if (ui_stay_returned) ui_stay_returned();
        return 0;
    }
    return r;
}

static int can_play_duo(int gi)
{
    return gi >= 0 && gi < ngames && games[gi].playable && games[gi].duo &&
           ui_duo_launch && !susp_of(games[gi].id);
}

static void choose_duo(int gi)
{
    snprintf(duo_id, sizeof duo_id, "%s", games[gi].id);
    open_dlg(DLG_DUO);
}

static float duo_button(int gi, int id, float x, float y)
{
    if (!can_play_duo(gi)) return x;
    if (button(id, x, y, "Play Duo", UI_ICON_GAMEPAD, BTN_GLASS) == 2) choose_duo(gi);
    return x + btn_w("Play Duo", UI_ICON_GAMEPAD, 0) + TK_SPACE_2;
}

static void launch_mode(int gi, int duo);
static void launch_game(int gi) { launch_mode(gi, 0); }

static void launch_mode(int gi, int duo)
{
    if (gi < 0 || gi >= ngames) return;
    if (duo && !can_play_duo(gi)) {
        toast(TO_WARN, UI_ICON_ALERT, "Duo unavailable", "Finish the current game first");
        return;
    }
    if (susp_of(games[gi].id)) { resume_id(games[gi].id, games[gi].title); return; }   // one snapshot per game: Play continues it
    char id[65], title[64];
    snprintf(id, sizeof id, "%s", games[gi].id);
    snprintf(title, sizeof title, "%s", games[gi].title);
    // The kernel's check first (rc9 PIN_LAUNCH_F_CHECK): a launch that can't
    // go ahead is explained without unloading the dashboard.
    int ck = ui_launch_check ? ui_launch_check(id) : 0, r;
    const char *why = 0;
    if (ck == 0) {
        snd(PIN_SHELL_SOUND_LAUNCH);
        hand_over();
        r = handed_back(duo ? ui_duo_launch(id, duo == 2) : pin_shell_launch(id));
        games_gen_seen = 0xFFFFFFFFu;
    } else {
        r = ck;
        why = ck == -4 ? "It isn\xE2\x80\x99t on the game card any more, or a file is missing."
            : ck == -2 ? "It needs an engine or a console update first."
            : ck == -11 ? "The console is busy starting something. Try again in a moment."
            : ck == -3 ? "It needs more memory than a game can have on this console."
            : ck == -1 || ck == -7 ? "Its files couldn\xE2\x80\x99t be read. Reinstalling it may help."
            : "It can\xE2\x80\x99t start right now.";
    }
    if (duo && r < 0) {
        snprintf(dlg_title, sizeof dlg_title, "Duo unavailable");
        snprintf(dlg_text, sizeof dlg_text, "%s", why ? why : "Quit the current game before starting a Duo session.");
        open_dlg(DLG_LAUNCH_ERR);
        return;
    }
    if (r == UI_E_NOSUSPEND) {               // the game in RAM can't be suspended: ask before quitting it
        struct pin_suspended sp;
        pin_shell_suspended(&sp);
        snprintf(sw_id, sizeof sw_id, "%s", id);
        snprintf(sw_title, sizeof sw_title, "%s", title);
        sw_resume = 0;
        snprintf(dlg_title, sizeof dlg_title, "%s can\xE2\x80\x99t be suspended", sp.present && sp.title[0] ? sp.title : "The game that\xE2\x80\x99s running");
        snprintf(dlg_text, sizeof dlg_text, "Quit it and start %s? Unsaved progress may be lost.", title);
        open_dlg(DLG_SWITCH);
        return;
    }
    if (r < 0) {
        snd(PIN_SHELL_SOUND_ERROR);
        snprintf(dlg_title, sizeof dlg_title, "%s %s", title, why ? "can\xE2\x80\x99t start" : "didn\xE2\x80\x99t start");
        snprintf(dlg_text, sizeof dlg_text, "%s", why ? why : pin_shell_launch_error());
        open_dlg(DLG_LAUNCH_ERR);
    }
}
// Apps: a modal app runs inside pin_shell_launch() over our frozen last
// frame and it returns when the app quits, so the GPU state must stay (no
// ui_suspend); a full-screen app unloads the shell like a game.
static void launch_app(const char *id, const char *title)
{
    snd(PIN_SHELL_SOUND_LAUNCH);
    int r = pin_shell_launch(id);
    games_gen_seen = 0xFFFFFFFFu;
    if (r < 0) {
        snd(PIN_SHELL_SOUND_ERROR);
        snprintf(dlg_title, sizeof dlg_title, "%s didn\xE2\x80\x99t start", title);
        snprintf(dlg_text, sizeof dlg_text, "%s", pin_shell_launch_error());
        open_dlg(DLG_LAUNCH_ERR);
    }
}
// "Your saves changed since you suspended": only for a game that is on the
// card. For the one held in memory the kernel's flag compares the save folder
// with an older copy of the game on the card (it was resumed from there and
// played on, and games write their settings as they stop), so it is set after
// every Home press though nothing else touched the saves (seen on v29 with
// Quake and Doom). What is in memory is the newest state there is.
// (Kernel: applife_suspend_list keeps the card entry's flag when it marks
// the entry in_ram; suspend_scan compares with the card header's digest.)
static int susp_saves_ask(const ui_susp_t *s) { return s && s->saves_changed && !s->in_ram; }
// The title of the game held in RAM (for "<game> can't be suspended").
static void ram_title(char *t, size_t n)
{
    const ui_susp_t *r = susp_ram();
    int g = r ? game_index(r->id) : -1;
    if (g >= 0) snprintf(t, n, "%s", games[g].title);
    else if (susp.present && susp.title[0]) snprintf(t, n, "%s", susp.title);
    else snprintf(t, n, "The game that\xE2\x80\x99s paused");
}
// Back into a suspended game: the one in RAM, or one on the card. A
// different game in RAM goes to the card first; if it can't (it opted out,
// no room), ask before quitting it (DLG_SWITCH, sw_resume).
static void resume_id(const char *gid, const char *gtitle)
{
    char id[65], title[64];
    snprintf(id, sizeof id, "%s", gid);
    snprintf(title, sizeof title, "%s", gtitle);
    const ui_susp_t *s = susp_of(id);
    if (susp_saves_ask(s) && strcmp(saves_ok_id, id)) {   // ask every time (the user's rule): resume or start from the newer saves
        snprintf(sw_id, sizeof sw_id, "%s", id);
        snprintf(sw_title, sizeof sw_title, "%s", title);
        snprintf(dlg_title, sizeof dlg_title, "Your saves changed since you suspended %s", title);
        snprintf(dlg_text, sizeof dlg_text, "Played it somewhere else? Resuming may overwrite the newer saves. "
                 "Discarding the suspend starts %s from those saves instead.", title);
        open_dlg(DLG_SAVES);
        return;
    }
    saves_ok_id[0] = 0;
    if (morph_start(id, title, 1)) return;                // its picture grows to the screen first; then resume_now()
    resume_now(id, title);
}
static void resume_now(const char *gid, const char *gtitle)
{
    char id[65], title[64];
    snprintf(id, sizeof id, "%s", gid);
    snprintf(title, sizeof title, "%s", gtitle);
    const ui_susp_t *s = susp_of(id);
    int by_id = ui_susp_calls && ui_susp_calls->resume_id && !(s && s->in_ram == -1);
    snd(PIN_SHELL_SOUND_LAUNCH);
    hand_over();
    int r = handed_back(by_id ? ui_susp_calls->resume_id(id) : pin_shell_resume());
    games_gen_seen = 0xFFFFFFFFu;
    susl_refresh(1);
    if (r == UI_E_NOSUSPEND) {
        char rt[64];
        ram_title(rt, sizeof rt);
        snprintf(sw_id, sizeof sw_id, "%s", id);
        snprintf(sw_title, sizeof sw_title, "%s", title);
        sw_resume = 1;
        snprintf(dlg_title, sizeof dlg_title, "%s can\xE2\x80\x99t be suspended", rt);
        snprintf(dlg_text, sizeof dlg_text, "Quit it and continue %s? Unsaved progress may be lost.", title);
        open_dlg(DLG_SWITCH);
    } else if (r < 0) {
        snd(PIN_SHELL_SOUND_ERROR);
        snprintf(dlg_title, sizeof dlg_title, "%s didn\xE2\x80\x99t continue", title);
        snprintf(dlg_text, sizeof dlg_text, "Its suspended state couldn\xE2\x80\x99t be loaded. You can start it again from its tile.");
        open_dlg(DLG_LAUNCH_ERR);
    }
}
// Quit a suspended game: the one the console calls suspended (in RAM, else
// its newest on the card) gets QUIT_REQUEST and its save window; another one
// on the card only has its snapshot, which is deleted.
static void quit_susp(const char *gid, const char *gtitle)
{
    char t[64];
    snprintf(t, sizeof t, "%s", gtitle);
    const ui_susp_t *s = susp_of(gid);
    int r;
    if (s && s->in_ram == 0 && strcmp(gid, susp.id) && ui_storage && ui_storage->clear_suspend) r = ui_storage->clear_suspend(gid);
    else r = pin_shell_quit_suspended();
    susl_refresh(1);
    games_gen_seen = 0xFFFFFFFFu;
    if (r == 0) toast(TO_INFO, UI_ICON_POWER, "Game closed", t);
    else toast(TO_WARN, UI_ICON_ALERT, "The game didn\xE2\x80\x99t close", "Try again in a moment.");
}
// ------------------------------------------------------------------ top bar
// Centred tabs, with space on the right for the clock and status icons.
#define EDGE_A 0.84f   // the top and bottom edge fades stop here (bottom_fade)
// Allow for all status icons so the tabs stay put as connections change.
// Keep the tab hit areas at least 56 logical pixels. On narrow layouts
// shed optional status fields before taking space from the active title.
static int status_mode(void)
{
    float spare = W - 2 * SX - (SCR_BUILTIN_N + natabs) * 62 - 146;
    return spare < 128 ? 0 : spare < 270 ? 1 : spare < 480 ? 2 : 3;
}
static float atab_status_w(void)
{
    int mode = status_mode();
    if (mode < 3) return mode == 2 ? 270 : mode == 1 ? 128 : 0;
    badge_t db = { BD_DANGER, UI_ICON_CODE, "DEV" };
    return ugfx_text_w(UI_FONT_TILE, "00:00") + 22 + badge_w(&db) + 22 + 3 * (28 + 22) + 22 + 12;
}
static float test_tabbar[3];     // last frame: the tab pill's x and width, the status' left (ui_test_tabs)
static void draw_tabs(void)
{
    static const int icons[SCR_BUILTIN_N] = {
        UI_ICON_HOME, UI_ICON_GAMEPAD, UI_ICON_CARTRIDGE, UI_ICON_APPS, UI_ICON_STORE, UI_ICON_SETTINGS
    };
    // Share one title slot across the bar. Moving between tabs never resizes
    // the glass or shifts the tabs outside the old and new selection.
    int count = SCR_BUILTIN_N + natabs;
    float label = 0;
    for (int i = 0; i < count; i++)
        label = fmaxf(label, ugfx_text_w(UI_FONT_TAB, scr_name(i)));
    float right = W - SX - atab_status_w();
    float room = right - SX - (count + 1) * 6;
    label = fminf(ceilf(label), clampf(room - count * 56 - 12, 0, 240));
    float slot = fminf(84, floorf((room - label - 12) / count));
    float total = 6 + count * (slot + 6) + 12 + label;
    float px = floorf(fminf((W - total) / 2, right - total)), py = BAR_CY - 34;
    test_tabbar[0] = px; test_tabbar[1] = total;
    ugfx_surface(px, py, total, 68, 34, USURF_BAR, GLASS);
    cur_zone = 0;
    float tx = px + 6;
    for (int pos = 0; pos < count; pos++) {
        int i = tab_at(pos), on = i == screen;
        int icon = i < SCR_BUILTIN_N ? icons[i] : atabs[i - SCR_ATAB0].icon;
        float w = slot + (on ? 12 + label : 0);
        int f = focusable(ID_TAB(i), tx, py + 6, w, 56, 28, 0);
        if (on) ugfx_surface(tx, py + 6, w, 56, 28, USURF_LIT, 0);
        float text = on ? fminf(label, ugfx_text_w(UI_FONT_TAB, scr_name(i))) : 0;
        float ix = tx + (w - 28 - (on ? 12 + text : 0)) / 2;
        ucol fg = on ? LIT_INK : f ? INK : MUTED;
        if (icon >= 0) ugfx_icon(icon, ix, BAR_CY - 14, 28, fg);
        else {     // App with no recognised icon: badge the first UTF-8 character.
            const char *name = scr_name(i);
            char initial[5] = { name[0] };
            for (int j = 1; j < 4 && ((unsigned char)name[j] & 0xC0) == 0x80; j++) initial[j] = name[j];
            ugfx_rrect_line(ix + 1, BAR_CY - 13, 26, 26, 7, 2, fg);
            text_c(UI_FONT_CAPTION_BOLD, ix + 14, vc(UI_FONT_CAPTION_BOLD, py + 6, 56), fg, initial);
        }
        if (on) ugfx_text_fit(UI_FONT_TAB, ix + 40, vc(UI_FONT_TAB, py + 6, 56), LIT_INK, scr_name(i), label);
        fx_end();
        tx += w + 6;
    }
    cur_zone = 1;
}
static void wifi_bars(float x, float y, float s, int rssi, ucol on);
static void draw_top_bar(int backdrop)
{
    stores_refresh();
    // Toast and dialog glass reuse the bar copy across the whole screen.
    ugfx_bar_strip(dlg == DLG_NONE && !ntoasts);
    if (perf_mode & 2) backdrop = 0;
    if (backdrop && ugfx_glass() == UGLASS_BLUR) {    // blurred glass: content shows through the bar
        // The bar's glass is taken from the content as it is, before the shade: shading first
        // left the glass with almost nothing to show. Above the bar nothing shows; beside it
        // content fades out as it goes up.
        float bt = BAR_CY - 34;
        ucol e = ucol_a(TK_VOID, EDGE_A);              // (see bottom_fade)
        ugfx_backdrop_now();
        ugfx_rect(0, 0, (float)W, bt, e);
        ugfx_rect_grad(0, bt, (float)W, CONTENT_TOP + 24 - bt, e, CLEAR(TK_VOID));
    } else if (backdrop == 1) {                       // over scrolled content: the background colour behind the bar
        ucol e = ucol_a(TK_VOID, EDGE_A);
        ugfx_rect(0, 0, (float)W, CONTENT_TOP, e);
        ugfx_rect_grad(0, CONTENT_TOP, (float)W, 24, e, CLEAR(TK_VOID));
    }
    if (!(backdrop && ugfx_glass() == UGLASS_BLUR))
        ugfx_backdrop_stale();                        // the bar's glass shows everything drawn so far
    struct pin_account ac;
    pin_shell_account(&ac); // cloud status remains in the dashboard status area

    draw_tabs();

    // status, right-aligned: clock, cloud (signed in), network, card. Shapes change with state.
    // With glass on it sits in a pill as wide as the status was in the last frame.
    static float status_left;
    int mode = status_mode();
    if (!mode) { status_left = 0; test_tabbar[2] = W - SX; return; }
    if (ugfx_glass() && status_left < W - SX && status_left >= test_tabbar[0] + test_tabbar[1] + 22)
        ugfx_surface(status_left - 22, BAR_CY - 28, (float)W - SX + 22 - (status_left - 22), 56, 28, USURF_BAR, GLASS);
    float rx = (float)W - SX;
    const char *progress = host.progress ? host.progress() : NULL;
    const char *status = progress ? progress : host.status ? host.status() : NULL;
    if (status && *status) {
        float sw = fminf(276, ugfx_text_w(UI_FONT_META_BOLD, status));
        if (mode == 3 && rx - sw - 18 - atab_status_w() >= test_tabbar[0] + test_tabbar[1]) {
            ugfx_text_fit(UI_FONT_META_BOLD, rx - sw, BAR_CY - ugfx_line(UI_FONT_META_BOLD)/2,
                          progress ? TK_RASPBERRY_LIGHT : INK, status, 276);
            rx -= sw + 18;
        }
    }
    int64_t t = pin_shell_time();
    if (mode >= 2 && t > 0) {
        char clk[8];
        snprintf(clk, sizeof clk, "%02d:%02d", (int)(t / 3600 % 24), (int)(t / 60 % 60));
        ugfx_tnum(1);
        rx -= text_r(UI_FONT_TILE, rx, BAR_CY - ugfx_line(UI_FONT_TILE) / 2, INK, clk) + 22;
        ugfx_tnum(0);
    }
    if (has_service(PIN_DASH_PAIRING)) {                // developer mode: a DEV badge (read once a second)
        static int dev_on;
        static long dev_t = -100000;
        if (now_ms - dev_t >= 1000) { struct pin_remote_info ri; pin_shell_remote(&ri); dev_on = ri.enabled; dev_t = now_ms; }
        if (dev_on && mode == 3) {
            badge_t db = { BD_DANGER, UI_ICON_CODE, "DEV" };
            float bw = badge_w(&db);
            badge(rx - bw, BAR_CY - 17, &db);
            rx -= bw + 22;
        }
    }
    if (has_service(PIN_DASH_NETWORK)) {
        struct pin_shell_net_info nt;
        pin_shell_net(&nt);
        int online = nt.state == PIN_NET_ONLINE;
        if (mode == 3 && ac.state == PIN_ACCT_SIGNED_IN) {
            ugfx_icon(online ? UI_ICON_CLOUD_CHECK : UI_ICON_CLOUD_OFF, rx - 28, BAR_CY - 14, 28, online ? TK_SUCCESS : MUTED);
            rx -= 28 + 22;
        }
        ui_net_link_t current_link = {0};
        if (online && ui_net_link && !ui_net_link(&current_link) && current_link.wifi)
            wifi_bars(rx - 28, BAR_CY - 14, 28, current_link.rssi_dbm, TK_SUCCESS);
        else ugfx_icon(online ? UI_ICON_WIRED : UI_ICON_OFFLINE, rx - 28, BAR_CY - 14, 28,
                  online ? TK_SUCCESS : nt.state == PIN_NET_CONNECTING ? TK_WARNING : MUTED);
        rx -= 28 + 22;
    }
    int cs = card_state();
    if (cs == PIN_CARD_BUSY) spinner(rx - 14, BAR_CY, 28, MUTED);
    else ugfx_icon(cs == PIN_CARD_NONE ? UI_ICON_CARD_MISSING : UI_ICON_CARD, rx - 28, BAR_CY - 14, 28,
                   cs == PIN_CARD_READY ? TK_SUCCESS : cs == PIN_CARD_NONE ? MUTED : cs == PIN_CARD_ERROR ? TK_ERROR : TK_WARNING);
    status_left = rx - 28;
    test_tabbar[2] = status_left - 22;
}

// ------------------------------------------------------------------ hint bar
// .ps-hints: right-aligned key caps + labels, a 72px band 18px above the bottom.
// The glyphs are the console's shared control hints (pin_hints.c, the SDK's
// runtime/libpin/pin_hints.c verbatim; docs/control-hints.md in the SDK):
// the same drawing as the mini-dash's and every app's that uses them.
typedef struct { const char *key, *label; } hint_t;
static int hint_pad, hint_style, hint_swap;   // the input used last (ui_input_t)

static void hb_rrect(void *u, float x, float y, float w, float h, float r, uint32_t c) { (void)u; if (r > 0) ugfx_rrect(x, y, w, h, r, c); else ugfx_rect(x, y, w, h, c); }
static void hb_ring(void *u, float x, float y, float w, float h, float r, float t, uint32_t c) { (void)u; ugfx_rrect_line(x, y, w, h, r, t, c); }
static float hb_text(void *u, int f, float x, float y, uint32_t c, const char *s) { (void)u; return ugfx_text(f == PIN_HINTS_FACE_KEY ? UI_FONT_KEY : UI_FONT_CAPTION, x, y, c, s); }
static float hb_text_w(void *u, int f, const char *s) { (void)u; return ugfx_text_w(f == PIN_HINTS_FACE_KEY ? UI_FONT_KEY : UI_FONT_CAPTION, s); }
static float hb_line(void *u, int f) { (void)u; return ugfx_line(f == PIN_HINTS_FACE_KEY ? UI_FONT_KEY : UI_FONT_CAPTION); }
static const struct pin_hints_draw hint_draw = { 0, hb_rrect, hb_ring, hb_text, hb_text_w, hb_line };
static void hint_ctx(struct pin_hints_ctx *cx)
{
    memset(cx, 0, sizeof *cx);
    pin_hints_style_default(&cx->style, 0);
    cx->style.slate = TK_SLATE; cx->style.ink = INK; cx->style.muted = MUTED;
    cx->style.face[0] = TK_SUCCESS; cx->style.face[1] = TK_ERROR; cx->style.face[2] = TK_INFO; cx->style.face[3] = TK_WARNING;
    cx->style.on_face = TK_ON_STATUS;
    cx->pad = hint_pad;
    cx->family = hint_style == UI_PAD_NINTENDO ? PIN_HINT_FAMILY_NINTENDO : hint_style == UI_PAD_PLAYSTATION ? PIN_HINT_FAMILY_PLAYSTATION
               : hint_style == UI_PAD_GENERIC ? PIN_HINT_FAMILY_GENERIC : PIN_HINT_FAMILY_XBOX;
    cx->swapped = hint_swap;
}
// What a keyboard key stands for on a pad (KEYS_ONLY: no pad equivalent,
// the hint is left out there). The arrows stay arrows.
static int hint_action(const char *k)
{
    if (!strcmp(k, "Enter")) return PIN_HINT_CONFIRM;
    if (!strcmp(k, "Esc")) return PIN_HINT_BACK;
    if (!strcmp(k, "I")) return PIN_HINT_X;
    if (!strcmp(k, "R")) return PIN_HINT_Y;
    if (!strcmp(k, "Tab")) return PIN_HINT_TABS;
    if (!strcmp(k, "\xE2\x86\x90\xE2\x86\x92")) return PIN_HINT_LEFT_RIGHT;
    if (!strcmp(k, "\xE2\x86\x91\xE2\x86\x93")) return PIN_HINT_UP_DOWN;
    return PIN_HINT_KEYS_ONLY;
}
static float draw_hints(const hint_t *h, int n)
{
    struct pin_hint ph[8];
    struct pin_hints_ctx cx;
    if (n > 8) n = 8;
    for (int i = 0; i < n; i++) ph[i] = (struct pin_hint){ hint_action(h[i].key), h[i].label, h[i].key };
    hint_ctx(&cx);
    float x = pin_hints_bar(&hint_draw, &cx, (float)W - SX, HINT_Y + TK_HINTBAR_H / 2.0f, ph, n, PIN_HINTS_RIGHT, 0);
    return x - PIN_HINTS_SEP;
}
static void draw_auto_games_status(float right)
{
    if (!auto_games_working) return;
    float w = fminf(480, right - SX);
    if (w < 200) return; // never cover the real input hints
    float y = HINT_Y + TK_HINTBAR_H / 2.0f - 19;
    ugfx_surface(SX, y, w, 38, 19, USURF_BAR, GLASS);
    ugfx_icon(UI_ICON_REFRESH, SX + 14, y + 9, 20, MUTED);
    float extra = auto_games_progress >= 0 ? 58 : 0;
    ugfx_text_fit(UI_FONT_META, SX + 44, vc(UI_FONT_META, y, 38), MUTED,
                  auto_games_text, w - 60 - extra);
    if (auto_games_progress >= 0) {
        char pct[12]; snprintf(pct, sizeof pct, "%d%%", auto_games_progress / 10);
        text_r(UI_FONT_META, SX + w - 16, vc(UI_FONT_META, y, 38), MUTED, pct);
    }
}
// The top and bottom edge fades: the theme's background colour, one flat
// colour that stops at EDGE_A, so what scrolls under the bars stays faintly seen.
static void bottom_fade(float h)
{
    if (perf_mode & 2) return;
    ucol e = ucol_a(TK_VOID, EDGE_A);
    ugfx_rect_grad(0, H - h, (float)W, h * 0.55f, CLEAR(TK_VOID), e);
    ugfx_rect(0, H - h * 0.45f, (float)W, h * 0.45f, e);
}

// ------------------------------------------------------------------ store data (Home + Store)
static char store_cat[32];
static char store_creator[48];
static int store_inited;
// Store results. The shell loads a list page by page (a bridged store can
// have thousands of items), so the table grows with it. sres_at[i] is the
// shell's result index of sres[i]: store bridges on offer ("type": "bridge")
// are not games and are kept apart, in sbr[].
#define SRES_MAX 4000
#define MAXBR 8
static struct pin_store_game *sres;
static int *sres_at, sres_cap;
static int nsres = -1;
static struct pin_store_game sbr[MAXBR];
static int sbr_at[MAXBR], nsbr;
static uint32_t store_gen_seen = 0xFFFFFFFFu;

static void store_refresh_(int force);
static void store_refresh(int force) { uint64_t t = pf_now(); store_refresh_(force); pf_add(PF_STORE, t); }
static void store_refresh_(int force)
{
    uint32_t g = pin_shell_store_generation();
    if (!force && g == store_gen_seen && nsres >= 0) return;
    int n = pin_shell_store_result_count();
    if (n < 0) { nsres = -1; return; }
    if (n > SRES_MAX) n = SRES_MAX;
    if (n + 1 > sres_cap) {
        int cap = n + 64;
        struct pin_store_game *a = realloc(sres, sizeof *a * (size_t)cap);
        if (a) sres = a;
        int *b = a ? realloc(sres_at, sizeof *b * (size_t)cap) : 0;
        if (b) { sres_at = b; sres_cap = cap; }
        if (n + 1 > sres_cap) { if (!sres_cap) { nsres = -1; return; } n = sres_cap - 1; }
    }
    store_gen_seen = g;
    nsres = nsbr = 0;
    for (int i = 0; i < n; i++) {
        if (pin_shell_store_result(i, &sres[nsres])) continue;
        if (!strcmp(sres[nsres].type, "bridge")) {
            if (nsbr < MAXBR) { sbr[nsbr] = sres[nsres]; sbr_at[nsbr++] = i; }
            continue;
        }
        sres_at[nsres++] = i;
    }
}
// ---- stores (7a): the list, how many are on, the Store's switcher
#define MAXS 16
static struct pin_store_info stores[MAXS];
static int nstores, nstores_on, store_pick = -1;      // store_pick: -1 = all enabled stores
static uint32_t stores_gen_seen = 0xFFFFFFFFu;
static int signin_store;                 // the store the sign-in page signs in to
static void store_apply_filter(void);
static void stores_refresh(void)         // the list (cheap; the generation also moves with browsing)
{
    uint32_t g = pin_shell_store_generation();
    if (g == stores_gen_seen) return;
    stores_gen_seen = g;
    nstores = nstores_on = 0;
    int n = pin_shell_store_count();
    for (int i = 0; i < n && nstores < MAXS; i++)
        if (pin_shell_store_info(i, &stores[nstores]) == 0) nstores_on += stores[nstores++].enabled;
    if (store_pick >= nstores || (store_pick >= 0 && !stores[store_pick].enabled)) { store_pick = -1; store_cat[0] = 0; store_apply_filter(); }
}
static int tile_in_bridge = -1;      // while the Store grid of one picked bridge is drawn: that store
static const char *store_name(int si) { return si >= 0 && si < nstores ? stores[si].name : ""; }
// Store Bridge: a store whose address is "bridge://<package id>" is an
// installed bridge - a script on this console that shows a section of
// someone else's catalogue, or a folder of the game card, as a store.
static const char *bridge_pkg(int si) { return si >= 0 && si < nstores && !strncmp(stores[si].url, "bridge://", 9) ? stores[si].url + 9 : 0; }
static int bridge_store(const char *pkg)
{
    for (int i = 0; i < nstores; i++) { const char *b = bridge_pkg(i); if (b && !strcmp(b, pkg)) return i; }
    return -1;
}
// The store of a store game: merged result i (sres), else the first result with that id.
static int store_of(const struct pin_store_game *s)
{
    int k = sres && s >= sres ? (int)(s - sres) : -1;
    if (k >= 0 && k < nsres) return pin_shell_store_result_store(sres_at[k]);
    k = s >= sbr ? (int)(s - sbr) : -1;
    if (k >= 0 && k < nsbr) return pin_shell_store_result_store(sbr_at[k]);
    for (int i = 0; i < nsres; i++) if (!strcmp(sres[i].id, s->id)) return pin_shell_store_result_store(sres_at[i]);
    for (int i = 0; i < nsbr; i++) if (!strcmp(sbr[i].id, s->id)) return pin_shell_store_result_store(sbr_at[i]);
    return -1;
}
// The store a game comes from, as a small badge when more than one store is on.
static int store_badge_add(const struct pin_store_game *s, badge_t *b, int n, int max)
{
    // the publisher's own version waiting for review, and dev-channel builds (developer mode): first
    if (s->pending || s->dev) {
        badge_t f[2];
        int k = 0;
        if (s->pending) f[k++] = (badge_t){ BD_PLAIN, UI_ICON_CLOCK, "Awaiting approval" };
        if (s->dev) f[k++] = (badge_t){ BD_DANGER, UI_ICON_CODE, "DEV" };
        if (k > max) k = max;
        int keep = n + k > max ? max - k : n;
        memmove(b + k, b, sizeof *b * (size_t)keep);
        memcpy(b, f, sizeof *b * (size_t)k);
        n = keep + k;
    }
    int si = store_of(s);
    const char *nm = store_name(si);
    if (bridge_pkg(si) && tile_in_bridge == si) return n;     // inside that bridge's own store its selected chip says it
    if (bridge_pkg(si) && nm[0]) {
        // where a bridged game really comes from is always said, first if space is short
        static char from[8][80];
        static int fk;
        fk = (fk + 1) & 7;
        snprintf(from[fk], sizeof from[0], "from %s", nm);
        if (n >= max && max > 0) n = max - 1;
        if (n < max) b[n++] = (badge_t){ BD_PLAIN, UI_ICON_LINK, from[fk] };
        return n;
    }
    if (nstores_on > 1 && nm[0] && n < max) b[n++] = (badge_t){ BD_PLAIN, UI_ICON_GLOBE, nm };
    return n;
}

static void store_apply_filter(void)
{
    pin_shell_store_browse_in(store_pick, search_q, store_cat, store_creator);
    nsres = -1;
    store_gen_seen = 0xFFFFFFFFu;
}
static int installed_version(const char *id)
{
    int gi = game_index(id);
    if (gi >= 0) return games[gi].version;
    for (int i = 0; i < nengines; i++) if (!strcmp(eng_id[i], id)) return eng_ver[i];
    for (int i = 0; i < napps; i++) if (!strcmp(apps[i].id, id)) return apps[i].version;   // apps and screen savers
    return -1;
}

// ------------------------------------------------------------------ web store commands (7b)
// "Install on" / "Play on" from a game page on the web store. The shell does
// the store side (device token, long-poll, signature and expiry checks); here
// an install is a normal background download with a notice and progress
// reports, a launch starts the game once nothing on screen is in the way.
const ui_web_t *ui_web;
int (*ui_launch_check)(const char *id);
#define MAXWC 8
static struct { ui_web_cmd_t c; int pct; long t; } wcs[MAXWC];
static int nwc;
static void web_report(const ui_web_cmd_t *c, int st, int pct, const char *detail) { ui_web->report(c->id, st, pct, detail ? detail : ""); }
static const char *web_dl_error(const char *e)
{
    if (strstr(e, "space") || strstr(e, "full")) return "no space on the card";
    if (strstr(e, "404") || strstr(e, "410")) return "not available from the store";
    return e[0] ? e : "download failed";
}
static void web_commands(void)
{
    if (!ui_web) return;
    ui_web_cmd_t c;
    while (nwc < MAXWC && ui_web->next(&c) == 1) {
        int dup = 0;
        for (int i = 0; i < nwc; i++) if (!strcmp(wcs[i].c.id, c.id)) dup = 1;
        if (dup) continue;
        web_report(&c, UI_WEBST_ACK, 0, 0);
        if (!c.title[0]) snprintf(c.title, sizeof c.title, "%s", c.game);
        if (c.action == UI_WEB_INSTALL) {
            int have = installed_version(c.game);
            if (have >= 0 && have >= c.version) { web_report(&c, UI_WEBST_INSTALLED, 100, "already installed"); continue; }
            if (card_state() != PIN_CARD_READY) { web_report(&c, UI_WEBST_FAILED, 0, "no game card ready"); continue; }
            if (store_request(c.game, have >= 0) != 0) {
                web_report(&c, UI_WEBST_FAILED, 0, "not available from the store");
                continue;
            }
            toast(TO_INFO, UI_ICON_DOWNLOAD, c.title, "Downloading, requested from the web");
        } else if (c.action != UI_WEB_LAUNCH) { web_report(&c, UI_WEBST_FAILED, 0, "unknown action"); continue; }
        wcs[nwc].c = c;
        wcs[nwc].pct = -1;
        wcs[nwc].t = now_ms;
        nwc++;
    }
    for (int i = nwc - 1; i >= 0; i--) {
        const ui_web_cmd_t *w = &wcs[i].c;
        int done = 0;
        if (ui_web->cancelled(w->id)) done = 1;
        else if (w->action == UI_WEB_INSTALL) {
            struct pin_dl_status ds;
            pin_shell_download_status(w->game, &ds);
            int pct = ds.state == PIN_DL_INSTALLING ? 90 + ds.progress * 9 / 1000 : ds.progress * 90 / 1000;   // download 0-90, install 90-99
            if (ds.state == PIN_DL_DONE) {
                web_report(w, UI_WEBST_INSTALLED, 100, 0);
                toast(TO_OK, UI_ICON_CHECK, w->title, "Installed, requested from the web");
                if (ui_web->hello) ui_web->hello();
                done = 1;
            } else if (ds.state == PIN_DL_FAILED) {
                web_report(w, UI_WEBST_FAILED, 0, web_dl_error(ds.error));
                done = 1;
            } else if (pct != wcs[i].pct && (pct >= wcs[i].pct + 5 || now_ms - wcs[i].t >= 2000)) {
                web_report(w, UI_WEBST_DOWNLOADING, pct, 0);   // about every 5 % or 2 s
                wcs[i].pct = pct;
                wcs[i].t = now_ms;
            }
        } else {
            int gi = game_index(w->game), ai = -1;
            for (int k = 0; k < napps; k++) if (!strcmp(apps[k].id, w->game)) ai = k;
            if (gi < 0 && ai < 0) { web_report(w, UI_WEBST_FAILED, 0, "not installed"); done = 1; }
            else if (gi >= 0 && !games[gi].playable) { web_report(w, UI_WEBST_FAILED, 0, "needs a console update"); done = 1; }
            else if (dlg == DLG_NONE && !text_active && card_state() != PIN_CARD_BUSY) {
                // the game's own launch path: a game that can't be suspended asks first (DLG_SWITCH).
                // With the kernel's check, "launched" is only sent when the launch will go ahead.
                int ck = ui_launch_check ? ui_launch_check(w->game) : 0;
                if (ck < 0 && ck != UI_E_NOSUSPEND) {
                    web_report(w, UI_WEBST_FAILED, 0, ck == -4 ? "not installed" : ck == -2 ? "needs a console update" : ck == -11 ? "the console is busy" : "can\xE2\x80\x99t start it");
                    wcs[i] = wcs[--nwc];
                    continue;
                }
                // a paused game that can't go to the card: the player decides at the console (DLG_SWITCH)
                const ui_susp_t *wss = susp_of(w->game);
                if (ck == UI_E_NOSUSPEND) web_report(w, UI_WEBST_BUSY, 0, "asking at the console: a paused game must quit first");
                else if (susp_saves_ask(wss)) web_report(w, UI_WEBST_BUSY, 0, "asking at the console: its saves changed since it was suspended");
                else web_report(w, UI_WEBST_LAUNCHED, 0, 0);
                char id[65], title[64];
                snprintf(id, sizeof id, "%s", w->game);
                snprintf(title, sizeof title, "%s", w->title);
                wcs[i] = wcs[--nwc];
                if (gi >= 0) launch_game(gi);
                else launch_app(id, title);
                return;
            }                                                    // else: once the dialog or text field is done
        }
        if (done) wcs[i] = wcs[--nwc];
    }
}
// An installed engine provides this format (6d).
static const struct pin_format_info *format_info(const char *f)
{
    for (int i = 0; i < nfmts; i++) if (!strcmp(fmts[i].format, f)) return &fmts[i];
    return 0;
}
static int needs_engine(const struct pin_store_game *s)
{
    return s->format[0] && strcmp(s->type, "engine") && !format_info(s->format);
}
// "Get an engine for NES": open the engine the store offers for the format.
static void push_page(int type, const char *id);
// The store is asked when the button is first pressed and the answer comes a
// little later (pin_shell_store_engine_for: 1 = loading). The press is kept
// while the button stays on screen: the page opens when the answer is there,
// and "none" is only said once the store has answered (or not, for 15 s).
static char eng_wait[33];                // the format a press is waiting for
static long eng_wait_t, eng_wait_seen;   // when it was pressed; the last frame its button was drawn
static void open_engine_for(const char *format)
{
    char id[65];
    int r = pin_shell_store_engine_for(format, id, sizeof id);
    if (r == 0) push_page(PG_STORE_GAME, id);
    else if (r == 1) { snprintf(eng_wait, sizeof eng_wait, "%s", format); eng_wait_t = now_ms; eng_wait_seen = frame_no; }
    else toast(TO_INFO, UI_ICON_ALERT, "No engine in the store yet", "Try again when the console is online");
}
// From the button, every frame it is drawn: 1 = a press is waiting for the store's answer.
static int engine_waiting(const char *format)
{
    if (!eng_wait[0]) return 0;
    if (frame_no - eng_wait_seen > 2) { eng_wait[0] = 0; return 0; }   // the player went elsewhere: forget the press
    if (strcmp(eng_wait, format)) return 0;
    eng_wait_seen = frame_no;
    char id[65];
    int r = pin_shell_store_engine_for(format, id, sizeof id);
    if (r == 1 && now_ms - eng_wait_t < 15000) return 1;
    eng_wait[0] = 0;
    if (r == 0) push_page(PG_STORE_GAME, id);
    else toast(TO_INFO, UI_ICON_ALERT, "No engine in the store yet", "Try again when the console is online");
    return 0;
}
static int store_ready(void)
{
    if (!has_service(PIN_DASH_BROWSE) || pin_shell_store_state() != PIN_STORE_READY) return 0;
    if (!store_inited) { store_inited = 1; store_apply_filter(); }
    if (search_dirty) { search_dirty = 0; store_apply_filter(); }
    store_refresh(0);
    return 1;
}

// Badge for a store game: Downloading / Update / Installed / In library.
static int store_badges(const struct pin_store_game *s, badge_t *b)
{
    int iv = installed_version(s->id), n = 0;
    struct pin_dl_status ds;
    pin_shell_download_status(s->id, &ds);
    static char pc[8][24];
    static int k;
    k = (k + 1) & 7;
    if (s->needs_console_update && iv < 0) {
        b[n++] = (badge_t){ BD_PLAIN, UI_ICON_UPDATE, "Needs a console update" };
        return n;
    }
    if (needs_engine(s) && iv < 0) {
        b[n++] = (badge_t){ BD_PLAIN, UI_ICON_ALERT, "Needs an engine" };
        if (!pin_shell_library_owns(s->id)) return n;
    }
    if (ds.state == PIN_DL_DOWNLOADING && !ds.total_bytes && bridge_pkg(store_of(s))) {
        b[n++] = (badge_t){ BD_PLAIN, UI_ICON_DOWNLOAD, "Getting it ready" };      // the bridge is fetching and packing it
    } else if (ds.state == PIN_DL_QUEUED || ds.state == PIN_DL_DOWNLOADING || ds.state == PIN_DL_INSTALLING) {
        snprintf(pc[k], sizeof pc[k], "%s %d%%", ds.state == PIN_DL_INSTALLING ? "Installing" : "Downloading", ds.progress / 10);
        b[n++] = (badge_t){ BD_PLAIN, UI_ICON_DOWNLOAD, pc[k] };
    } else if (iv >= 0 && s->latest_version > iv) b[n++] = (badge_t){ BD_UPDATE, UI_ICON_UPDATE, "Update" };
    else if (iv >= 0) b[n++] = (badge_t){ BD_INSTALLED, UI_ICON_CHECK, "Installed" };
    else if (pin_shell_library_owns(s->id) && !n) b[n++] = (badge_t){ BD_PLAIN, UI_ICON_CLOUD, "In library" };
    else if (!strcmp(s->type, "engine") && !n) b[n++] = (badge_t){ BD_PLAIN, UI_ICON_CODE, "Engine" };
    return n;
}

// ------------------------------------------------------------------ Home
static char home_sel[65];                // game the hero shows: follows the shelf focus

// Continue from the cloud (suspend-design 7.3): sync the game's saves,
// get the snapshot, then resume it like one on the card. cloud_frame runs
// the steps; the hero shows them.
static int cloud_first(void)                   // the newest one Home offers (game index), -1 none
{
    const ui_cloud_entry_t *b = 0;
    for (int i = 0; i < nccl; i++)
        if (cloud_of(ccl[i].id) && game_index(ccl[i].id) >= 0 && (!b || ccl[i].created > b->created)) b = &ccl[i];
    return b ? game_index(b->id) : -1;
}
static void cloud_continue(const char *id)
{
    if (!ui_cloud || !ui_cloud->download) return;
    if (cc_phase) { toast(TO_INFO, UI_ICON_CLOUD, "Already getting a game from the cloud", "One at a time"); return; }
    snprintf(cc_id, sizeof cc_id, "%s", id);
    cc_phase = 1;
    snd(PIN_SHELL_SOUND_SELECT);
}
static void cloud_stop(void)
{
    if (cc_phase >= 3 && ui_cloud->cancel) ui_cloud->cancel();
    cc_phase = 0; cc_id[0] = 0;
}
static void cloud_remove(const char *id, const char *title)
{
    if (ui_cloud->remove(id) != 0) { snd(PIN_SHELL_SOUND_ERROR); toast(TO_WARN, UI_ICON_ALERT, "The cloud is busy", "Try again in a moment"); return; }
    for (int i = 0; i < nccl; i++) if (!strcmp(ccl[i].id, id)) ccl[i].synced = 1;   // gone from Home now; the next list confirms
    toast(TO_INFO, UI_ICON_TRASH, title, "Removed \xC2\xB7 the store keeps it for 7 days");
}

// Home's "New and updated": the store's newest games (sort=updated; before
// an SDK with it, the store list), installed ones first by when they were
// installed or last updated here, newest first, then the rest in the
// store's newest-first order; ties by title. Rebuilt when the store's or
// the games' lists change, not every frame (each installed one is a stat).
static struct pin_store_game home_new[12];
static long long home_new_t[12];
// The install times are stats of the card (a few ms each, ten in one frame
// right after an install): read by a worker job when the shell has file
// workers; the list shown stays as it was until they are in.
#ifdef PIN_SHELL_HAS_WORK2
static struct { struct pin_shell_work w; int live, n; uint32_t sg, gg; struct pin_store_game g[12]; int inst[12]; long long t[12]; } hnj;
static void hnj_run(void *arg)
{
    (void)arg;
    for (int i = 0; i < hnj.n; i++) {
        int64_t m = 0;
        char p[160];
        snprintf(p, sizeof p, "pinstant/games/%s/manifest.json", hnj.g[i].id);
        hnj.t[i] = hnj.inst[i] && pin_shell_file_mtime(PIN_ROOT_CARD, p, &m) == 0 && m > 0 ? (long long)(m / 1000000) : 0;
    }
}
#endif
static void home_new_sort(int n)
{
    for (int a = 1; a < n; a++) {                           // stable insertion sort: timed first, newest first
        struct pin_store_game v = home_new[a];
        long long tv = home_new_t[a];
        int b = a - 1;
        while (b >= 0 && tv > 0 && (home_new_t[b] < tv || (home_new_t[b] == tv && strcasecmp(home_new[b].title, v.title) > 0))) {
            home_new[b + 1] = home_new[b]; home_new_t[b + 1] = home_new_t[b]; b--;
        }
        home_new[b + 1] = v; home_new_t[b + 1] = tv;
    }
}
static int home_new_list(void)
{
    static uint32_t sg = 0xFFFFFFFFu, gg = 0xFFFFFFFFu;
    static int n = 0;
    uint32_t s1 = pin_shell_store_generation(), g1 = games_gen_seen;
#ifdef PIN_SHELL_HAS_WORK2
    if (hnj.live) {
        if (!pin_shell_work_done(&hnj.w)) return n;         // the old list meanwhile
        hnj.live = 0;
        n = hnj.n;
        memcpy(home_new, hnj.g, sizeof home_new[0] * (size_t)n);
        memcpy(home_new_t, hnj.t, sizeof home_new_t[0] * (size_t)n);
        home_new_sort(n);
        sg = hnj.sg; gg = hnj.gg;
    }
#endif
    if (s1 == sg && g1 == gg) return n;
    struct pin_store_game nl[12];
    int nn2 = 0;
#ifdef PIN_SHELL_HAS_NEWEST
    int nn = pin_shell_store_newest_count();
    if (nn < 0) return n == 0 ? 0 : n;                      // loading: keep trying (sg unchanged)
    for (int i = 0; i < nn && nn2 < 12; i++) if (pin_shell_store_newest(i, &nl[nn2]) == 0 && strcmp(nl[nn2].type, "bridge")) nn2++;
#endif
    if (!nn2) {
        if (store_cat[0] || search_q[0] || nsres <= 0) { sg = s1; gg = g1; n = 0; return 0; }   // the list is a search: nothing to go on
        for (int i = 0; i < nsres && nn2 < 12; i++) nl[nn2++] = sres[i];
    }
#ifdef PIN_SHELL_HAS_WORK2
    if (ui_app_time && pin_shell_work_io()) {
        hnj.n = nn2; hnj.sg = s1; hnj.gg = g1;
        memcpy(hnj.g, nl, sizeof nl[0] * (size_t)nn2);
        for (int i = 0; i < nn2; i++) hnj.inst[i] = installed_version(nl[i].id) >= 0;
        hnj.live = 1;
        hnj.w.fn = hnj_run; hnj.w.arg = 0;
        pin_shell_work_submit2(&hnj.w, PIN_SHELL_WORK_PREFETCH | PIN_SHELL_WORK_F_IO);
        return n;
    }
#endif
    n = nn2;
    memcpy(home_new, nl, sizeof nl[0] * (size_t)n);
    for (int i = 0; i < n; i++) home_new_t[i] = installed_version(home_new[i].id) >= 0 && ui_app_time ? pf_app_time(home_new[i].id) : 0;
    home_new_sort(n);
    sg = s1; gg = g1;
    return n;
}

static void play_shelf_game(int gi)
{
    const ui_susp_t *gs = susp_of(games[gi].id);
    const ui_cloud_entry_t *gc = gs ? NULL : cloud_of(games[gi].id);
    if (gs) resume_id(games[gi].id, games[gi].title);
    else if (gc && !(gc->game_version > 0 && games[gi].version > 0 && gc->game_version != games[gi].version)) cloud_continue(games[gi].id);
    else if (gc) push_page(PG_GAME, games[gi].id);
    else if (games[gi].playable) launch_game(gi);
    else push_page(PG_GAME, games[gi].id);
}

static void draw_home(void)
{
    int cs = card_state();

    // which game the hero shows: the focused shelf tile, else the suspended
    // game, else the last played, else the first
    int sel = home_sel[0] ? game_index(home_sel) : -1;
    char pid[72] = "";
    const char *pf = home_sel[0] ? (susp_of(home_sel) ? home_sel : 0) : susp_first();
    if (pf) snprintf(pid, sizeof pid, "%s", pf);
    int paused = pid[0] != 0;
    if (!paused && sel < 0) {                     // nothing focused, nothing here: the newest cloud suspend, else the last played
        home_sel[0] = 0;
        sel = cloud_first();
        if (sel < 0) sel = nrecent ? recent[0] : ngames ? 0 : -1;
    }
    if (paused) sel = game_index(pid);
    const ui_susp_t *ps = paused ? susp_of(pid) : 0;
    const char *hid = paused ? pid : sel >= 0 ? games[sel].id : 0;
    const char *htitle = paused ? (sel >= 0 ? games[sel].title : !strcmp(pid, susp.id) ? susp.title : pid) : sel >= 0 ? games[sel].title : "";

    // the hero: the screen's background (bg_hero), crossfading when it changes
    // Both shelves can extend below the screen in cover mode. Keep the
    // focused artwork and its metadata fully visible.
    float hs = scr_scroll[SCR_HOME];
    scr_scroll_t[SCR_HOME] = 0;
    {
        char hk[80] = "";
        if (hid) snprintf(hk, sizeof hk, "i%s", hid);
        bg_hero(bg_place(), hk, 0);                       // Home: its own choice, not the store shelf's focus
    }

    float x = SX, y = 196 - hs;
    if (sel >= 0 || paused) {
        struct pin_app_info *g = sel >= 0 ? &games[sel] : 0;
        if (key_info && focus >= 10 && focus <= 17 && game_index(hid) >= 0) push_page(PG_GAME, hid);
        y += game_logo(hid, htitle, x, y, 640, 220, 1) + 20;
        char meta[160], d[40];
        const ui_cloud_conflict_t *hc = paused ? conflict_of(pid) : 0;
        const ui_cloud_entry_t *hcl = !paused && g ? cloud_of(g->id) : 0;   // continue from the cloud
        int hcc = hcl && !strcmp(cc_id, hcl->id) && cc_phase;               // ... and we're getting it
        int hold = hcl && hcl->game_version > 0 && g->version > 0 && hcl->game_version != g->version;
        ui_cloud_info_t ci;
        memset(&ci, 0, sizeof ci);
        if ((paused || hcl) && ui_cloud && ui_cloud->info) ui_cloud->info(&ci);
        int cbusy = (paused || hcl) && ci.state == UI_CLOUD_BUSY && !strcmp(ci.id, hid);
        if (cbusy) hc = 0;                                   // being settled (or sent): show that
        if (hcc && !cbusy) snprintf(meta, sizeof meta, "%s", cc_phase <= 1 ? "Waiting for the cloud\xE2\x80\xA6" : "Getting it from the cloud\xE2\x80\xA6");
        else if (cbusy && ci.saves) snprintf(meta, sizeof meta, "Syncing your saves first\xE2\x80\xA6");
        else if (cbusy) snprintf(meta, sizeof meta, "%s \xC2\xB7 %d%%", ci.op == UI_CLOUD_OP_DOWNLOAD ? "Getting it from the cloud" :
                                                                   ci.op == UI_CLOUD_OP_DELETE ? "Removing it from the cloud" : "Saving it to the cloud", ci.progress / 10);
        else if (hcl) {
            fmt_when(d, sizeof d, hcl->created);
            if (hold) snprintf(meta, sizeof meta, "Suspended on %s with version %d \xC2\xB7 update to continue it",
                               hcl->device[0] ? hcl->device : "another console", hcl->game_version);
            else snprintf(meta, sizeof meta, "Suspended on %s, %s \xC2\xB7 continue it here", hcl->device[0] ? hcl->device : "another console", d);
        }
        else if (hc) snprintf(meta, sizeof meta, "Suspended here and on %s \xC2\xB7 choose which one to keep", hc->cloud_name[0] ? hc->cloud_name : "another console");
        else if (paused) snprintf(meta, sizeof meta, "%s", lrun_is(hid) ? "Running \xC2\xB7 go back to it any time"
                                                   : ps && ps->in_ram == 1 && ps->bytes ? "Paused \xC2\xB7 in memory and saved on the game card"
                                                   : ps && ps->in_ram == 1 ? "Paused \xC2\xB7 still in memory, pick up right where you left off"
                                                   : ps && ps->in_ram == 0 ? "Suspended on the game card \xC2\xB7 pick up right where you left off"
                                                   : "Suspended \xC2\xB7 pick up right where you left off");
        else if (g->last_played > 0) { fmt_when(d, sizeof d, g->last_played); snprintf(meta, sizeof meta, "Last played %s \xC2\xB7 %s", d, g->category); }
        else snprintf(meta, sizeof meta, "%s \xC2\xB7 %s", g->creator_name, g->category);
        ugfx_text_fit(UI_FONT_BODY_LG, x, y, MUTED, meta, 820);
        y += ugfx_line(UI_FONT_BODY_LG) + 20 + 12;
        y = fminf(y, 588 - 72 - 24 - hs);                 // keep clear of the shelf
        if (paused) {
            // No "Save to card" here (user, 2026-12-10): there is no explicit suspend
            // action any more. The console writes a game held in memory to the card
            // itself: before it shuts down or restarts, and when another game starts.
            const char *rl = lrun_is(hid) ? "Back to game" : "Resume";    // it never stopped: nothing to resume
            if (button(13, x, y, rl, UI_ICON_PLAY, BTN_PRIMARY) == 2) resume_id(hid, htitle);
            float bx = x + btn_w(rl, UI_ICON_PLAY, 0) + TK_SPACE_2;
            if (button(14, bx, y, "Quit game", UI_ICON_POWER, BTN_GLASS) == 2) quit_susp(hid, htitle);
            bx += btn_w("Quit game", UI_ICON_POWER, 0) + TK_SPACE_2;
            if (hc && button(16, bx, y, "Choose which to keep", UI_ICON_CLOUD_SYNC, BTN_GLASS) == 2) { cf_cur = *hc; open_dlg(DLG_CLOUD); }
        } else if (hcl) {
            float bx = x;
            if (hcc || cbusy) {
                if (hcc && button(18, bx, y, "Stop", UI_ICON_X, BTN_GLASS) == 2) cloud_stop();
            } else {
                if (!hold && button(17, bx, y, "Continue", UI_ICON_PLAY, BTN_PRIMARY) == 2) cloud_continue(g->id);
                if (hold && button(17, bx, y, "Details", UI_ICON_INFO, BTN_PRIMARY) == 2) push_page(PG_GAME, g->id);
                bx += btn_w(hold ? "Details" : "Continue", hold ? UI_ICON_INFO : UI_ICON_PLAY, 0) + TK_SPACE_2;
                if (button(10, bx, y, "Start over", UI_ICON_REFRESH, BTN_GLASS) == 2) {
                    if (g->playable) launch_game(sel);
                    else push_page(PG_GAME, g->id);
                }
                bx += btn_w("Start over", UI_ICON_REFRESH, 0) + TK_SPACE_2;
                if (ui_cloud->remove && button(19, bx, y, "Remove from the cloud", UI_ICON_TRASH, BTN_GLASS) == 2) cloud_remove(g->id, g->title);
            }
        } else {
            if (button(10, x, y, "Play", UI_ICON_PLAY, BTN_PRIMARY) == 2) {
                if (g->playable) launch_game(sel);
                else push_page(PG_GAME, g->id);
            }
            float bx = x + btn_w("Play", UI_ICON_PLAY, 0) + TK_SPACE_2;
            bx = duo_button(sel, 15, bx, y);
            if (button(12, bx, y, "Details", UI_ICON_INFO, BTN_GLASS) == 2) push_page(PG_GAME, g->id);
        }
    } else {
        // nothing to play: say why and offer the next step
        const char *t, *b, *btn = 0;
        int icon = UI_ICON_CARD_MISSING, act_dlg = 0;
        ucol ic = MUTED;
        if (cs == PIN_CARD_NONE) {
            t = "Insert a game card"; b = "Your games live on game cards. Insert one to play, or find new games in the store.";
            btn = "Browse the store";
        } else if (cs == PIN_CARD_FOREIGN || cs == PIN_CARD_UNREADABLE) {
            icon = UI_ICON_ALERT; ic = TK_WARNING;
            t = "This game card isn\xE2\x80\x99t set up yet";
            b = cs == PIN_CARD_FOREIGN ? "It has other files on it. Setting it up adds a games folder and keeps your files." :
                                         "It can\xE2\x80\x99t be read. Formatting sets it up for games.";
            btn = "Set up card"; act_dlg = cs == PIN_CARD_FOREIGN ? DLG_FOREIGN : DLG_UNREADABLE;
        } else if (cs == PIN_CARD_BUSY) {
            icon = UI_ICON_CARD; t = "Reading the game card"; b = sinfo.busy_text[0] ? sinfo.busy_text : "Looking for games.";
        } else if (cs == PIN_CARD_ERROR) {
            icon = UI_ICON_ALERT; ic = TK_ERROR; t = "Game card problem";
            b = sinfo.error[0] ? sinfo.error : "The game card stopped working. Take it out and put it back in.";
        } else {
            icon = UI_ICON_GAMEPAD; t = "No games on this card yet"; b = "Get games from the store and they\xE2\x80\x99re installed on this card.";
            btn = "Browse the store";
        }
        y = empty_state(x, 176 - hs, 900, icon, ic, t, b);
        if (btn && button(11, x, y, btn, act_dlg ? UI_ICON_CARD : UI_ICON_SEARCH, BTN_PRIMARY) == 2) {
            if (act_dlg) open_dlg(act_dlg);
            else go_screen(SCR_STORE);
        }
    }

    // ---- "Continue playing" shelf (384 tiles; the focused one stays in the first column)
    int order[ngames ? ngames : 1], n = 0;
    // suspended games first (the one the hero would show, then the rest), then recent, then the others
    unsigned char seen[ngames ? ngames : 1];
    memset(seen, 0, sizeof seen);
    // Most recently played first (James): each game's newest time out of its
    // last_played, its suspend's and a cloud suspend's, so the game just left
    // (running or suspended) leads; ties by title. Never-played ones after.
    int si = game_index(susp_first());
    long long when[ngames ? ngames : 1];
    for (int i = 0; i < ngames; i++) when[i] = games[i].last_played > 0 ? games[i].last_played : 0;
    for (int k = 0; k < nsusl; k++) { int g = game_index(susl[k].id); if (g >= 0 && susl[k].created_us / 1000000 > when[g]) when[g] = susl[k].created_us / 1000000; }
    for (int k = 0; k < nccl; k++) { int g = cloud_of(ccl[k].id) ? game_index(ccl[k].id) : -1; if (g >= 0 && ccl[k].created > when[g]) when[g] = ccl[k].created; }
    if (si >= 0 && !when[si]) when[si] = 1;
    for (int i = 0; i < ngames; i++) if (when[i] > 0) order[n++] = i;
    for (int a = 1; a < n; a++) {                                  // insertion sort: newest first
        int v = order[a], b = a - 1;
        while (b >= 0 && (when[order[b]] < when[v] || (when[order[b]] == when[v] && strcasecmp(games[order[b]].title, games[v].title) > 0))) { order[b + 1] = order[b]; b--; }
        order[b + 1] = v;
    }
    for (int i = 0; i < n; i++) seen[order[i]] = 1;
    for (int i = 0; i < ngames; i++) if (!seen[i]) order[n++] = i;
    float sy = 588 - hs, gap = TK_SPACE_3;
    if (n || (store_ready() && nsres > 0)) game_view_switch(sy - 4);   // (Home's store shelf needs the store list too)
    float tw = games_covers ? 216 : 384;
    if (H < 800) tw = clampf((HINT_Y - CONTENT_TOP - CARD_INFO_H - HOME_LINE2 - 60) / game_art_height(1), 96, tw);
    float th = game_art_height(tw);
    if (n) {
        char cnt[24];
        snprintf(cnt, sizeof cnt, "%d game%s", n, n == 1 ? "" : "s");
        shelf_head(SX, sy, nrecent || si >= 0 || cloud_first() >= 0 ? "Continue playing" : "Your games", cnt);
        float ty = sy + 40 + TK_SPACE_3;
        static float shelf_x, shelf_tx;
        // four tiles across (the status panel moved to the mini-dash), then the
        // next one peeking at the right edge (55% opacity)
        clip_push(0, (int)ty - 60, W, (int)(th + CARD_INFO_H + HOME_LINE2) + 120);
        for (int k = 0; k < n; k++) {
            float lx = SX + k * (tw + gap), tx = lx - shelf_x;
            float edge = SX + (games_covers ? 7 : 4) * (tw + gap);                     // where the 5th tile would start
            if (tx > edge - gap) tx += 8 * clampf((tx - (edge - gap)) / gap, 0, 1);
            float la = clampf(1 - (SX - tx) / 160, 0, 1);          // tiles leaving on the left fade out
            int gi = order[k];
            const ui_susp_t *gs = susp_of(games[gi].id);
            const char *gsl = lrun_is(games[gi].id) ? "Running" : gs && gs->in_ram == 1 ? "Paused" : "Suspended";   // paused = held in memory
            const ui_cloud_entry_t *gc = gs ? 0 : cloud_of(games[gi].id);
            char gcl[80] = "";
            if (gc) snprintf(gcl, sizeof gcl, "From %s", gc->device[0] ? gc->device : "another console");
            int fi;
            float dist=tx+tw<0 ? -(tx+tw) : tx>W ? tx-W : -1;
            prefetch_consider(gi,games_covers?PIN_ART_COVER:PIN_ART_CARD,dist,3*(tw+gap));
            if (tx > W + 20 || tx + tw < -100) fi = item(ID_SHELF(gi), tx, ty, tw, th, TK_RADIUS_LG);
            else {
                badge_t b[1];
                int nb = 0;
                if (gs) b[nb++] = (badge_t){ BD_SUSPENDED, UI_ICON_PAUSE, gsl };
                else if (gc) b[nb++] = (badge_t){ BD_SUSPENDED, UI_ICON_CLOUD, "In the cloud" };
                else if (!games[gi].playable) b[nb++] = (badge_t){ BD_UPDATE, UI_ICON_UPDATE, "Needs an update" };
                if (tx > edge - 1) la *= 0.55f;                        // the peeking next tile
                ugfx_set_alpha(la);
                fi = la > 0.01f ? card_open(ID_SHELF(gi), tx, ty, tw, games[gi].id, games[gi].title, games_covers, HOME_LINE2, games[gi].format, games[gi].format_name)
                                : card_item(ID_SHELF(gi), tx, ty, tw, games_covers, HOME_LINE2);
                if (la > 0.01f) {
                    // state / where from, when last played; then its category (no play time: none is tracked)
                    char when[40] = "", l1[160];
                    if (games[gi].last_played > 0) fmt_when(when, sizeof when, games[gi].last_played);
                    const char *st0 = gs ? gsl : gc ? gcl : "";
                    snprintf(l1, sizeof l1, "%s%s%s", st0, st0[0] && when[0] ? " \xC2\xB7 " : "",
                             when[0] ? when : st0[0] ? "" : "Not played yet");
                    float cx = card_info(tx, ty + th, tw, games[gi].title, l1, b, nb,      // (after a system icon: the text's x)
                                         emulated(&games[gi]) ? games[gi].format : 0, games[gi].format_name);
                    const char *cat = games[gi].category[0] ? games[gi].category : "Game";
                    ugfx_text_fit(UI_FONT_META, cx + 1, ty + th + 14 + 68, ucol_a(TK_VOID, 0.5f), cat, tx + tw - cx - card_reserve);
                    ugfx_text_fit(UI_FONT_META, cx, ty + th + 14 + 66, MUTED, cat, tx + tw - cx - card_reserve);
                    card_close();
                }
                card_shadow = 0;
                ugfx_set_alpha(1);
            }
            if (fi == 2) play_shelf_game(gi);
            if (fi && key_info) push_page(PG_GAME, games[gi].id);
            if (fi) {
                snprintf(home_sel, sizeof home_sel, "%s", games[gi].id);
                if (!scroll_hold) shelf_tx = k * (tw + gap);
                keep_visible(&scr_scroll_t[SCR_HOME], ty + hs, ty + hs + th + CARD_INFO_H + HOME_LINE2 + 24, CONTENT_TOP, HINT_Y);
            }
        }
        clip_pop();
        if (shelf_tx > (n - 1) * (tw + gap)) shelf_tx = 0;
        shelf_x = approach(shelf_x, shelf_tx, 16);
    }

    // ---- "From the store" shelf (288 tiles): New and updated, when online
    int nhn = home_new_list();
    if (store_ready() && nhn > 0) {
        float y2 = 588 + 40 + TK_SPACE_3 + th + CARD_INFO_H + HOME_LINE2 + 32;    // under the shelf and its info
        // not while it would only peek through the (now see-through) bottom fade
        float hy = y2 - hs, ha = clampf((H - 150 - hy) / 60, 0, 1);
        if (ha > 0.01f) {
            float a0 = ugfx_alpha();
            ugfx_set_alpha(a0 * ha);
            shelf_head(SX, hy, "From the store", "New and updated");
            ugfx_set_alpha(a0);
        }
        float ty = y2 + 40 + TK_SPACE_3;
        float sw = games_covers ? 192 : 288, sh = game_art_height(sw);
        for (int i = 0; i < nhn && i < 5; i++) {
            const struct pin_store_game *g = &home_new[i];
            badge_t b[2];
            int nb = store_badge_add(g, b, store_badges(g, b), 2);
            int f = card_open(ID_HSTORE(i), SX + i * (sw + gap), ty - hs, sw, g->id, g->title, games_covers, 0, g->format, g->format_name);
            char csz[24], cl[120];
            fmt_item_size(csz, sizeof csz, g->size_bytes);
            snprintf(cl, sizeof cl, "%s%s%s", g->creator_name, g->creator_name[0] && csz[0] ? " \xC2\xB7 " : "", csz);
            card_info(SX + i * (sw + gap), ty - hs + sh, sw, g->title, cl, b, nb,
                      g->format_kind == PIN_FORMAT_SYSTEM ? g->format : 0, g->format_name);
            card_close();
            if (f) keep_visible(&scr_scroll_t[SCR_HOME], ty, ty + sh + CARD_INFO_H + 24, CONTENT_TOP, HINT_Y);
            if (f == 2 || (f && key_info)) push_page(PG_STORE_GAME, g->id);
        }
    }
    bottom_fade(150);
}

// ------------------------------------------------------------------ filters (6e)
enum { FL_ALL, FL_EMU, FL_NATIVE, FL_SYS, FL_TAG };
typedef struct { int kind; char val[33]; } filt_t;
static filt_t filt_games, filt_lib;
typedef struct { int kind; char val[33], label[33]; } chip_t;
static chip_t chips[24];
static int nchips;
static void chips_begin(void)
{
    nchips = 0;
    chips[nchips++] = (chip_t){ FL_ALL, "", "All" };
}
static void chip_add(int kind, const char *val, const char *label)
{
    for (int i = 0; i < nchips; i++) if (chips[i].kind == kind && !strcmp(chips[i].val, val)) return;
    if (nchips >= 24) return;
    chip_t *c = &chips[nchips++];
    c->kind = kind;
    snprintf(c->val, sizeof c->val, "%s", val);
    snprintf(c->label, sizeof c->label, "%s", label);
}
// Feed one item; Emulated/Native only appear when both exist (chips_end).
static int seen_emu, seen_native;
static void chips_from(const char *format, const char *fname, int kind, const char *tags)
{
    if (format[0]) { seen_emu = 1; if (kind == PIN_FORMAT_SYSTEM) chip_add(FL_SYS, format, fname); }
    else if (!format[0]) seen_native = 1;
    for (const char *p = tags; p && *p; ) {
        const char *e = strchr(p, ',');
        char t[33];
        int l = e ? (int)(e - p) : (int)strlen(p);
        snprintf(t, sizeof t, "%.*s", l < 32 ? l : 32, p);
        if (t[0] && strcmp(t, "emulated") && strcmp(t, "native")) chip_add(FL_TAG, t, t);
        p = e ? e + 1 : 0;
    }
}
static void chips_end(void)
{
    // order: All, Carts, Native, systems, tags
    chip_t sorted[24];
    int n = 0;
    sorted[n++] = chips[0];
    if (seen_emu && seen_native) {
        sorted[n++] = (chip_t){ FL_EMU, "", CARTS_LABEL };
        sorted[n++] = (chip_t){ FL_NATIVE, "", "Native" };
    }
    for (int k = FL_SYS; k <= FL_TAG; k++)
        for (int i = 1; i < nchips && n < 24; i++) if (chips[i].kind == k) sorted[n++] = chips[i];
    memcpy(chips, sorted, sizeof(chip_t) * (size_t)n);
    nchips = n;
    seen_emu = seen_native = 0;
}
static int filt_match(const filt_t *f, const char *format, int kind, const char *tags)
{
    switch (f->kind) {
    case FL_EMU:    return format[0] != 0;     // Carts: any engine format
    case FL_NATIVE: return !format[0];
    case FL_SYS:    return !strcmp(format, f->val);
    case FL_TAG:    return has_tag(tags, f->val);
    }
    return 1;
}

// Keep inactive filters legible over art, even with glass switched off.
static void chip_surface(float x, float y, float w, float h, int selected, int warning)
{
    if (selected) {
        ugfx_rrect(x, y, w, h, h / 2, INK);
        return;
    }
    ugfx_surface(x, y, w, h, h / 2, USURF_CHIP, TK_GRAPHITE);
    if (warning || !ugfx_glass())
        ugfx_rrect_line(x, y, w, h, h / 2, 2, warning ? TK_WARNING : TK_SLATE);
}

// The chips, right-aligned in the header (spec Games: chips at the header's
// right, a slate divider before the view chip). Returns the x they start at.
static float filter_chips(int id0, float rx, float y, float minx, filt_t *f)
{
    if (nchips <= 1) return rx;
    float w[24], total = 0;
    int n = nchips;
    for (int i = 0; i < n; i++) w[i] = ugfx_text_w(UI_FONT_META_BOLD, chips[i].label) + 40;
    for (int i = 0; i < n; i++) total += w[i] + 12;
    while (n > 1 && rx - total < minx) { n--; total -= w[n] + 12; }     // drop what doesn't fit (last tags)
    float x = rx - total + 12;
    float x0 = x;
    for (int i = 0; i < n; i++) {
        int on = f->kind == chips[i].kind && !strcmp(f->val, chips[i].val);
        int cf = focusable(id0 + i, x, y, w[i], 52, 26, 0);
        chip_surface(x, y, w[i], 52, on, 0);
        ugfx_text(UI_FONT_META_BOLD, x + 20, vc(UI_FONT_META_BOLD, y, 52), on ? TK_VOID : cf ? INK : MUTED, chips[i].label);
        fx_end();
        if (cf == 2) { f->kind = chips[i].kind; snprintf(f->val, sizeof f->val, "%s", chips[i].val); }
        x += w[i] + 12;
    }
    return x0;
}

// ------------------------------------------------------------------ Games

static void screen_head(const char *title, const char *sub, float scroll)
{
    ugfx_text(UI_FONT_TITLE_1, SX, 150 - scroll, INK, title);
    if (sub && sub[0]) ugfx_text_fit(UI_FONT_BODY, SX, 150 + 60 + 8 - scroll, MUTED, sub, 1200);
}

static void draw_games(void)
{
    bg_hero(bg_place(), 0, 1);                            // the focused card's hero behind the page
    int cs = card_state();
    int native_count = 0;
    for (int i = 0; i < ngames; i++) native_count += !cart(&games[i]);
    float *sc = &scr_scroll[SCR_GAMES], *st = &scr_scroll_t[SCR_GAMES];
    char sub[160], s1[32];
    if (cs == PIN_CARD_READY || cs == PIN_CARD_NEWER) {
        fmt_size(s1, sizeof s1, sinfo.free_bytes);
        snprintf(sub, sizeof sub, "%s \xC2\xB7 %d native game%s \xC2\xB7 %s free%s", card_name(), native_count, native_count == 1 ? "" : "s",
                 s1, sinfo.read_only ? " \xC2\xB7 read-only" : "");
    } else sub[0] = 0;
    screen_head("Games", sub, *sc);

    if (!native_count) {
        float y;
        if (cs == PIN_CARD_NONE)
            empty_state(SX, 316, 900, UI_ICON_CARD_MISSING, MUTED, "Insert a game card",
                        "Your installed games are listed here when a game card is in the slot.");
        else if (cs == PIN_CARD_FOREIGN || cs == PIN_CARD_UNREADABLE) {
            y = empty_state(SX, 316, 900, UI_ICON_ALERT, TK_WARNING, "This game card isn\xE2\x80\x99t set up yet",
                            "Set it up here or in Settings.");
            if (button(70, SX, y, "Set up card", UI_ICON_CARD, BTN_PRIMARY) == 2)
                open_dlg(cs == PIN_CARD_FOREIGN ? DLG_FOREIGN : DLG_UNREADABLE);
        } else if (cs == PIN_CARD_BUSY)
            empty_state(SX, 316, 900, UI_ICON_CARD, MUTED, "Reading the game card", sinfo.busy_text);
        else {
            y = empty_state(SX, 316, 900, UI_ICON_GAMEPAD, MUTED, "No native games on this card yet",
                            "Get native games from the store. Console classics and other engine games are in " CARTS_LABEL ".");
            if (button(71, SX, y, "Browse the store", UI_ICON_SEARCH, BTN_PRIMARY) == 2) go_screen(SCR_STORE);
        }
        return;
    }
    // view chip (right of the header, .ps-chip--on), then the filter chips left of it
    float chips_x;
    {
        float cy = 150 + 34 - *sc;
        float cx = game_view_switch(cy);
        chips_begin();
        for (int i = 0; i < ngames; i++) if (!cart(&games[i]))
            chips_from(games[i].format, games[i].format_name, emulated(&games[i]) ? PIN_FORMAT_SYSTEM : PIN_FORMAT_RUNTIME, gtags[i]);
        chips_end();
        if (nchips > 1) ugfx_rect(cx - 8 - 2 - 16, cy + 6, 2, 40, TK_SLATE);
        float minx = SX + fmaxf(ugfx_text_w(UI_FONT_TITLE_1, "Games"), ugfx_text_w(UI_FONT_BODY, sub)) + 40;
        chips_x = filter_chips(360, cx - 8 - 2 - 16 - 16, cy, minx, &filt_games);
    }
    (void)chips_x;
    int vis[ngames ? ngames : 1], nvis = 0;
    for (int i = 0; i < ngames; i++)
        if (!cart(&games[i]) && filt_match(&filt_games, games[i].format, PIN_FORMAT_RUNTIME, gtags[i])) vis[nvis++] = i;
    int cols = game_columns(4);
    float gx = CARD_COL_GAP, gy = CARD_ROW_GAP;     // cards 20 px apart both ways (card_open)
    float tw = ((float)W - 2 * SX - (cols - 1) * gx) / cols, th = game_art_height(tw);
    float gy0 = 316;
    clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
    for (int v = 0; v < nvis; v++) {
        int i = vis[v];
        float lx = SX + (v % cols) * (tw + gx), ly = gy0 + (v / cols) * (th + gy);
        float y = ly - *sc;
        float dist = y+th < CONTENT_TOP ? CONTENT_TOP-(y+th) : y>H ? y-H : -1;
        prefetch_consider(i,games_covers?PIN_ART_COVER:PIN_ART_CARD,dist,2*(th+gy));
        char sz[32], l1[96], ab[24];
        int f;
        if (y > H + 40 || y + th + 90 < 0) f = card_item(ID_GAME(i), lx, y, tw, games_covers, 0);
        else {
            badge_t b[3];
            int nb = 0;
            if (pin_shell_app_origin(gapp[i]) == PIN_SHELL_ORIGIN_SIDELOADED) b[nb++] = (badge_t){ BD_PLAIN, UI_ICON_CODE, "Sideloaded" };
            else if (!games[i].playable) b[nb++] = (badge_t){ BD_UPDATE, UI_ICON_UPDATE, "Needs an update" };
            nb += age_badge(&b[nb], ab, sizeof ab, games[i].age_system, games[i].age_value);
            f = card_open(ID_GAME(i), lx, y, tw, games[i].id, games[i].title, games_covers, 0, games[i].format, games[i].format_name);
            fmt_item_size(sz, sizeof sz, games[i].size_bytes);
            snprintf(l1, sizeof l1, "%s%s%s", games[i].category[0] ? games[i].category : "Game", size_sep(sz), sz);
            card_info(lx, y + th, tw, games[i].title, l1, b, nb, emulated(&games[i]) ? games[i].format : 0, games[i].format_name);
            card_close();
        }
        if (f) keep_visible(st, ly, ly + th + 80, CONTENT_TOP, HINT_Y);
        if (f == 2) { if (games[i].playable) launch_game(i); else push_page(PG_GAME, games[i].id); }
        if (f && key_info) push_page(PG_GAME, games[i].id);
    }
    clip_pop();
    bottom_fade(170);
}

// ------------------------------------------------------------------ Systems (6e)
static int system_games(const char *format)
{
    int n = 0;
    for (int i = 0; i < ngames; i++) n += !strcmp(games[i].format, format);
    return n;
}
// "Nintendo \xB7 1983 \xB7 3 games \xB7 runs on NESbox" (only the parts that are known)
static void sys_meta(char *b, int n, const struct pin_system_info *f, int with_engine)
{
    char part[5][72];
    int np = 0, g = system_games(f->format);
    if (with_engine && strcmp(f->name, f->short_name)) snprintf(part[np++], 72, "%s", f->name);
    if (f->maker[0]) snprintf(part[np++], 72, "%s", f->maker);
    if (f->year) snprintf(part[np++], 72, "%d", f->year);
    snprintf(part[np++], 72, "%d game%s", g, g == 1 ? "" : "s");
    if (with_engine && f->engine_name[0]) snprintf(part[np++], 72, "runs on %s", f->engine_name);
    b[0] = 0;
    for (int i = 0; i < np; i++) {
        if (i) strncat(b, " \xC2\xB7 ", (size_t)n - strlen(b) - 1);
        strncat(b, part[i], (size_t)n - strlen(b) - 1);
    }
}

// The Carts tab's sections: one per format, sorted by the name they show.
#define MAXCG 128
static int cg_first[MAXCG], cg_count[MAXCG], ncg;   // a game of the section (its format), its games
static float cg_y[MAXCG];                           // where each section starts (content y)
static int cg_jump = -1;                            // a section chosen in the jump list: go there next frame
static const char *cart_group_name(const struct pin_app_info *g)
{
    int si = find_system(g->format);
    return si >= 0 ? systems[si].short_name : g->format_name[0] ? g->format_name : g->format;
}
static int cg_cmp(const void *a, const void *b)
{
    int r = strcasecmp(cart_group_name(&games[*(const int *)a]), cart_group_name(&games[*(const int *)b]));
    return r ? r : strcmp(games[*(const int *)a].format, games[*(const int *)b].format);
}
// The jump list (DLG_JUMP_SYS): every section, its wordmark, name and games.
#define JUMP_LIST_ID (ULIST_ID_MIN + 0x140000)
static ulist_t jump_list;
static const struct pin_app_info *shelf_cart(int k);
static void jump_list_get(ulist_t *L, int i, ulist_row_t *r)
{
    static char cnt[24];
    (void)L;
    const struct pin_app_info *g = shelf_cart(i);
    int si = find_system(g->format);
    r->wordmark = engine_art(g->format, g->engine_id, PIN_ART_LOGO);
    r->wm_text = cart_group_name(g);
    r->title = si >= 0 ? systems[si].name : cart_group_name(g);
    snprintf(cnt, sizeof cnt, "%d game%s", cg_count[i], cg_count[i] == 1 ? "" : "s");
    r->value = cnt;
    r->chevron = 1;
}
static void draw_jump_dialog(void)
{
    float dw = 1000, rh = 88, lh = fminf(ncg * rh + 2 * ULIST_PAD, 640);
    float dh = 40 + 56 + 24 + lh + 40, dx = (W - dw) / 2, dy = (H - dh) / 2;
    ugfx_surface(dx, dy, dw, dh, TK_RADIUS_XL, USURF_DIALOG, TK_GRAPHITE);
    ugfx_text(UI_FONT_DIALOG, dx + 40, dy + 40, INK, "Jump to system");
    jump_list.id0 = JUMP_LIST_ID;
    jump_list.row_h = rh;
    jump_list.get = jump_list_get;
    if (jump_list.count != ncg) { if (jump_list.inited) ulist_reset(&jump_list); jump_list.count = ncg; }
    if (!focus || focus < JUMP_LIST_ID || focus >= JUMP_LIST_ID + ncg) focus = JUMP_LIST_ID;
    int ch = ulist(&jump_list, dx + 24, dy + 40 + 56 + 24, dw - 48, lh, frame_pressed, 0);
    if (ch >= 0 && ch < ncg) { cg_jump = ch; close_dlg(); }
}

static int open_details(const char *id);
// A focusable wordmark banner above each alphabetical shelf. OK or Info
// opens its system page. Return to the same cart after browsing the banner.
// Rows and their carts are worked out when the library changes, not per frame.
#define SYS_BANNER_ID(k) (2600 + (k))           // k < MAXCG
static int *cr_games, cr_cap, cr_total;       // carts row by row: row k is cr_games[cr_start[k]] .. + cg_count[k]
static int cr_start[MAXCG];
static float cr_x[MAXCG], cr_tx[MAXCG];       // each row's shelf scroll (current, target)
static char cr_seen[MAXCG][33];               // the system each row's scroll belongs to
static int cart_title_cmp(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b, r = strcasecmp(games[x].title, games[y].title);
    return r ? r : (x > y) - (x < y);
}
static void carts_rows(void)
{
    static uint32_t gen = 0xFFFFFFFEu;
    static int seen_ng = -1, seen_nsys = -1;
    if (gen == games_gen_seen && seen_ng == ngames && seen_nsys == nsys && games_gen_seen != 0xFFFFFFFFu) return;
    gen = games_gen_seen; seen_ng = ngames; seen_nsys = nsys;
    if (ngames > cr_cap) {
        int *g = realloc(cr_games, sizeof *g * (size_t)(ngames + 64));
        if (!g) { ncg = cr_total = 0; return; }
        cr_games = g; cr_cap = ngames + 64;
    }
    int firsts[MAXCG], n = 0;
    cr_total = 0;
    for (int i = 0; i < ngames; i++) {
        if (!cart(&games[i])) continue;
        int k;
        for (k = 0; k < n; k++) if (!strcmp(games[firsts[k]].format, games[i].format)) break;
        if (k == n && n < MAXCG) firsts[n++] = i;
    }
    qsort(firsts, (size_t)n, sizeof *firsts, cg_cmp);      // rows in the order of the names they show
    for (int k = 0; k < n; k++) {
        cg_first[k] = firsts[k]; cr_start[k] = cr_total; cg_count[k] = 0;
        for (int i = 0; i < ngames; i++)
            if (cart(&games[i]) && !strcmp(games[i].format, games[firsts[k]].format)) cr_games[cr_total++] = i;
        cg_count[k] = cr_total - cr_start[k];
        qsort(cr_games + cr_start[k], (size_t)cg_count[k], sizeof *cr_games, cart_title_cmp);
    }
    ncg = n;
}
// Spatial navigation alone would favour the middle cart under a wide banner.
static int cr_selected[MAXCG];
static int shelf_focus(int k)
{
    int v = cr_selected[k];
    if (v < 0 || v >= cg_count[k]) v = 0;
    return ID_GAME(cr_games[cr_start[k] + v]);
}
static const struct pin_app_info *shelf_cart(int k)
{
    int gi = game_id_index(focus);
    if (gi < 0 || strcmp(games[gi].format, games[cg_first[k]].format))
        gi = game_id_index(shelf_focus(k));
    return &games[gi >= 0 ? gi : cg_first[k]];
}
static int carts_nav(int dir)
{
    int k = focus - SYS_BANNER_ID(0);
    if (k >= 0 && k < ncg) {
        if (dir == UIK_DOWN || dir == UIK_RIGHT) return shelf_focus(k);
        if (dir == UIK_UP) return k ? shelf_focus(k - 1) : (ncg > 1 ? 1392 : 69);
        return 0;
    }
    if ((focus == 69 || focus == 1392) && dir == UIK_DOWN && ncg) return SYS_BANNER_ID(0);
    if (game_id_index(focus) < 0) return -1;
    for (k = 0; k < ncg; k++) {
        if (shelf_focus(k) != focus) continue;
        if (dir == UIK_UP) return SYS_BANNER_ID(k);
        if (dir == UIK_DOWN) return k + 1 < ncg ? SYS_BANNER_ID(k + 1) : 0;
        int v = cr_selected[k] + (dir == UIK_LEFT ? -1 : 1);
        if (v < 0) return SYS_BANNER_ID(k);
        return v < cg_count[k] ? ID_GAME(cr_games[cr_start[k] + v]) : 0;
    }
    return -1;
}

#define CART_HEADER_H 112
static int system_banner(int k, float y)
{
    int id = SYS_BANNER_ID(k);
    float x = SX - CARD_PAD, w = W - 2 * x, h = 84;
    if (y + h < CLIP_TOP - 40 || y > H + 40) return item(id, x, y, w, h, TK_RADIUS_MD);
    int f = focusable(id, x, y, w, h, TK_RADIUS_MD, 1);
    const struct pin_app_info *first = shelf_cart(k);
    const tce_t *logo = engine_art(first->format, first->engine_id, PIN_ART_LOGO);
    if (logo) {
        float lw = fminf(360, 64 * logo->aspect), lh = lw / logo->aspect;
        system_wordmark(logo, SX + 12, y + (h - lh) / 2, lw, lh);
    } else ugfx_text_fit(UI_FONT_SHELF, SX + 12, vc(UI_FONT_SHELF, y, h), INK, cart_group_name(first), 720);
    const char *eng = first->engine_name;
    char count[40];
    snprintf(count, sizeof count, "%d cart%s", cg_count[k], cg_count[k] == 1 ? "" : "s");
    float right = W - SX - 56, ty = vc(UI_FONT_META, y, h);
    text_r(UI_FONT_META, right, ty, f ? INK : MUTED, count);
    if (eng[0]) {
        float end = right - ugfx_text_w(UI_FONT_META, count) - 32;
        float ew = fminf(640, ugfx_text_w(UI_FONT_META, eng));
        ugfx_text_fit(UI_FONT_META, end - ew, ty, MUTED, eng, ew);
    }
    ugfx_icon(UI_ICON_CHEVRON, W - SX - 34, y + 30, 24, f ? TK_RASPBERRY_LIGHT : MUTED);
    fx_end();
    if (!f) ugfx_rect(SX, y + h, W - 2 * SX, 1, TK_SLATE);
    return f;
}

static void draw_systems(void)
{
    float *sc = &scr_scroll[SCR_SYSTEMS], *st = &scr_scroll_t[SCR_SYSTEMS];
    bg_hero(bg_place(), 0, 1);                            // the focused cart's (or system's) hero behind the page
    carts_rows();
    int n = ncg, ng = cr_total;
    char sub[96];
    snprintf(sub, sizeof sub, "%d game%s \xC2\xB7 %d system%s", ng, ng == 1 ? "" : "s", n, n == 1 ? "" : "s");
    screen_head(CARTS_LABEL, sub, *sc);
    game_view_switch(184 - *sc);
    if (!ng) {
        float y = empty_state(SX, 316, 1000, UI_ICON_GAMEPAD, MUTED, "No carts on this card yet",
                              "Install console classics and other engine games, and their engines, from the store. Native titles are in Games.");
        if (button(1390, SX, y, "Browse the store", UI_ICON_SEARCH, BTN_PRIMARY) == 2) go_screen(SCR_STORE);
        return;
    }
    // "Jump to system": straight to the system banner (LT / RT still page through)
    if (n > 1) {
        float jx = SX + fmaxf(ugfx_text_w(UI_FONT_TITLE_1, CARTS_LABEL), ugfx_text_w(UI_FONT_BODY, sub)) + 40, jy = 184 - 10 - *sc;   // centred on the view switch's row
        int jf = button(1392, jx, jy, "Jump to system", UI_ICON_GAMEPAD, BTN_GLASS);
        if (jf) keep_visible(st, jy + *sc, jy + *sc + 52, CONTENT_TOP, HINT_Y);
        if (jf == 2) { jump_list.cur = 0; open_dlg(DLG_JUMP_SYS); }
    }
    int cols = game_columns(4), kind = games_covers ? PIN_ART_COVER : PIN_ART_CARD;
    float gx = CARD_COL_GAP, tw = ((float)W - 2 * SX - (cols - 1) * gx) / cols, th = game_art_height(tw);
    float pitch = CART_HEADER_H + th + CARD_ROW_GAP + 20, y0 = 294;
    float left = SX;
    float edge = (float)W - SX;                           // ... and where a focused cart is kept inside
    clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
    for (int k = 0; k < n; k++) {
        const char *fmt = games[cg_first[k]].format;
        if (strcmp(cr_seen[k], fmt)) { snprintf(cr_seen[k], sizeof cr_seen[k], "%s", fmt); cr_x[k] = cr_tx[k] = 0; cr_selected[k] = 0; }
        float top = cg_y[k] = y0 + k * pitch, ry = top + CART_HEADER_H, y = ry - *sc;
        if (k == cg_jump) {                               // the jump list chose it: its row at the top, focus on its banner
            *st = top - CONTENT_TOP - 40;
            if (*st < 0) *st = 0;
            focus = SYS_BANNER_ID(k);
            scroll_hold = 1;                              // (no keep_visible pull until a key)
            cg_jump = -1;
        }
        int bf = system_banner(k, top - *sc);
        if (bf) {
            bgh_note('f', fmt);
            keep_visible(st, top, ry + th + CARD_INFO_H, CONTENT_TOP, HINT_Y);
            if (bf == 2 || key_info) push_page(PG_SYSTEM, fmt);
        }
        int vis = y < H + 40 && y + th + CARD_INFO_H > CLIP_TOP - 40;
        float a0 = ugfx_alpha();
        for (int v = 0; v < cg_count[k]; v++) {
            int i = cr_games[cr_start[k] + v];
            float lx = left + v * (tw + gx), x = lx - cr_x[k];
            float dist = !vis ? (y > H ? y - H : CLIP_TOP - (y + th)) : x > W ? x - W : x + tw < left ? left - (x + tw) : -1;
            prefetch_consider(i, kind, dist, 2 * (tw + gx));
            int fo;
            float la = clampf(1 - (left - x) / (tw * 0.6f), 0, 1);   // leaving on the left: fades out
            if (!vis || x > W + 40 || la <= 0.01f) fo = card_item(ID_GAME(i), x, y, tw, games_covers, 0);
            else {
                ugfx_set_alpha(a0 * la);
                char sz[32], detail[96], age[24];
                badge_t b[2];
                int nb = 0;
                const ui_susp_t *gs = susp_of(games[i].id);
                if (gs) b[nb++] = (badge_t){ BD_SUSPENDED, UI_ICON_PAUSE, lrun_is(games[i].id) ? "Running" : gs->in_ram == 1 ? "Paused" : "Suspended" };
                else if (!games[i].playable) b[nb++] = (badge_t){ BD_UPDATE, UI_ICON_UPDATE, "Needs an update" };
                nb += age_badge(&b[nb], age, sizeof age, games[i].age_system, games[i].age_value);
                fo = card_open(ID_GAME(i), x, y, tw, games[i].id, games[i].title, games_covers, 0,
                           games[i].engine_pinned ? games[i].format : 0, games[i].engine_name);
                fmt_item_size(sz, sizeof sz, games[i].size_bytes);
                snprintf(detail, sizeof detail, "%s%s%s", games[i].category[0] ? games[i].category : "Game", size_sep(sz), sz);
                card_info(x, y + th, tw, games[i].title, detail, b, nb, 0, 0);
                card_close();                             // the banner carries the wordmark
                ugfx_set_alpha(a0);
            }
            if (fo) {
                cr_selected[k] = v;
                if (lx - cr_tx[k] < left) cr_tx[k] = lx - left;
                if (lx + tw - cr_tx[k] > edge) cr_tx[k] = lx + tw - edge;
                keep_visible(st, top, ry + th + CARD_INFO_H, CONTENT_TOP, HINT_Y);
            }
            if (fo == 2) { if (games[i].playable) launch_game(i); else push_page(PG_GAME, games[i].id); }
            if (fo && key_info) push_page(PG_GAME, games[i].id);
        }
        cr_x[k] = approach(cr_x[k], cr_tx[k], 16);
    }
    clip_pop();
    bottom_fade(170);
}

// ------------------------------------------------------------------ one system's page
// PG_SYSTEM (p->id: the format): all of the system's carts in a grid, under a
// toolbar: the engine that runs them (and the others installed that can, to
// switch to: the system's default engine, pin_shell_format_set_default, as in
// Settings > Engines), the order, a search field and filter chips. The order
// and the view are kept for the session; the search and filter start afresh
// for each system. The list is worked out again only when one of them, or the
// library, changes (sp_build), never per frame.
enum { SO_AZ, SO_ZA, SO_PLAYED, SO_ADDED, SO_SIZE, SO_N };
static const char *const sys_sort_label[SO_N] = { "Name A\xE2\x80\x93Z", "Name Z\xE2\x80\x93" "A", "Recently played", "Recently added", "Largest first" };
enum { SF_ALL, SF_PLAYED, SF_NEW, SF_SUSP, SF_CAT };
static int sp_sort;                                   // SO_*
static int sp_filt;                                   // SF_*, or SF_CAT + n: the n-th category
static char sp_fmt[33];                               // the system these are for
static char sp_cats[12][33];                          // its carts' categories (genres), A to Z
static int sp_ncat;
static int *sp_list, sp_cap, sp_n, sp_all;            // the carts shown (games[] indices), how many it has
static long long *sp_added;                           // install times (ui_app_time) of games[], for "Recently added"
static int sp_cat_of(int i)                           // games[i]'s category among sp_cats, -1 none
{
    for (int c = 0; c < sp_ncat; c++) if (!strcasecmp(sp_cats[c], games[i].category)) return c;
    return -1;
}
static int sp_cmp(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b, r = 0;
    switch (sp_sort) {
    case SO_ZA:     r = strcasecmp(games[y].title, games[x].title); break;
    case SO_PLAYED: r = (games[y].last_played > games[x].last_played) - (games[y].last_played < games[x].last_played); break;
    case SO_ADDED:  r = sp_added ? (sp_added[y] > sp_added[x]) - (sp_added[y] < sp_added[x]) : 0; break;
    case SO_SIZE:   r = (games[y].size_bytes > games[x].size_bytes) - (games[y].size_bytes < games[x].size_bytes); break;
    }
    if (!r) r = strcasecmp(games[x].title, games[y].title);
    return r ? r : (x > y) - (x < y);
}
static int sp_match(const char *title, const char *q)  // every word of q is in the title (any case)
{
    char w[48];
    for (const char *p = q; *p; ) {
        while (*p == ' ') p++;
        int n = 0;
        while (p[n] && p[n] != ' ' && n < 47) n++;
        if (!n) break;
        memcpy(w, p, (size_t)n); w[n] = 0;
        int hit = 0;
        for (const char *t = title; *t && !hit; t++) if (!strncasecmp(t, w, (size_t)n)) hit = 1;
        if (!hit) return 0;
        p += n;
    }
    return 1;
}
static void sp_build(const char *fmt)
{
    static uint32_t gen = 0xFFFFFFFEu;
    static unsigned seen_susp;
    static int seen_sort = -1, seen_filt = -1, seen_ng = -1;
    static char seen_q[48], seen_fmt[33];
    if (strcmp(sp_fmt, fmt)) {                        // another system: its own search and filter
        snprintf(sp_fmt, sizeof sp_fmt, "%s", fmt);
        sp_q[0] = 0; sp_filt = SF_ALL;
    }
    if (gen == games_gen_seen && games_gen_seen != 0xFFFFFFFFu && seen_ng == ngames && seen_sort == sp_sort &&
        (sp_filt != SF_SUSP || seen_susp == susp_revision) && seen_filt == sp_filt && !strcmp(seen_q, sp_q) && !strcmp(seen_fmt, fmt)) return;
    seen_susp = susp_revision;
    int lib = gen != games_gen_seen || seen_ng != ngames || strcmp(seen_fmt, fmt);
    gen = games_gen_seen; seen_ng = ngames; seen_sort = sp_sort; seen_filt = sp_filt;
    snprintf(seen_q, sizeof seen_q, "%s", sp_q); snprintf(seen_fmt, sizeof seen_fmt, "%s", fmt);
    if (ngames > sp_cap) {
        int *l = realloc(sp_list, sizeof *l * (size_t)(ngames + 64));
        long long *t = realloc(sp_added, sizeof *t * (size_t)(ngames + 64));
        if (l) sp_list = l;
        if (t) sp_added = t;
        if (!l || !t) { sp_n = sp_all = 0; return; }
        sp_cap = ngames + 64;
        lib = 1;
    }
    if (lib) {                                        // the library changed: categories and install times again
        sp_ncat = 0;
        for (int i = 0; i < ngames; i++) {
            if (strcmp(games[i].format, fmt)) continue;
            sp_added[i] = ui_app_time ? pf_app_time(games[i].id) : 0;
            if (games[i].category[0] && sp_cat_of(i) < 0 && sp_ncat < 12) snprintf(sp_cats[sp_ncat++], 33, "%s", games[i].category);
        }
        for (int a = 1; a < sp_ncat; a++)
            for (int b = a; b > 0 && strcasecmp(sp_cats[b - 1], sp_cats[b]) > 0; b--) {
                char t[33]; memcpy(t, sp_cats[b], 33); memcpy(sp_cats[b], sp_cats[b - 1], 33); memcpy(sp_cats[b - 1], t, 33);
            }
        if (sp_filt >= SF_CAT + sp_ncat) sp_filt = SF_ALL;
    }
    sp_n = sp_all = 0;
    for (int i = 0; i < ngames; i++) {
        if (strcmp(games[i].format, fmt)) continue;
        sp_all++;
        int ok = sp_filt == SF_ALL ? 1 : sp_filt == SF_PLAYED ? games[i].last_played > 0 : sp_filt == SF_NEW ? games[i].last_played <= 0 :
                 sp_filt == SF_SUSP ? susp_of(games[i].id) != 0 : sp_cat_of(i) == sp_filt - SF_CAT;
        if (ok && sp_q[0]) ok = sp_match(games[i].title, sp_q);
        if (ok) sp_list[sp_n++] = i;
    }
    qsort(sp_list, (size_t)sp_n, sizeof *sp_list, sp_cmp);
}

// The engine switcher (DLG_ENGINE): the engines that can run the system, the
// current one marked; a row makes it the system's default engine.
#define ENGINE_LIST_ID (ULIST_ID_MIN + 0x180000)
static ulist_t engine_list;
static char eng_dlg_fmt[33], eng_dlg_cart[65];
static int engine_choice(const struct pin_format_info *f, const struct pin_app_info *g)
{
    if (!g) return f->default_engine;
    if (g->engine_pinned)
        for (int i = 0; i < f->n_engines; i++) if (!strcmp(g->engine_id, f->engines[i].id)) return i + 1;
    return 0;
}
static void choose_engine(const struct pin_format_info *f, const struct pin_app_info *g)
{
    snprintf(eng_dlg_fmt, sizeof eng_dlg_fmt, "%s", f->format);
    snprintf(eng_dlg_cart, sizeof eng_dlg_cart, "%s", g ? g->id : "");
    engine_list.cur = engine_choice(f, g);
    if (engine_list.inited) ulist_reset(&engine_list);
    open_dlg(DLG_ENGINE);
}
static void engine_list_get(ulist_t *L, int i, ulist_row_t *r)
{
    (void)L;
    const struct pin_format_info *f = format_info(eng_dlg_fmt);
    if (!f) return;
    int gi = eng_dlg_cart[0] ? game_index(eng_dlg_cart) : -1;
    const struct pin_app_info *g = gi >= 0 ? &games[gi] : 0;
    if (i == engine_choice(f, g)) { r->badge = "Current"; r->bcol = TK_SUCCESS; }
    r->icon = UI_ICON_GAMEPAD;
    if (g && !i) {
        r->title = "Use system default";
        r->value = f->engines[f->default_engine].name;
    } else if (g && i == f->n_engines + 1) {
        r->title = "Engine details";
        r->value = g->engine_name;
        r->chevron = 1;
    } else {
        if (g) i--;
        if (i < 0 || i >= f->n_engines) return;
        r->title = f->engines[i].name;
        r->value = f->engines[i].version_name;
    }
}
static void cart_engine_set(const struct pin_format_info *f, const struct pin_app_info *g, int row)
{
    if (row == f->n_engines + 1) { open_details(g->engine_id); return; }
    if (row == engine_choice(f, g)) return;
    const char *eid = row ? f->engines[row-1].id : "";
    if (pin_shell_game_set_engine(g->id, eid)) {
        snd(PIN_SHELL_SOUND_ERROR);
        toast(TO_WARN, UI_ICON_ALERT, "Engine not changed", "Try again in a moment");
        return;
    }
    games_gen_seen = 0xFFFFFFFFu;
    toast(TO_OK, UI_ICON_CHECK, row ? "Cart engine changed" : "Using system default",
          f->engines[row ? row-1 : f->default_engine].name);
}
static void sys_engine_set(const struct pin_format_info *f, int e)
{
    if (!f || e < 0 || e >= f->n_engines || e == f->default_engine) return;
    char c[160], name[64], fname[64];
    snprintf(name, sizeof name, "%s", f->engines[e].name);
    snprintf(fname, sizeof fname, "%s", f->name[0] ? f->name : f->format);
    if (pin_shell_format_set_default(f->format, f->engines[e].id) != 0) {
        snd(PIN_SHELL_SOUND_ERROR);
        toast(TO_WARN, UI_ICON_ALERT, "Engine not changed", "Try again in a moment");
        return;
    }
    games_gen_seen = 0xFFFFFFFFu;                     // the games' engine_name and the formats are read again
    snprintf(c, sizeof c, "%s now defaults to %s", fname, name);
    toast(TO_OK, UI_ICON_CHECK, "Default engine changed", c);
}
static void draw_engine_dialog(void)
{
    const struct pin_format_info *f = format_info(eng_dlg_fmt);
    if (!f || f->n_engines <= 0) { close_dlg(); return; }
    int gi = eng_dlg_cart[0] ? game_index(eng_dlg_cart) : -1;
    if (eng_dlg_cart[0] && gi < 0) { close_dlg(); return; }
    const struct pin_app_info *g = gi >= 0 ? &games[gi] : 0;
    int rows = f->n_engines + (g ? 2 : 0);
    float dw = 900, rh = 88, lh = fminf(rows * rh + 2 * ULIST_PAD, 560);
    float dh = 40 + 56 + 8 + 32 + 24 + lh + 40, dx = (W - dw) / 2, dy = (H - dh) / 2;
    ugfx_surface(dx, dy, dw, dh, TK_RADIUS_XL, USURF_DIALOG, TK_GRAPHITE);
    char t[96];
    snprintf(t, sizeof t, "Engine for %s", g ? g->title : f->name[0] ? f->name : f->format);
    ugfx_text_fit(UI_FONT_DIALOG, dx + 40, dy + 40, INK, t, dw - 80);
    ugfx_text_fit(UI_FONT_META, dx + 40, dy + 40 + 56 + 8, MUTED, g ? "Only this cart changes. Saves stay with the cart." :
                  "Applies to every cart without its own engine choice.", dw - 80);
    engine_list.id0 = ENGINE_LIST_ID;
    engine_list.row_h = rh;
    engine_list.get = engine_list_get;
    if (engine_list.count != rows) { if (engine_list.inited) ulist_reset(&engine_list); engine_list.count = rows; }
    if (focus < ENGINE_LIST_ID || focus >= ENGINE_LIST_ID + rows)
        focus = ENGINE_LIST_ID + engine_choice(f, g);
    int ch = ulist(&engine_list, dx + 24, dy + 40 + 56 + 8 + 32 + 24, dw - 48, lh, frame_pressed, 0);
    if (ch >= 0 && ch < rows) {
        close_dlg();
        if (g) cart_engine_set(f, g, ch);
        else sys_engine_set(f, ch);
    }
}

// A toolbar pill: icon, a small label ("Engine") and a value; returns the item state.
// chev: a down chevron after the value (OK opens a choice).
static int sys_tool(int id, float x, float y, int icon, const char *label, const char *value, int chev, float *w_out)
{
    float h = 52, lw = label ? ugfx_text_w(UI_FONT_META, label) + 8 : 0, vw = ugfx_text_w(UI_FONT_META_BOLD, value);
    vw = fminf(vw, 310);  // keep long engine names clear of search and the view switch
    float w = 20 + 24 + 12 + lw + vw + (chev ? 8 + 20 : 0) + 24;
    int f = focusable(id, x, y, w, h, h / 2, 0);
    chip_surface(x, y, w, h, 0, 0);
    ugfx_icon(icon, x + 20, y + 14, 24, f ? INK : MUTED);
    if (label) ugfx_text(UI_FONT_META, x + 56, vc(UI_FONT_META, y, h), MUTED, label);
    ugfx_text_fit(UI_FONT_META_BOLD, x + 56 + lw, vc(UI_FONT_META_BOLD, y, h), INK, value, vw);
    if (chev) ugfx_icon_rot(UI_ICON_CHEVRON, x + 56 + lw + vw + 8 + 10, y + h / 2, 20, 1.5707963f, f ? TK_RASPBERRY_LIGHT : MUTED);
    fx_end();
    *w_out = w;
    return f;
}

static void draw_system_page(page_t *p)
{
    int si = find_system(p->id);
    const struct pin_format_info *fi = format_info(p->id);
    if (si < 0 && !fi && !system_games(p->id)) { pop_page(); return; }
    const char *fname = si >= 0 ? systems[si].name : fi && fi->name[0] ? fi->name : p->id;
    float *sc = &p->scroll, *st = &p->scroll_t, s = *sc;
    char hk[sizeof p->id + 1];
    snprintf(hk, sizeof hk, "f%s", p->id);
    bg_hero(bg_place(), hk, 1);                           // the system's hero, then the focused cart's
    sp_build(p->id);
    // The shelf can still have assigned focus to its view switch on the previous frame.
    if (!p->system_opened && dlg == DLG_NONE) {
        focus = sp_n ? ID_GAME(sp_list[0]) : 2800;
        p->system_opened = 1;
    }

    // heading: the wordmark (else the name) and what the system is
    float y = 132 - s;
    int cur = game_id_index(focus);
    const char *provider = cur >= 0 && !strcmp(games[cur].format, p->id) ? games[cur].engine_id : 0;
    const tce_t *l = engine_art(p->id, provider, PIN_ART_LOGO);
    if (l) {
        float lw = 520, lh = lw / l->aspect;
        if (lh > 96) { lh = 96; lw = lh * l->aspect; }
        system_wordmark(l, SX, y, lw, lh);
        y += lh + 14;
    } else {
        ugfx_text_fit(UI_FONT_TITLE_1, SX, y, INK, fname, 1100);
        y += ugfx_line(UI_FONT_TITLE_1) + 10;
    }
    char m[160];
    if (si >= 0) sys_meta(m, sizeof m, &systems[si], 0);
    else snprintf(m, sizeof m, "%d game%s", sp_all, sp_all == 1 ? "" : "s");
    ugfx_text_fit(UI_FONT_LABEL, SX, y, MUTED, m, 1100);

    // toolbar: engine, order, search; the view switch at the right
    float ty = 300 - s, tx = SX, w;
    int de = fi && fi->default_engine >= 0 && fi->default_engine < fi->n_engines ? fi->default_engine : -1;
    int ne = fi ? fi->n_engines : 0;
    char ev[96];
    if (de >= 0) snprintf(ev, sizeof ev, "%s", fi->engines[de].name);
    else snprintf(ev, sizeof ev, "None installed \xC2\xB7 get one");
    int ef = sys_tool(2800, tx, ty, UI_ICON_GAMEPAD, "Default engine", ev, ne > 1, &w);
    if (ef) keep_visible(st, 0, ty + s + 52, CONTENT_TOP, HINT_Y);
    if (ef == 2) {
        if (ne > 1) choose_engine(fi, 0);
        else if (de >= 0) { if (open_details(fi->engines[de].id)) return; }   // the only one: its page
        else if (pin_shell_store_state() == PIN_STORE_READY) open_engine_for(p->id);
        else toast(TO_INFO, UI_ICON_ALERT, "The store is offline", "Engines come from the store");
    }
    if (ef && key_info && de >= 0 && open_details(fi->engines[de].id)) return;
    tx += w + 28;
    if (ne > 1) {                                        // how many there are to choose from
        char alt[40];
        snprintf(alt, sizeof alt, "%d engines", ne);
        ugfx_text(UI_FONT_META, tx, vc(UI_FONT_META, ty, 52), MUTED, alt);
        tx += ugfx_text_w(UI_FONT_META, alt) + 28;
    } else tx += 16;
    int of = sys_tool(2801, tx, ty, UI_ICON_SLIDERS, "Order", sys_sort_label[sp_sort], 0, &w);
    if (of) keep_visible(st, 0, ty + s + 52, CONTENT_TOP, HINT_Y);
    if (of == 2) { sp_sort = (sp_sort + 1) % SO_N; if (sp_sort == SO_ADDED && !ui_app_time) sp_sort++; sp_build(p->id); }
    tx += w + 12;
    {                                                    // search (the store's field)
        float fw = fminf(360, W - SX - 184 - 28 - tx), fh = 52;
        int on = text_active && txt_buf == sp_q;
        int f = focusable(2802, tx, ty, fw, fh, fh / 2, 0);
        if (f) keep_visible(st, 0, ty + s + fh, CONTENT_TOP, HINT_Y);
        if (f == 2) { text_active = !on; txt_buf = sp_q; txt_cap = sizeof sp_q; on = text_active; }
        if (!f && on) { text_active = 0; on = 0; }
        ugfx_surface(tx, ty, fw, fh, fh / 2, USURF_FIELD, TK_GRAPHITE);
        if (!ugfx_glass() || on) ugfx_rrect_line(tx, ty, fw, fh, fh / 2, 2, on ? TK_RASPBERRY_LIGHT : TK_SLATE);
        ugfx_icon(UI_ICON_SEARCH, tx + 20, ty + 14, 24, MUTED);
        char ph[80];
        snprintf(ph, sizeof ph, "Search %s", si >= 0 ? systems[si].short_name : fname);
        float qw = ugfx_text_fit(UI_FONT_META, tx + 56, vc(UI_FONT_META, ty, fh), sp_q[0] ? INK : MUTED, sp_q[0] || on ? sp_q : ph, fw - 76);
        if (on && ((now_ms / 500) & 1)) ugfx_rect(tx + 58 + (sp_q[0] ? qw : 0), ty + 12, 2, fh - 24, TK_RASPBERRY_LIGHT);
        fx_end();
    }
    game_view_switch(ty);

    // filter chips
    float cy = ty + 72, cx = SX, right = W - SX - 200;  // room for the count
    {
        const char *lab[4 + 12];
        int nl = 0;
        lab[nl++] = "All"; lab[nl++] = "Played"; lab[nl++] = "Not played yet"; lab[nl++] = "Suspended";
        for (int c = 0; c < sp_ncat; c++) lab[nl++] = sp_cats[c];
        for (int c = 0; c < nl; c++) {
            float cw2 = ugfx_text_w(UI_FONT_META_BOLD, lab[c]) + 40;
            if (cx + cw2 > right) { cx = SX; cy += 72; right = W - SX; }
            int on = sp_filt == c;
            int cf = focusable(2810 + c, cx, cy, cw2, 52, 26, 0);
            if (cf) keep_visible(st, 0, cy + s + 52, CONTENT_TOP, HINT_Y);
            chip_surface(cx, cy, cw2, 52, on, 0);
            ugfx_text(UI_FONT_META_BOLD, cx + 20, vc(UI_FONT_META_BOLD, cy, 52), on ? TK_VOID : cf ? INK : MUTED, lab[c]);
            fx_end();
            if (cf == 2 && !on) { sp_filt = c; sp_build(p->id); }
            cx += cw2 + 12;
        }
        char cnt[48];
        if (sp_n == sp_all) snprintf(cnt, sizeof cnt, "%d game%s", sp_all, sp_all == 1 ? "" : "s");
        else snprintf(cnt, sizeof cnt, "%d of %d", sp_n, sp_all);
        ugfx_tnum(1);
        text_r(UI_FONT_META, W - SX, vc(UI_FONT_META, ty + 72, 52), MUTED, cnt);
        ugfx_tnum(0);
    }

    // the grid
    int cols = game_columns(4), kind = games_covers ? PIN_ART_COVER : PIN_ART_CARD;
    float gx = CARD_COL_GAP, gy = CARD_ROW_GAP, tw = ((float)W - 2 * SX - (cols - 1) * gx) / cols, th = game_art_height(tw), gy0 = cy + s + 52 + 40;
    clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
    for (int v = 0; v < sp_n; v++) {
        int i = sp_list[v];
        float lx = SX + (v % cols) * (tw + gx), ly = gy0 + (v / cols) * (th + gy), yy = ly - s;
        float dist = yy + th < CONTENT_TOP ? CONTENT_TOP - (yy + th) : yy > H ? yy - H : -1;
        prefetch_consider(i, kind, dist, 2 * (th + gy));
        int fo;
        if (yy > H + 40 || yy + th + 90 < 0) fo = card_item(ID_GAME(i), lx, yy, tw, games_covers, 0);
        else {
            char sz[32], l1[96], ab[24], when[40];
            badge_t b[2];
            int nb = 0;
            const ui_susp_t *gs = susp_of(games[i].id);
            if (gs) b[nb++] = (badge_t){ BD_SUSPENDED, UI_ICON_PAUSE, lrun_is(games[i].id) ? "Running" : gs->in_ram == 1 ? "Paused" : "Suspended" };
            else if (!games[i].playable) b[nb++] = (badge_t){ BD_UPDATE, UI_ICON_UPDATE, "Needs an update" };
            nb += age_badge(&b[nb], ab, sizeof ab, games[i].age_system, games[i].age_value);
            fo = card_open(ID_GAME(i), lx, yy, tw, games[i].id, games[i].title, games_covers, 0,
                           games[i].engine_pinned ? games[i].format : 0, games[i].engine_name);
            if (sp_sort == SO_PLAYED) {                  // the line under the title follows the order
                if (games[i].last_played > 0) { fmt_when(when, sizeof when, games[i].last_played); snprintf(l1, sizeof l1, "Played %s", when); }
                else snprintf(l1, sizeof l1, "Not played yet");
            } else {
                fmt_item_size(sz, sizeof sz, games[i].size_bytes);
                snprintf(l1, sizeof l1, "%s%s%s", games[i].category[0] ? games[i].category : "Game", size_sep(sz), sz);
            }
            card_info(lx, yy + th, tw, games[i].title, l1, b, nb, 0, 0);
            card_close();
        }
        if (fo) keep_visible(st, ly, ly + th + 80, CONTENT_TOP, HINT_Y);
        if (fo == 2) { if (games[i].playable) launch_game(i); else push_page(PG_GAME, games[i].id); }
        if (fo && key_info) push_page(PG_GAME, games[i].id);
    }
    clip_pop();
    if (!sp_n) {
        char t[96];
        if (sp_all) {
            snprintf(t, sizeof t, "Nothing matches%s%s", sp_q[0] ? " \xE2\x80\x9C" : "", sp_q[0] ? sp_q : "");
            if (sp_q[0]) strncat(t, "\xE2\x80\x9D", sizeof t - strlen(t) - 1);
            float ey = empty_state(SX, gy0 - s, 900, UI_ICON_SEARCH, MUTED, t, "Try another search or filter.");
            if (button(1391, SX, ey, "Show all", UI_ICON_REFRESH, BTN_GLASS) == 2) { sp_q[0] = 0; sp_filt = SF_ALL; sp_build(p->id); }
        } else {
            snprintf(t, sizeof t, "No %s games on this card yet", si >= 0 ? systems[si].short_name : fname);
            float ey = empty_state(SX, gy0 - s, 900, UI_ICON_GAMEPAD, MUTED, t, "Get them from the store and they\xE2\x80\x99re installed here.");
            if (pin_shell_store_state() == PIN_STORE_READY && button(1390, SX, ey, "Browse the store", UI_ICON_SEARCH, BTN_PRIMARY) == 2) go_screen(SCR_STORE);
        }
    }
    bottom_fade(170);
}
// Host tours: 0 rows on Carts, 1 the focused row (its tile or a cart: -1 none),
// 2 carts on the system page, 3 all its carts, 4 its order, 5 its filter,
// 6 the first one shown (games[] index), 7 1 = in order, 8 the engine dialog is open
int ui_test_carts(int what)
{
    switch (what) {
    case 0: return ncg;
    case 1:
        for (int k = 0; k < ncg; k++) {
            if (focus == SYS_BANNER_ID(k)) return k;
            for (int v = 0; v < cg_count[k]; v++) if (focus == ID_GAME(cr_games[cr_start[k] + v])) return k;
        }
        return -1;
    case 2: return sp_n;
    case 3: return sp_all;
    case 4: return sp_sort;
    case 5: return sp_filt;
    case 6: return sp_n ? sp_list[0] : -1;
    case 7: for (int v = 1; v < sp_n; v++) if (sp_cmp(&sp_list[v - 1], &sp_list[v]) > 0) return 0; return 1;
    case 8: return dlg == DLG_ENGINE;
    case 9: {
        const struct pin_format_info *f = format_info(sp_fmt);
        return f ? f->default_engine : -1;
    }
    case 10: return sp_n && focus == ID_GAME(sp_list[0]);
    case 11: return game_id_index(focus) >= 0;
    case 12: {
        page_t *p = top_page();
        int gi = p && p->type == PG_GAME ? game_index(p->id) : -1;
        if (gi < 0) return -1;
        const struct pin_format_info *f = format_info(games[gi].format);
        if (!f) return -1;
        for (int j = 0; j < f->n_engines; j++)
            if (!strcmp(f->engines[j].id, games[gi].engine_id))
                return games[gi].engine_pinned ? j + 1 : j == f->default_engine ? 0 : -1;
        return -1;
    }
    }
    return -1;
}
void ui_test_carts_search(const char *q) { snprintf(sp_q, sizeof sp_q, "%s", q ? q : ""); }

// ------------------------------------------------------------------ Store
static void go_engines_settings(void);
// The main action(s) for a store game (featured banner + detail page).
static void request_store_update(const struct pin_store_game *game)
{
    if (!has_service(PIN_DASH_INSTALL)) return;
    int origin=PIN_SHELL_ORIGIN_GONE,n=pin_shell_app_count();
    for(int i=0;i<n;i++){struct pin_app_info app;if(!pin_shell_app_get(i,&app)&&!strcmp(app.id,game->id)){origin=pin_shell_app_origin(i);break;}}
    if(origin!=PIN_SHELL_ORIGIN_SIDELOADED){
        if(!store_request(game->id, 1))toast(TO_INFO,UI_ICON_DOWNLOAD,"Updating",game->title);
        else toast(TO_WARN,UI_ICON_ALERT,"Update not started","Check the app's original store and try again");
        return;
    }
    stores_refresh();int selected=store_pick,from=installed_version(game->id);
    struct pin_store_info store;struct pin_store_detail detail;
    if(selected<0){
        // "All stores": the store to attach it to is the one that has it, newest version first (the
        // dialog that follows names the store). A bridge is another catalogue, not a store to update from.
        int best=-1,bestv=0,loading=0;
        for(int i=0;i<nstores;i++){
            if(!stores[i].enabled||!stores[i].id[0]||bridge_pkg(i))continue;
            int r=pin_shell_store_detail_at(i,game->id,&detail);
            if(r>0)loading=1;
            else if(!r&&detail.s.latest_version>bestv){best=i;bestv=detail.s.latest_version;}
        }
        if(best<0||(loading&&bestv<=from)){
            if(loading)toast(TO_INFO,UI_ICON_DOWNLOAD,"Loading store details","Try Update again in a moment");
            else toast(TO_WARN,UI_ICON_ALERT,"No store has this one","It was copied onto the card by hand. Turn on the store it came from in Settings > Stores");
            return;
        }
        selected=best;
    }
    if(pin_shell_store_info(selected,&store)||!store.enabled||!store.id[0]){
        toast(TO_WARN,UI_ICON_ALERT,"Choose a store","Select the store to attach this local installation to");return;
    }
    int ready=pin_shell_store_detail_at(selected,game->id,&detail);
    if(ready){toast(TO_INFO,UI_ICON_DOWNLOAD,"Loading store details","Try Update again when this store is ready");return;}
    if(from<1||detail.s.latest_version<=from){toast(TO_INFO,UI_ICON_INFO,"No newer version","The local installation was kept");return;}
    memset(&adopt_update,0,sizeof adopt_update);adopt_update.store=selected;adopt_update.from=from;adopt_update.to=detail.s.latest_version;
    snprintf(adopt_update.id,sizeof adopt_update.id,"%s",game->id);snprintf(adopt_update.title,sizeof adopt_update.title,"%s",game->title);
    snprintf(adopt_update.store_id,sizeof adopt_update.store_id,"%s",store.id);snprintf(adopt_update.store_name,sizeof adopt_update.store_name,"%s",store.name);
    snprintf(adopt_update.version_name,sizeof adopt_update.version_name,"%s",detail.s.version_name);
    open_dlg(DLG_ADOPT_UPDATE);
}

// Installed games use the same actions in the Store, during updates
// and after a failed download. The installed copy supplies Duo capability.
static float store_play(int id, int duo_button_id, float x, float y, const char *app, int style)
{
    int gi = game_index(app);
    if (button(id, x, y, "Play", UI_ICON_PLAY, style) == 2) launch_game(gi);
    x += btn_w("Play", UI_ICON_PLAY, 0) + TK_SPACE_2;
    return duo_button(gi, duo_button_id, x, y);
}

#ifdef PIN_SHELL_HAS_DASHBOARDS
static struct pin_dashboard_info chosen_dash;

static void ask_dashboard(const struct pin_dashboard_info *d)
{
    chosen_dash = *d;
    open_dlg(DLG_DASHBOARD);
}

static int installed_dashboard(const char *id, struct pin_dashboard_info *out)
{
    int n = pin_shell_dashboard_count();
    for (int i = 0; i < n; i++) {
        struct pin_dashboard_info d;
        if (!pin_shell_dashboard_get(i, &d) && !strcmp(d.id, id)) {
            *out = d;
            return 1;
        }
    }
    return 0;
}

static float dashboard_actions(int id, float x, float y, const struct pin_store_game *s,
                               const struct pin_dl_status *ds, int details)
{
    struct pin_dashboard_info d = {0};
    installed_dashboard(s->id, &d);
    int busy = ds->state >= PIN_DL_QUEUED && ds->state <= PIN_DL_INSTALLING;
    int failed = ds->state == PIN_DL_FAILED;
    char label[64];
    const char *reason = store_of(s) != 0 ? "Use the system Store" :
                         d.running ? "Current dashboard" :
                         d.version ? NULL :
                         s->needs_console_update ? "Needs a console update" :
                         card_state() != PIN_CARD_READY ? "Insert a game card" : NULL;
    if (busy) snprintf(label, sizeof label, "Installing   %d%%", ds->progress/10);
    else snprintf(label, sizeof label, "%s", reason ? reason : d.version ? "Make default" :
                  failed ? "Try again" : "Install dashboard");
    int icon = d.version ? UI_ICON_HOME : UI_ICON_DOWNLOAD;
    if (button(id + 1, x, y, label, icon, busy || reason ? BTN_DISABLED : BTN_PRIMARY) == 2 && !busy && !reason) {
        if (d.version) ask_dashboard(&d);
        else if (pin_shell_dashboard_install(s->id))
            toast(TO_WARN, UI_ICON_ALERT, "Could not start the install", "Check the system Store and any active downloads");
        else toast(TO_INFO, UI_ICON_DOWNLOAD, "Installing dashboard", s->title);
    }
    x += btn_w(label, icon, 0) + TK_SPACE_2;
    if (details) {
        if (button(id + 4, x, y, "Details", UI_ICON_INFO, BTN_GLASS) == 2) push_page(PG_STORE_GAME, s->id);
        x += btn_w("Details", UI_ICON_INFO, 0) + TK_SPACE_2;
    }
    if (failed && !reason) ugfx_text_fit(UI_FONT_META, x, y+22, TK_WARNING, ds->error, 550);
    return x;
}
#endif

static float store_actions(int id0, float x, float y, const struct pin_store_game *s, int with_details)
{
    int iv = installed_version(s->id);
    int source = host.offer ? (store_pick >= 0 ? store_pick : store_of(s)) : -1;
    int supported = has_service(PIN_DASH_INSTALL) &&
        (!host.offer || !host.offer(source, s->id, s->latest_version, 0));
    if (!supported && (iv < 0 || !host.offer)) {
        if (with_details) {
            if (button(id0 + 4, x, y, "Details", UI_ICON_INFO, BTN_PRIMARY) == 2) push_page(PG_STORE_GAME, s->id);
            x += btn_w("Details", UI_ICON_INFO, 0) + TK_SPACE_2;
        }
        ugfx_text(UI_FONT_META, x + TK_SPACE_3, y + 22, MUTED, "Browse only on this system");
        return x + 360;
    }
    int duo_button_id = id0 == 750 ? 719 : id0 + 9;    // keep the same focus id on the game page
    struct pin_dl_status ds;
    pin_shell_download_status(s->id, &ds);
#ifdef PIN_SHELL_HAS_DASHBOARDS
    if (!strcmp(s->type, "shell")) return dashboard_actions(id0, x, y, s, &ds, with_details);
#endif
    int cs = host.offer ? PIN_CARD_READY : card_state();
    struct pin_account ac;
    pin_shell_account(&ac);
    int busy = ds.state == PIN_DL_QUEUED || ds.state == PIN_DL_DOWNLOADING || ds.state == PIN_DL_INSTALLING;
    float gap = TK_SPACE_2;
    if (supported && ds.state == PIN_DL_FAILED && cs == PIN_CARD_READY) {
        int upd = iv >= 0;
        if (button(id0 + 7, x, y, "Try again", UI_ICON_REFRESH, BTN_PRIMARY) == 2) {
            if(host.offer)host.offer(source,s->id,s->latest_version,1);
            else if(upd)request_store_update(s);
            else if(!store_request(s->id, 0))toast(TO_INFO,UI_ICON_DOWNLOAD,"Installing",s->title);
        }
        x += btn_w("Try again", UI_ICON_REFRESH, 0) + gap;
        if (upd) x = store_play(id0 + 1, duo_button_id, x, y, s->id, BTN_GLASS);
        const char *e = ds.error, *why = upd ? "The update didn\xE2\x80\x99t download." : "The download didn\xE2\x80\x99t finish.";
        const char *how = !strcmp(e,"FULL") ? "Remove a game to free a cartridge slot." :
                          strstr(e, "404") || strstr(e, "410") ? "The store doesn\xE2\x80\x99t have this version right now. Try again later." :
                          strstr(e, "HTTP 5") ? "The store had a problem. Try again in a moment." :
                          strstr(e, "space") || strstr(e, "full") ? "There isn\xE2\x80\x99t enough space on the game card." :
                          strstr(e, "HTTP") ? "The store turned it down. Try again later." :
                          "Check the network and try again.";
        ugfx_icon(UI_ICON_ALERT, x + 8, y + 8, 28, TK_WARNING);
        ugfx_text_fit(UI_FONT_LABEL, x + 48, y + 4, INK, why, (float)W - SX - x - 48);
        char m[160];
        snprintf(m, sizeof m, "%s%s%s%s", how, e[0] ? " (" : "", e, e[0] ? ")" : "");
        ugfx_text_fit(UI_FONT_META, x + 48, y + 40, MUTED, m, (float)W - SX - x - 48);
        return x;
    }
    if (!busy && s->needs_console_update && iv < 0) {
        // made for a newer console ABI: the store refuses it until the console is updated
        button(id0 + 6, x, y, "Needs a console update", UI_ICON_UPDATE, BTN_GLASS);
        return x + btn_w("Needs a console update", UI_ICON_UPDATE, 0) + gap;
    }
    if (!busy && needs_engine(s) && iv < 0) {
        char lab[64];
        int looking = engine_waiting(s->format);
        if (looking) snprintf(lab, sizeof lab, "Looking for an engine\xE2\x80\xA6");
        else snprintf(lab, sizeof lab, "Get an engine for %s", s->format_name[0] ? s->format_name : s->format);
        if (button(id0 + 5, x, y, lab, UI_ICON_DOWNLOAD, looking ? BTN_GLASS : BTN_PRIMARY) == 2 && !looking && !eng_wait[0]) open_engine_for(s->format);
        x += btn_w(lab, UI_ICON_DOWNLOAD, 0) + gap;
        if (with_details) {
            if (button(id0 + 4, x, y, "Details", UI_ICON_INFO, BTN_GLASS) == 2) push_page(PG_STORE_GAME, s->id);
            x += btn_w("Details", UI_ICON_INFO, 0) + gap;
        }
        return x;
    }
    if (busy) {
        // The button the player pressed stays where it was, disabled, and
        // keeps the focus (James, 12-12: the progress panel could not hold it,
        // so it jumped away and did not come back to Play). Same id as Install,
        // Update and Play: the focus lands on Play when it is done.
        char t[48];
        int si = store_of(s), prep = ds.state == PIN_DL_DOWNLOADING && !ds.total_bytes && bridge_pkg(si);
        if (prep) snprintf(t, sizeof t, "Getting it ready\xE2\x80\xA6");
        else if (ds.state == PIN_DL_QUEUED) snprintf(t, sizeof t, "Waiting\xE2\x80\xA6");
        else snprintf(t, sizeof t, "%s\xE2\x80\xA6 %d%%", ds.state == PIN_DL_INSTALLING ? "Installing" : "Downloading", ds.progress / 10);
        float bw = btn_w("Downloading\xE2\x80\xA6 100%", UI_ICON_DOWNLOAD, 0);
        ugfx_tnum(1);
        button_ex(id0 + 1, x, y, bw, t, prep ? -1 : UI_ICON_DOWNLOAD, BTN_DISABLED, 0);
        ugfx_tnum(0);
        if (prep) spinner(x + bw - 44, y + 26, 20, MUTED);
        else bar(x + 24, y + 72 - 12, bw - 48, 4, ds.progress, BAR_BRAND);
        x += bw + gap;
    } else if (supported && host.offer && s->latest_version > iv) {
        const char *label = iv >= 0 ? "Update" : "Install";
        if (button(id0 + 1, x, y, label, UI_ICON_DOWNLOAD, BTN_PRIMARY) == 2 &&
            host.offer(source, s->id, s->latest_version, 1))
            toast(TO_WARN, UI_ICON_ALERT, "Download unavailable", "Check the Store or wait for the current download");
        x += btn_w(label, UI_ICON_DOWNLOAD, 0) + gap;
        if (iv >= 0) x = store_play(id0, duo_button_id, x, y, s->id, BTN_GLASS);
    } else if (supported && iv >= 0 && s->latest_version > iv && cs == PIN_CARD_READY) {
        if (button(id0 + 1, x, y, "Update", UI_ICON_UPDATE, BTN_PRIMARY) == 2)request_store_update(s);   // (the primary slot, as Install)
        x += btn_w("Update", UI_ICON_UPDATE, 0) + gap;
        x = store_play(id0, duo_button_id, x, y, s->id, BTN_GLASS);
    } else if (iv >= 0 && !strcmp(s->type, "engine")) {
        if (button(id0 + 1, x, y, "Engine settings", UI_ICON_SLIDERS, BTN_GLASS) == 2) { go_engines_settings(); return x; }
        x += btn_w("Engine settings", UI_ICON_SLIDERS, 0) + gap;
    } else if (iv >= 0) {
        x = store_play(id0 + 1, duo_button_id, x, y, s->id, BTN_PRIMARY);
    } else if (ac.state != PIN_ACCT_SIGNED_IN && !bridge_pkg(store_of(s))) {      // a bridge has no account to sign in to
        if (button(id0 + 2, x, y, "Sign in to get", UI_ICON_USER, BTN_PRIMARY) == 2) push_page(PG_SIGNIN, 0);
        x += btn_w("Sign in to get", UI_ICON_USER, 0) + gap;
    } else {
        int owned = pin_shell_library_owns(s->id), ready = cs == PIN_CARD_READY;
        const char *lab = ready ? (owned ? "Install" : "Get") : owned ? "In your library" : "Get";
        int ic = ready ? UI_ICON_DOWNLOAD : owned ? UI_ICON_CHECK : UI_ICON_PLUS;
        int inert = owned && !ready;
        if (button(id0 + 1, x, y, lab, ic, inert ? BTN_GLASS : BTN_PRIMARY) == 2 && !inert && store_request(s->id, 0) == 0)
            toast(TO_OK, ready ? UI_ICON_DOWNLOAD : UI_ICON_CHECK, ready ? "Installing" : "Added to your library", s->title);
        x += btn_w(lab, ic, 0) + gap;
    }
    if (with_details) {
        if (button(id0 + 4, x, y, "Details", UI_ICON_INFO, BTN_GLASS) == 2) push_page(PG_STORE_GAME, s->id);
        x += btn_w("Details", UI_ICON_INFO, 0) + gap;
    }
    return x;
}

// Store tile + meta (title, creator, stars + age + size), spec Store.
static void store_tile(int id, float x, float y, float w, const struct pin_store_game *s, int covers)
{
    badge_t b[2];
    int nb = store_badge_add(s, b, store_badges(s, b), 2);
    float h = w * (covers ? 1.5f : 9.0f / 16);
    int f = card_open(id, x, y, w, s->id, s->title, covers, STORE_LINE2, s->format, s->format_name);
    if (f == 2 || (f && key_info)) push_page(PG_STORE_GAME, s->id);   // + the stars / age / size line
    float my = y + h + 14;
    float lx = card_info(x, y + h, w, s->title, s->creator_name, b, nb,
                         s->format_kind == PIN_FORMAT_SYSTEM ? s->format : 0, s->format_name), ly = my + 66;
    if (s->rating_count) lx += stars(lx, ly, s->rating_x10, 0) + 12;
    char abuf[24], sz[24];
    badge_t ab;
    if (age_badge(&ab, abuf, sizeof abuf, s->age_system, s->age_value)) {       // compact age badge
        float bw = 16 + ugfx_text_w(UI_FONT_CAPTION_BOLD, abuf);
        ugfx_rrect(lx, ly - 1, bw, 28, 8, TK_VOID);
        ugfx_rrect_line(lx, ly - 1, bw, 28, 8, 2, INK);
        ugfx_text(UI_FONT_CAPTION_BOLD, lx + 8, vc(UI_FONT_CAPTION_BOLD, ly - 1, 28), INK, abuf);
        lx += bw + 12;
    }
    fmt_item_size(sz, sizeof sz, s->size_bytes);
    if (sz[0] && lx + ugfx_text_w(UI_FONT_META, sz) <= x + w - card_reserve) ugfx_text(UI_FONT_META, lx, ly, MUTED, sz);   // (not under the wordmark)
    card_close();
}

// Focus ids of a store grid: the first 64 keep their small ids; a long list
// (a bridged store) continues in a range of its own, as the big library does.
static int store_grid_id(int id0, int i) { return i < 64 ? id0 + i : (id0 == 400 ? 300000000 : 400000000) + i; }
// view: the results to show, as indices into sres (0: all of them, in order).
// base: where this grid's first tile is in a longer run (the Apps shelves share one id range);
// pre, npre: tiles shown first that are not in sres (the store bridges on offer, sbr[]).
static float store_grid_at(float y0, float scroll, float *st, int id0, int base, int cols, const int *view, int nview,
                           const struct pin_store_game *pre, int npre)
{
    cols = game_columns(cols);
    float gx = CARD_COL_GAP, gy = CARD_ROW_GAP + STORE_LINE2;   // cards 20 px apart both ways (card_open)
    float cw = ((float)W - 2 * SX - (cols - 1) * gx) / cols, chh = game_art_height(cw);
    if (!view) nview = nsres;
    nview += npre;
    for (int i = 0; i < nview; i++) {
        const struct pin_store_game *g = i < npre ? &pre[i] : &sres[view ? view[i - npre] : i - npre];
        float lx = SX + (i % cols) * (cw + gx), ly = y0 + (i / cols) * (chh + gy);
        float y = ly - scroll;
        int id = store_grid_id(id0, base + i);
        if (y > H + 20 || y + chh + 120 < 0) {
            if (card_item(id, lx, y, cw, games_covers, STORE_LINE2)) keep_visible(st, ly, ly + chh + 110, CONTENT_TOP, HINT_Y);
            continue;
        }
        store_tile(id, lx, y, cw, g, games_covers);
        if (focus == id) keep_visible(st, ly, ly + chh + 110, CONTENT_TOP, HINT_Y);
    }
    return ((nview + cols - 1) / cols) * (chh + gy);              // its height
}
static void store_grid(float y0, float scroll, float *st, int id0, int cols, const int *view, int nview)
{
    store_grid_at(y0, scroll, st, id0, 0, cols, view, nview, 0, 0);
}
// The Store's Apps, not searched or narrowed to a category: shelves by category
// as on the Apps tab (Store Bridge first: a bridge's store category may be empty,
// so its type decides; then the Apps tab's order, the store's other categories by
// name, and Other). Focus ids run on across the shelves as in the one grid (400...).
static int *sview, sview_cap, nsview;     // (the type filter's view: below)
static const char *store_app_shelf(const struct pin_store_game *g)
{
    if (!strcmp(g->type, "bridge") || !strcasecmp(g->category, "Store Bridge") || !strcasecmp(g->category, "Store Bridges")) return "Store Bridge";
    return g->category[0] ? g->category : "Other";
}
static void store_app_shelves(float gy, float s, float *st)
{
    static const char *order[] = { "Store Bridge", "Streaming", "Media", "Internet", "Tools", "Utilities" };
    enum { NORD = sizeof order / sizeof order[0] };
    static int *v, vcap;
    if (nsview > vcap) { int *nv = realloc(v, sizeof *nv * (size_t)(nsview + 64)); if (!nv) return; v = nv; vcap = nsview + 64; }
    int base = 0, first = 1;
    const char *done[48];                        // the store's other categories, once each
    int ndone = 0;
    for (int pass = 0; pass < NORD + 2; pass++) {
        // pass < NORD: order[pass]; NORD: each other category in name order; NORD + 1: Other
        for (;;) {
            const char *want = 0;
            if (pass < NORD) want = order[pass];
            else if (pass == NORD) {
                for (int k = 0; k < nsview; k++) {
                    const char *c = store_app_shelf(&sres[sview[k]]);
                    int skip = !strcmp(c, "Other");
                    for (int o = 0; o < NORD && !skip; o++) if (!strcasecmp(c, order[o])) skip = 1;
                    for (int d = 0; d < ndone && !skip; d++) if (!strcasecmp(c, done[d])) skip = 1;
                    if (!skip && (!want || strcasecmp(c, want) < 0)) want = c;
                }
                if (!want) break;
                if (ndone < 48) done[ndone++] = want; else break;
            } else want = "Other";
            int n = 0, npre = pass == 0 && store_pick < 0 ? nsbr : 0;   // the bridges on offer: the store's own list
            for (int k = 0; k < nsview; k++) if (!strcasecmp(store_app_shelf(&sres[sview[k]]), want)) v[n++] = sview[k];
            if (n + npre) {
                char cnt[24];
                snprintf(cnt, sizeof cnt, "%d item%s", n + npre, n + npre == 1 ? "" : "s");
                shelf_head(SX, gy, want, cnt);
                if (first) game_view_switch(gy - 4);
                first = 0;
                clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
                gy += 40 + TK_SPACE_3 + store_grid_at(gy + s + 40 + TK_SPACE_3, s, st, 400, base, 5, v, n, sbr, npre) + 24;
                clip_pop();
                base += n + npre;
            }
            if (pass != NORD) break;
        }
    }
}

// ------------------------------------------------------------------ Store Bridge
// Bridges show up in the Store's store list (with their own icons); the ones
// the store offers are got from Settings > Stores.
static int test_bridge_art;               // bridge icons drawn last frame (the store list, Settings > Stores; ui_test_bridge_art)

// ------------------------------------------------------------------ Apps
// Installed apps grouped by category (screen savers live in Settings), then
// apps from the store. Modal apps open over the dashboard and come back here.
static char test_apps_drawn[64][65];      // the apps the Apps tab drew last time (ui_test_apps_tab_has)
static int ntest_apps_drawn;
enum { DASH_CARD_FIRST = 18400, DASH_DEFAULT_BUTTON = 18450, DASH_ONCE_BUTTON };

static void draw_apps(void)
{
    bg_hero(bg_place(), 0, 1);                            // the focused card's hero behind the page

    ntest_apps_drawn = 0;
    float *sc = &scr_scroll[SCR_APPS], *st = &scr_scroll_t[SCR_APPS];
    static const char *order[] = { "Streaming", "Media", "Internet", "Tools", "Utilities", 0 };
    int n = 0;
    for (int k = 0; k < napps; k++) if (!is_saver(&apps[k]) && !app_hidden(apps[k].id)) n++;   // (apps on a tab of their own: there)
    int nd = 0;
#ifdef PIN_SHELL_HAS_DASHBOARDS
    if (has_service(PIN_DASH_VERSIONS)) nd = pin_shell_dashboard_count();
#endif
    char sub[64];
    if (nd > 0) snprintf(sub, sizeof sub, "%d app%s and %d dashboard%s on this console",
                         n, n == 1 ? "" : "s", nd, nd == 1 ? "" : "s");
    else snprintf(sub, sizeof sub, n ? "%d app%s on this console" : "Streaming, media and handy tools", n, n == 1 ? "" : "s");
    screen_head("Apps", sub, *sc);
    int cols = grid_cols(4);
    float gx = CARD_COL_GAP, tw = ((float)W - 2 * SX - (cols - 1) * gx) / cols, th = tw * 9 / 16;
    float y = 300;
    clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
    if (!n && nd <= 0) y = empty_state(SX, y - *sc, 900, UI_ICON_SPARKLE, MUTED, "No apps yet",
                            "Apps are programs that aren\xE2\x80\x99t games: streaming, media and small tools.") + *sc + 40;
    for (int g = 0; g <= 5; g++) {                  // 5: categories outside the list
        int any = 0, v = 0;
        for (int k = 0; k < napps; k++) {
            const struct pin_app_info *a = &apps[k];
            if (is_saver(a) || app_hidden(a->id)) continue;
            int known = 0;
            for (int o = 0; order[o]; o++) if (!strcasecmp(a->category, order[o])) { known = 1; if (o != g) goto next; }
            if (g == 5 && known) continue;
            if (g < 5 && !known) continue;
            if (!any) { shelf_head(SX, y - *sc, g < 5 ? order[g] : "Other", 0); y += 40 + TK_SPACE_3; any = 1; }
            {
                float lx = SX + (v % cols) * (tw + gx), ly = y + (v / cols) * (th + CARD_ROW_GAP);
                int id = k < 32 ? 4200 + k : 300000000 + k;
                int f = card_open(id, lx, ly - *sc, tw, a->id, a->title, 0, 0, 0, 0);
                card_info(lx, ly - *sc + th, tw, a->title, a->category[0] ? a->category : a->creator_name, 0, 0, 0, 0);
                card_close();
                if (f) keep_visible(st, ly, ly + th + CARD_INFO_H, CONTENT_TOP, HINT_Y);
                if (f && key_info) push_page(PG_ITEM, a->id);
                else if (f == 2) launch_app(a->id, a->title);
                if (ntest_apps_drawn < 64) snprintf(test_apps_drawn[ntest_apps_drawn++], 65, "%s", a->id);
                v++;
            }
        next:;
        }
        if (any) y += ((v + cols - 1) / cols) * (th + CARD_ROW_GAP) + 16;
    }
#ifdef PIN_SHELL_HAS_DASHBOARDS
    int shown = 0;
    for (int i = 0; i < nd; i++) {
        struct pin_dashboard_info d;
        if (pin_shell_dashboard_get(i, &d)) continue;
        if (!shown) {
            shelf_head(SX, y - *sc, "Installed dashboards", 0);
            y += 40 + TK_SPACE_3;
        }
        float lx = SX + (shown % cols) * (tw + gx), ly = y + (shown / cols) * (th + CARD_ROW_GAP);
        snprintf(sub, sizeof sub, "%s  \xC2\xB7  v%d", d.running ? "Current dashboard" : "Installed", d.version);
        int f = card_open(DASH_CARD_FIRST + i, lx, ly - *sc, tw, d.id, d.title, 0, 0, 0, 0);
        if (art_visible(lx, ly - *sc, tw, th) && !any_art(d.id, PIN_ART_CARD)) {
            float size = th * 0.36f;
            ugfx_icon(UI_ICON_HOME, lx + (tw - size) / 2, ly - *sc + (th - size) / 2,
                      size, d.running ? TK_RASPBERRY_LIGHT : INK);
        }
        card_info(lx, ly - *sc + th, tw, d.title, sub, 0, 0, 0, 0);
        card_close();
        if (f) keep_visible(st, ly, ly + th + CARD_INFO_H, CONTENT_TOP, HINT_Y);
        if (f == 2 || (f && key_info)) push_page(PG_DASHBOARD, d.id);
        shown++;
    }
    if (shown) y += ((shown + cols - 1) / cols) * (th + CARD_ROW_GAP) + 16;
#endif
    // ---- from the store
    int ns = 0;
    float y2 = y;
    if (store_ready())
        for (int i = 0; i < nsres && i < 64 && ns < cols  /* ids 4300..4363 */; i++) {
            if (strcmp(sres[i].type, "app") || installed_version(sres[i].id) >= 0 ||       // screen savers live in
                !strcasecmp(sres[i].category, "Screen savers") || !strcasecmp(sres[i].category, "screensaver")) continue;   // Settings

            if (!ns) { shelf_head(SX, y2 - *sc, "Get more apps", "From the store"); y2 += 40 + TK_SPACE_3; }
            float lx = SX + ns * (tw + gx);
            badge_t b[2];
            int nb = store_badges(&sres[i], b);
            int f = card_open(4300 + i, lx, y2 - *sc, tw, sres[i].id, sres[i].title, 0, 0, 0, 0);
            card_info(lx, y2 - *sc + th, tw, sres[i].title, sres[i].creator_name, b, nb, 0, 0);
            card_close();
            if (f) keep_visible(st, y2, y2 + th + CARD_INFO_H, CONTENT_TOP, HINT_Y);
            if (f == 2 || (f && key_info)) push_page(PG_STORE_GAME, sres[i].id);
            ns++;
        }
    if (ns) y2 += th + CARD_INFO_H + 32;
    else y2 += 16;
    int f = button(4390, SX, y2 - *sc, "Browse apps in the Store", UI_ICON_SEARCH, ns ? BTN_GLASS : BTN_PRIMARY);
    if (f) keep_visible(st, y2, y2 + 72, CONTENT_TOP, HINT_Y);
    if (f == 2) go_screen(SCR_STORE);
    clip_pop();
    bottom_fade(150);
}

// ------------------------------------------------------------------ microapp tabs
// A tab of installed apps (atabs_rebuild). One app: the tab is that app, its
// picture as a big card, what it is, Open and Details; OK opens it over the
// dashboard, as from the Apps tab, and Back/Home brings this tab back.
// Several: a row of chips first, one per app; the focused chip picks the app
// shown (and is remembered, tabs.json), OK on it opens it.
#define ATAB_CHIP0 4600          // .. + ATAB_APPS - 1
#define ATAB_STAGE 4650
#define ATAB_OPEN  4651
#define ATAB_INFO  4652
static int atab_item(int id) { return (id >= ATAB_CHIP0 && id < ATAB_CHIP0 + ATAB_APPS) || id == ATAB_STAGE || id == ATAB_OPEN; }
static void atab_open(const struct pin_app_info *a) { atab_mem_flush(1); launch_app(a->id, a->title); }
static void draw_apptab(int k)
{
    int s = SCR_ATAB0 + k;
    float *sc = &scr_scroll[s], *st = &scr_scroll_t[s];
    atab_t *t = &atabs[k];
    int sel = atab_sel(k);
    char sub[160];
    if (t->n == 1) snprintf(sub, sizeof sub, "%s \xC2\xB7 %s", apps[t->app[0]].title, apps[t->app[0]].creator_name);
    else {
        int n = snprintf(sub, sizeof sub, "%d apps: ", t->n);
        for (int j = 0; j < t->n && n < (int)sizeof sub; j++)
            n += snprintf(sub + n, sizeof sub - (size_t)n, "%s%s", j ? ", " : "", apps[t->app[j]].title);
    }
    screen_head(t->title, sub, *sc);
    if (!scr_focus[s]) scr_focus[s] = t->n > 1 ? ATAB_CHIP0 + sel : ATAB_STAGE;   // Down from the tab bar: the app shown
    clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
    float y = 300;
    if (t->n > 1) {
        float x = SX;
        for (int j = 0; j < t->n; j++) {
            const struct pin_app_info *a = &apps[t->app[j]];
            float w = ugfx_text_w(UI_FONT_META_BOLD, a->title) + 40;
            if (x + w > W - SX) break;
            int cf = focusable(ATAB_CHIP0 + j, x, y - *sc, w, 52, 26, 0);
            if (cf && j != sel) { sel = j; atab_mem_set(t->id, a->id); }
            int on = j == sel;
            chip_surface(x, y - *sc, w, 52, on, 0);
            ugfx_text(UI_FONT_META_BOLD, x + 20, vc(UI_FONT_META_BOLD, y - *sc, 52), on ? TK_VOID : cf ? INK : MUTED, a->title);
            fx_end();
            if (cf) keep_visible(st, y, y + 52, CONTENT_TOP, HINT_Y);
            if (cf && key_info) push_page(PG_ITEM, a->id);
            else if (cf == 2) atab_open(a);
            x += w + 12;
        }
        y += 52 + TK_SPACE_4;
    }
    const struct pin_app_info *a = &apps[t->app[sel]];
    float aw = 960, ah = card_art_h(aw, 0);
    int f = focusable(ATAB_STAGE, SX, y - *sc, aw, ah, TK_RADIUS_LG, 0);   // the app's picture (no caption: it is beside it)
    ugfx_glow(SX, y - *sc + TK_SHADOW_TILE_Y, aw, ah, TK_RADIUS_LG, TK_SHADOW_TILE_BLUR / 2.0f, TK_SHADOW_TILE_COLOR);
    card_art(a->id, SX, y - *sc, aw, ah, a->title, TK_WHITE);
    fx_end();
    if (f) keep_visible(st, y, y + ah, CONTENT_TOP, HINT_Y);
    if (f && key_info) push_page(PG_ITEM, a->id);
    else if (f == 2) atab_open(a);
    float rx = SX + aw + 56, rw = (float)W - SX - rx, ty = y;
    icon_box(rx, ty - *sc, 72, TK_RADIUS_LG, TK_GRAPHITE, t->icon >= 0 ? t->icon : UI_ICON_SPARKLE, 40, INK);
    ty += 72 + TK_SPACE_3;
    ugfx_text_fit(UI_FONT_TITLE_2, rx, ty - *sc, INK, a->title, rw);
    ty += ugfx_line(UI_FONT_TITLE_2) + TK_SPACE_1;
    ugfx_text_fit(UI_FONT_BODY, rx, ty - *sc, MUTED, a->creator_name, rw);
    ty += ugfx_line(UI_FONT_BODY) + TK_SPACE_3;
    ty += ugfx_text_wrap(UI_FONT_BODY, rx, ty - *sc, MUTED, a->description, rw, 6) * ugfx_line(UI_FONT_BODY) + TK_SPACE_4;
    int b = button(ATAB_OPEN, rx, ty - *sc, "Open", UI_ICON_PLAY, BTN_PRIMARY);
    if (b) keep_visible(st, ty, ty + 72, CONTENT_TOP, HINT_Y);
    if (b && key_info) push_page(PG_ITEM, a->id);
    else if (b == 2) atab_open(a);
    int d = button(ATAB_INFO, rx + btn_w("Open", UI_ICON_PLAY, 0) + TK_SPACE_3, ty - *sc, "Details", UI_ICON_INFO, BTN_GLASS);
    if (d) keep_visible(st, ty, ty + 72, CONTENT_TOP, HINT_Y);
    if (d == 2 || (d && key_info)) push_page(PG_ITEM, a->id);
    clip_pop();
    bottom_fade(150);
}

// The Store's type filter, as on the website: All, Games (native), Carts
// (anything that needs an engine: ROMs, Doom WADs, Flash, PICO-8, Scratch...;
// the store's `requires.format`), Apps (store bridges too). Engines and the rest: All only.
enum { STY_ALL, STY_GAMES, STY_CARTS, STY_APPS, STY_N };
static const char *const store_type_label[STY_N] = { "All", "Games", CARTS_LABEL, "Apps" };
static int store_type;                    // STY_*
static int store_type_of(const struct pin_store_game *g)
{
    if (!strcmp(g->type, "app") || !strcmp(g->type, "bridge") || !strcmp(g->type, "shell")) return STY_APPS;
    if (!strcmp(g->type, "game")) return g->format[0] ? STY_CARTS : STY_GAMES;
    return STY_ALL;
}
static int *sview, sview_cap, nsview;     // the results the type filter lets through (indices into sres)
static void store_view(void)
{
    nsview = 0;
    if (nsres <= 0) return;
    if (nsres > sview_cap) { int *v = realloc(sview, sizeof *v * (size_t)(nsres + 64)); if (!v) return; sview = v; sview_cap = nsres + 64; }
    for (int i = 0; i < nsres; i++) if (store_type == STY_ALL || store_type_of(&sres[i]) == store_type) sview[nsview++] = i;
}
int ui_test_cart_section(int k) { return k < 0 ? ncg : k < ncg ? (int)cg_y[k] : -1; }   // host tours
// 0: the sections are in name order (1/0); 1: the jump list is open; 2: the focused game's section (-1: none)
int ui_test_cart_check(int what)
{
    if (what == 0) { for (int k = 1; k < ncg; k++) if (strcasecmp(cart_group_name(&games[cg_first[k - 1]]), cart_group_name(&games[cg_first[k]])) > 0) return 0; return 1; }
    if (what == 1) return dlg == DLG_JUMP_SYS;
    for (int k = 0; k < ncg; k++) if (focus == SYS_BANNER_ID(k)) return k;
    return -1;
}
int ui_test_store_type(int t) { if (t >= 0 && t < STY_N) store_type = t; return nsview; }   // host tours

static void draw_store(void)
{
    bg_hero(bg_place(), 0, 1);                            // the focused card's hero behind the page
    float *sc = &scr_scroll[SCR_STORE], *st = &scr_scroll_t[SCR_STORE];
    if (has_service(PIN_DASH_BROWSE)) pin_shell_store_open_bridges();   // bridge stores wake here, not at boot (their scripts stall Home)
    if (!has_service(PIN_DASH_BROWSE)) {
        screen_head("Store", 0, 0);
        empty_state(SX, 250, fminf(900,W-2*SX), UI_ICON_CLOUD_OFF, MUTED,
                    "Store unavailable", host.delivery ? host.delivery : "Play installed games from Home.");
        return;
    }
    int ss = pin_shell_store_state();
    if (ss != PIN_STORE_READY) {
        screen_head("Store", 0, 0);
        if (ss == PIN_STORE_LOADING) {
            empty_state(SX, 300, 900, UI_ICON_CLOUD_SYNC, MUTED, "Opening the store\xE2\x80\xA6", 0);
            return;
        }
        struct pin_shell_net_info nt;
        pin_shell_net(&nt);
        const char *why = ss == PIN_STORE_ERROR && pin_shell_store_error()[0] ? pin_shell_store_error() :
                          nt.state == PIN_NET_ONLINE ? "The store can\xE2\x80\x99t be reached right now. Your games still work offline." :
                          nt.state == PIN_NET_NO_LINK ? "Plug in a network cable to browse and download games." :
                          nt.state == PIN_NET_CONNECTING ? "Connecting to the network\xE2\x80\xA6" :
                          "This console isn\xE2\x80\x99t online yet. Games on your game card still work offline.";
        empty_state(SX, 300, 900, UI_ICON_CLOUD_OFF, MUTED, "The store is offline", why);
        return;
    }
    store_ready();
    store_view();
    float s = *sc;
    int filtered = store_cat[0] || search_q[0] || store_type != STY_ALL;
    test_bridge_art = 0;

    // featured banner (the first result): hero in a radius-xl panel with the art fade
    float y = 140 - s;
    const char *picked_bridge = bridge_pkg(store_pick);
    // The featured game: a random one, picked when the Store is opened (or
    // its list changes under it), never reshuffled while browsing.
    static char feat_id[65];
    static long feat_frame;
    if (frame_no - feat_frame > 2) {                        // the Store was not on screen: a new pick
        feat_id[0] = 0;
#ifdef PIN_SHELL_HAS_NEWEST
        pin_shell_store_newest_refresh();                   // and the newest list again
#endif
    }
    feat_frame = frame_no;
    int fk = -1;
    for (int k = 0; feat_id[0] && k < nsview; k++) if (!strcmp(sres[sview[k]].id, feat_id)) { fk = k; break; }
    if (fk < 0 && nsview > 0) {
        fk = (int)((unsigned)(now_ms * 2654435761u) >> 8) % nsview;
        snprintf(feat_id, sizeof feat_id, "%s", sres[sview[fk]].id);
    }
    if (!filtered && nsview > 0 && !picked_bridge && fk >= 0) {
        const struct pin_store_game *f = &sres[sview[fk]];
        float bx = SX, bw = (float)W - 2 * SX, bh = 370;
        hero_art(f->id, f->title, bx, y, bw, bh, 1);
        art_fade(bx, y, bw, bh);
        round_corners(bx, y, bw, bh, TK_RADIUS_XL, TK_VOID);
        float fx = bx + 56, fy = y + 48;
        badge_t b = { BD_NEW, UI_ICON_SPARKLE, "Featured" };
        badge(fx, fy, &b);
        fy += 34 + 16;
        fy += game_logo(f->id, f->title, fx, fy, 640, 110, 1) + 12;
        char meta[160], sz[24];
        fmt_item_size(sz, sizeof sz, f->size_bytes);
        snprintf(meta, sizeof meta, "%s \xC2\xB7 %s%s%s", f->category, f->creator_name, size_sep(sz), sz);
        ugfx_text_fit(UI_FONT_LABEL, fx, fy, MUTED, meta, 900);
        store_actions(340, fx, y + bh - 72 - 32, f, 1);
        if (focus >= 340 && focus <= 349) *st = 0;          // its buttons: back to the top
        y += bh + 30;
    }

    // the stores (7a): All stores + each store and bridge that is on, a bridge with its own icon.
    // Getting more bridges, and switching stores on and off: Settings > Stores.
    if (nstores_on > 1) {
        float cx = SX, ch = 64, isz = 40;
        y += 12;
        for (int i = -1; i < nstores; i++) {
            if (i >= 0 && !stores[i].enabled) continue;
            const char *lab = i < 0 ? "All stores" : stores[i].name;
            float cw2 = 14 + isz + 12 + ugfx_text_w(UI_FONT_LABEL, lab) + 26;
            if (cx + cw2 > W - SX) break;
            int on = store_pick == i, bad = i >= 0 && bridge_pkg(i) && stores[i].state == PIN_STORE_ERROR;
            int cf = focusable(1400 + i + 1, cx, y, cw2, ch, ch / 2, 0);
            if (cf) keep_visible(st, y + s, y + s + ch, CONTENT_TOP, HINT_Y);
            chip_surface(cx, y, cw2, ch, on, bad);
            const tce_t *bi = i >= 0 && bridge_pkg(i) && !bad ? bridge_icon(bridge_pkg(i)) : 0;
            if (bi) { ugfx_image(&bi->t, cx + 14, y + (ch - isz) / 2, isz, isz, TK_WHITE); test_bridge_art++; }
            else ugfx_icon(i < 0 ? UI_ICON_SEARCH : bad ? UI_ICON_ALERT : bridge_pkg(i) ? UI_ICON_LINK : UI_ICON_GLOBE,
                           cx + 14 + 4, y + (ch - 32) / 2, 32, on ? TK_VOID : bad ? TK_WARNING : MUTED);
            ugfx_text(UI_FONT_LABEL, cx + 14 + isz + 12, vc(UI_FONT_LABEL, y, ch), on ? TK_VOID : cf ? INK : MUTED, lab);
            fx_end();
            if (cf == 2 && !on) { store_pick = i; store_cat[0] = 0; store_apply_filter(); }     // each store has its own categories
            cx += cw2 + 14;
        }
        y += ch + 24;
    }

    // the type filter (ids 1450..1453)
    {
        float cx = SX, ch = 48;
        for (int t = 0; t < STY_N; t++) {
            const char *lab = store_type_label[t];
            float cw2 = ugfx_text_w(UI_FONT_META_BOLD, lab) + 40;
            int on = store_type == t;
            int cf = focusable(1450 + t, cx, y, cw2, ch, ch / 2, 0);
            if (cf) keep_visible(st, y + s, y + s + ch, CONTENT_TOP, HINT_Y);
            chip_surface(cx, y, cw2, ch, on, 0);
            ugfx_text(UI_FONT_META_BOLD, cx + 20, vc(UI_FONT_META_BOLD, y, ch), on ? TK_VOID : cf ? INK : MUTED, lab);
            fx_end();
            if (cf == 2 && !on) { store_type = t; store_view(); }
            cx += cw2 + 12;
        }
        y += ch + 20;
    }

    // a bridge that stopped working says so, above whatever it still shows
    if (picked_bridge && stores[store_pick].state == PIN_STORE_ERROR) {
        float bw = (float)W - 2 * SX, bh = 104;
        ugfx_rrect(SX, y, bw, bh, TK_RADIUS_LG, TK_GRAPHITE);
        ugfx_rrect_line(SX, y, bw, bh, TK_RADIUS_LG, 2, TK_WARNING);
        ugfx_icon(UI_ICON_ALERT, SX + 28, y + 34, 36, TK_WARNING);
        char t1[120], t2[200];
        snprintf(t1, sizeof t1, "%s isn\xE2\x80\x99t working \xC2\xB7 it may need an update", stores[store_pick].name);
        snprintf(t2, sizeof t2, "%s", stores[store_pick].error[0] ? stores[store_pick].error : "Its source may have changed. Games you already installed still work.");
        float tw2 = bw - 88 - btn_w("Try again", UI_ICON_REFRESH, 0) - 48;
        ugfx_text_fit(UI_FONT_LABEL, SX + 88, y + 20, INK, t1, tw2);
        ugfx_text_fit(UI_FONT_META, SX + 88, y + 58, MUTED, t2, tw2);
        if (button(1596, SX + bw - btn_w("Try again", UI_ICON_REFRESH, 0) - 24, y + 16, "Try again", UI_ICON_REFRESH, BTN_GLASS) == 2) store_apply_filter();
        if (focus == 1596) keep_visible(st, y + s, y + s + bh, CONTENT_TOP, HINT_Y);
        y += bh + 24;
    }

    // search field + category chips (spec: 300x48 field, 48px chips)
    float fy = y, fw = 300, fh = 48;
    int f = focusable(300, SX, fy, fw, fh, fh / 2, 0);
    if (f) keep_visible(st, fy + s, fy + s + fh, CONTENT_TOP, HINT_Y);
    if (f == 2) { text_active = !text_active; txt_buf = search_q; txt_cap = sizeof search_q; if (!text_active) search_dirty = 1; }
    if (!f && text_active && txt_buf == search_q) { text_active = 0; search_dirty = 1; }
    ugfx_surface(SX, fy, fw, fh, fh / 2, USURF_FIELD, TK_GRAPHITE);
    if (!ugfx_glass() || text_active) ugfx_rrect_line(SX, fy, fw, fh, fh / 2, 2, text_active ? TK_RASPBERRY_LIGHT : TK_SLATE);
    ugfx_icon(UI_ICON_SEARCH, SX + 20, fy + 12, 24, MUTED);
    const char *ph = search_q[0] ? search_q : (text_active ? "" : "Search games");
    float qw = ugfx_text_fit(UI_FONT_META, SX + 56, vc(UI_FONT_META, fy, fh), search_q[0] ? INK : MUTED, ph, fw - 76);
    if (text_active && ((now_ms / 500) & 1)) ugfx_rect(SX + 58 + (search_q[0] ? qw : 0), fy + 12, 2, fh - 24, TK_RASPBERRY_LIGHT);
    fx_end();
    float cx = SX + fw + 12;
    int nc = pin_shell_store_category_count();        // of the store being browsed (a bridge: its sections)
    for (int i = -1; nc > 0 && i < nc && i < 12; i++) {
        const char *lab = i < 0 ? "All" : pin_shell_store_category(i);
        float cw2 = ugfx_text_w(UI_FONT_META_BOLD, lab) + 40;
        if (cx + cw2 > W - SX) break;
        int on = i < 0 ? !store_cat[0] : !strcmp(store_cat, lab);
        int cf = focusable(310 + i + 1, cx, fy, cw2, fh, fh / 2, 0);
        if (cf) keep_visible(st, fy + s, fy + s + fh, CONTENT_TOP, HINT_Y);
        chip_surface(cx, fy, cw2, fh, on, 0);
        ugfx_text(UI_FONT_META_BOLD, cx + 20, vc(UI_FONT_META_BOLD, fy, fh), on ? TK_VOID : cf ? INK : MUTED, lab);
        fx_end();
        if (cf == 2) { snprintf(store_cat, sizeof store_cat, "%s", i < 0 ? "" : lab); store_apply_filter(); }
        cx += cw2 + 12;
    }

    // results
    float gy = fy + fh + 32;                          // (a store with no categories shows the search box alone)
    // "New and updated": the store's newest (sort=updated), two rows, above
    // everything; not while a search, category, type or bridge is picked.
#ifdef PIN_SHELL_HAS_NEWEST
    if (!filtered && !picked_bridge && nsres > 0) {
        static int nv[10];
        int nnv = 0, nn = pin_shell_store_newest_count();
        struct pin_store_game g;
        for (int i = 0; i < nn && nnv < 10; i++) {
            if (pin_shell_store_newest(i, &g)) continue;
            for (int k = 0; k < nsview; k++) if (!strcmp(sres[sview[k]].id, g.id)) { nv[nnv++] = sview[k]; break; }
        }
        if (nnv > 0) {
            shelf_head(SX, gy, "New and updated", 0);
            int cols = game_columns(5), rows = (nnv + cols - 1) / cols;
            if (rows > 2) { rows = 2; nnv = 2 * cols; }
            float cw = ((float)W - 2 * SX - (cols - 1) * CARD_COL_GAP) / cols, chh = game_art_height(cw);
            clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
            store_grid(gy + s + 40 + TK_SPACE_3, s, st, 9600, 5, nv, nnv);
            clip_pop();
            gy += 40 + TK_SPACE_3 + rows * (chh + CARD_ROW_GAP + STORE_LINE2) + 24;
        }
    }
#endif
    if (store_type == STY_APPS && !search_q[0] && !store_cat[0] && nsres >= 0 && nsview + (store_pick < 0 ? nsbr : 0) > 0) {
        store_app_shelves(gy, s, st);
        bottom_fade(120);
        return;
    }
    char head[96], cnt[24];
    if (search_q[0]) snprintf(head, sizeof head, "Results for \xE2\x80\x9C%s\xE2\x80\x9D", search_q);
    else snprintf(head, sizeof head, "%s", store_cat[0] ? store_cat : store_pick >= 0 ? stores[store_pick].name : "All games");
    if (nsres >= 0) snprintf(cnt, sizeof cnt, "%d item%s", nsview, nsview == 1 ? "" : "s"); else cnt[0] = 0;
    shelf_head(SX, gy, head, cnt);
    game_view_switch(gy - 4);
    if (nsres < 0) { spinner(SX + ugfx_text_w(UI_FONT_SHELF, head) + 40, gy + 20, 28, MUTED); return; }
    if (nsview == 0) {
        ugfx_text(UI_FONT_BODY_LG, SX, gy + 64, MUTED,
                  picked_bridge && stores[store_pick].state == PIN_STORE_ERROR ? "Nothing to show until it works again." :
                  picked_bridge && !filtered ? "Nothing here yet." : "Nothing found. Try another search or category.");
        return;
    }
    clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
    tile_in_bridge = picked_bridge ? store_pick : -1;      // its chip is selected: "from <bridge>" on every tile would only repeat it
    store_grid(gy + s + 40 + TK_SPACE_3, s, st, 400, 5, sview, nsview);
    tile_in_bridge = -1;
    clip_pop();
    bottom_fade(120);
}

// ------------------------------------------------------------------ Library
static struct pin_store_game libg[64];
static int nlib;

static void draw_library(void)
{
    bg_hero(bg_place(), 0, 1);                            // the focused card's hero behind the page
    float *sc = &scr_scroll[SCR_LIBRARY], *st = &scr_scroll_t[SCR_LIBRARY];
    int ls = pin_shell_library_state();
    if (ls == 0) {
        screen_head("Library", 0, 0);
        float y = empty_state(SX, 300, 900, UI_ICON_USER, MUTED, "Sign in to see your library",
                              "Your library is every game you\xE2\x80\x99ve got from the store. Install them on any game card.");
        if (button(80, SX, y, "Sign in", UI_ICON_USER, BTN_PRIMARY) == 2) push_page(PG_SIGNIN, 0);
        return;
    }
    if (ls == 1) {
        screen_head("Library", 0, 0);
        empty_state(SX, 300, 900, UI_ICON_CLOUD_SYNC, MUTED, "Loading your library\xE2\x80\xA6", 0);
        return;
    }
    nlib = 0;
    int n = pin_shell_library_count();
    for (int i = 0; i < n && nlib < 64; i++) if (pin_shell_library_get(i, &libg[nlib]) == 0) nlib++;
    char sub[64];
    snprintf(sub, sizeof sub, "%d game%s in your library", nlib, nlib == 1 ? "" : "s");
    screen_head("Library", sub, *sc);
    chips_begin();
    for (int i = 0; i < nlib; i++) if (strcmp(libg[i].type, "engine")) chips_from(libg[i].format, libg[i].format_name, libg[i].format_kind, libg[i].tags);
    chips_end();
    float view_x = game_view_switch(184 - *sc);
    filter_chips(380, view_x - 24, 150 + 34 - *sc, SX + fmaxf(ugfx_text_w(UI_FONT_TITLE_1, "Library"), ugfx_text_w(UI_FONT_BODY, sub)) + 40, &filt_lib);
    if (!nlib) {
        float y = empty_state(SX, 316, 900, UI_ICON_FOLDER_PLUS, MUTED, "Your library is empty",
                              "Games you get from the store are added here.");
        if (button(81, SX, y, "Browse the store", UI_ICON_SEARCH, BTN_PRIMARY) == 2) go_screen(SCR_STORE);
        return;
    }
    int cols = game_columns(4);
    float gx = CARD_COL_GAP, gy = CARD_ROW_GAP, tw = ((float)W - 2 * SX - (cols - 1) * gx) / cols, th = game_art_height(tw);
    clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
    int v = 0;
    for (int i = 0; i < nlib; i++) {
        if (filt_lib.kind != FL_ALL && (!strcmp(libg[i].type, "engine") ||
            !filt_match(&filt_lib, libg[i].format, libg[i].format_kind, libg[i].tags))) continue;
        float lx = SX + (v % cols) * (tw + gx), ly = 316 + (v / cols) * (th + gy);
        v++;
        float y = ly - *sc;
        int f;
        if (y > H + 40 || y + th + 90 < 0) f = card_item(500 + i, lx, y, tw, games_covers, 0);
        else {
            badge_t b[3];
            int nb = store_badges(&libg[i], b);
            if (nb && b[0].icon == UI_ICON_CLOUD) nb = 0;          // "In library": true of all of them
            f = card_open(500 + i, lx, y, tw, libg[i].id, libg[i].title, games_covers, 0, strcmp(libg[i].type, "engine") ? libg[i].format : 0, libg[i].format_name);
            char nm[64];
            const char *m = installed_version(libg[i].id) >= 0 ? "On this card" : "Not installed";
            if (needs_engine(&libg[i])) { snprintf(nm, sizeof nm, "Needs an engine for %s", libg[i].format_name); m = nm; }
            else if (!strcmp(libg[i].type, "engine")) { snprintf(nm, sizeof nm, "Engine \xC2\xB7 %s", libg[i].format_name); m = nm; }
            card_info(lx, y + th, tw, libg[i].title, m, b, nb,
                      libg[i].format_kind == PIN_FORMAT_SYSTEM && strcmp(libg[i].type, "engine") ? libg[i].format : 0, libg[i].format_name);
            card_close();
        }
        if (f) keep_visible(st, ly, ly + th + 80, CONTENT_TOP, HINT_Y);
        if (f == 2 || (f && key_info)) push_page(PG_STORE_GAME, libg[i].id);
    }
    clip_pop();
    bottom_fade(170);
}

// ------------------------------------------------------------------ Settings
enum { SET_CARD, SET_ACCOUNT, SET_STORES, SET_NETWORK, SET_ENGINES, SET_SYSTEM, SET_THEME, SET_SAVER, SET_PERF, SET_N };   // ids 600 + this
static int dlg_store;                    // the store DLG_STORE / DLG_STORE_REMOVE are about
static char add_url[128], rename_buf[64];
static int probing, adding;              // DLG_ADD_STORE: asking who the URL is / adding it
static int rename_on;
static int set_section;

// Summary card at the top of a section (spec Settings).
static float summary(float x, float y, float w, int icon, ucol ic, const char *title, const char *sub)
{
    float h = 32 + 96 + 32;
    ugfx_surface(x, y, w, h, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
    icon_box(x + 32, y + 32, 96, TK_RADIUS_LG, ucol_a(ic, 0.16f), icon, 48, ic);
    float tx = x + 32 + 96 + 32;
    ugfx_text_fit(UI_FONT_TITLE_2, tx, y + 32 + 4, INK, title, w - (tx - x) - 32);
    if (sub) ugfx_text_fit(UI_FONT_BODY, tx, y + 32 + 4 + 48 + 4, MUTED, sub, w - (tx - x) - 32);
    return y + h;
}

// Settings > Storage, under the game card: the other devices, everything
// installed with its sizes (OK: what to do with it), and the library.
static int sto_move_to = -1;             // a device to move apps to (only with two that can install)
static char sto_move_label[24];
static int sto_usage(const char *id, ui_app_usage_t *u)
{
    memset(u, 0, sizeof *u);
    uint64_t t = pf_now();
    int r = ui_storage && ui_storage->usage ? ui_storage->usage(id, u) : UI_NOSYS;
    pf_add(PF_USAGE, t);
    return r;
}
static int sto_dlg_details;              // the action dialog offers "Details" (opened from the Storage list, not from a page)
static void open_app_dlg(int i)
{
    snprintf(sto_id, sizeof sto_id, "%s", inst[i].id);
    snprintf(sto_title, sizeof sto_title, "%s", inst[i].title);
    sto_dlg_details = 0;
    open_dlg(DLG_APP);
}
// Anything installed, by id: its place in inst[] and its pin_shell_app_get index (-1: not installed).
static int inst_index(const char *id)
{
    for (int k = 0; k < ninst; k++) if (!strcmp(inst[k].id, id)) return k;
    return -1;
}
static int app_index_of(const char *id)
{
    int k = inst_index(id), gi = k < 0 ? game_index(id) : -1;
    return k >= 0 ? inst[k].app : gi >= 0 ? gapp[gi] : -1;
}
// The page of something installed: a game's page, or the page of an engine, app, screen saver or bridge.
static int open_details(const char *id)
{
    refresh_games();
    if (game_index(id) >= 0) { push_page(PG_GAME, id); return 1; }
    if (inst_index(id) >= 0) { push_page(PG_ITEM, id); return 1; }
    return 0;
}
// A storage call said no: say why, in the kernel's words when it has some
// ("Quake uses this engine").
static void sto_refused(const char *what)
{
    ui_job_t j;
    memset(&j, 0, sizeof j);
    if (ui_storage && ui_storage->job) ui_storage->job(&j);
    snprintf(dlg_title, sizeof dlg_title, "%s", what);
    snprintf(dlg_text, sizeof dlg_text, "%s", j.state != 1 && j.error[0] ? j.error :
             j.state == 1 ? "Another job is running. Try again when it\xE2\x80\x99s done." : "It\xE2\x80\x99s in use right now. Try again in a moment.");
    snd(PIN_SHELL_SOUND_ERROR);
    open_dlg(DLG_INFO);
}
static void sto_run(int p)
{
    const ui_storage_t *s = ui_storage;
    if (!s) return;
    int r;
    if (p >= 5 || p == 4) {                       // the suspended game (RAM and card)
        r = s->clear_suspend ? s->clear_suspend(sto_id) : UI_NOSYS;
        if (r != 0 && r != -1) { sto_refused("The suspended game wasn\xE2\x80\x99t deleted"); return; }
        st_gen_seen = 0xFFFFFFFFu;
        if (p == 4) { toast(TO_OK, UI_ICON_CHECK, "Suspended game deleted", sto_title); return; }
        p -= 4;
    }
    if (p == 3) {
        r = s->clear_saves ? s->clear_saves(sto_id) : UI_NOSYS;
        if (r == 0) toast(TO_OK, UI_ICON_CHECK, "Saves cleared", sto_title);
        else sto_refused("The saves weren\xE2\x80\x99t cleared");
        return;
    }
    if (p == 1 || p == 2 || p == 7) {
        r = p == 7 ? (s->move ? s->move(sto_id, sto_move_to) : UI_NOSYS) : (s->uninstall ? s->uninstall(sto_id, p == 1) : UI_NOSYS);
        if (r == 0) {
            snprintf(dlg_title, sizeof dlg_title, "%s %s", p == 7 ? "Moving" : "Uninstalling", sto_title);
            snprintf(dlg_text, sizeof dlg_text, p == 7 ? "Moving it to %s." : "Removing its files%s.", p == 7 ? sto_move_label : p == 1 ? "; its saves stay" : " and saves");
            open_dlg(DLG_APP_JOB);
        } else if (r == -2) sto_refused("There isn\xE2\x80\x99t enough space there");
        else sto_refused(p == 7 ? "It wasn\xE2\x80\x99t moved" : "It wasn\xE2\x80\x99t uninstalled");
    }
}
static int test_list_state;             // ui_test_list_state: 0 as it is, 1 loading, 2 empty, 3 error (host tours)
// Settings > Stores: the stores and bridges, then "Add a store".
#define STORES_LIST_ID (ULIST_ID_MIN + 0x80000)
static ulist_t stores_list;
// Bridges the store offers that are not on this console: rows after the stores.
static int stores_offer[MAXBR], nstores_offer;
static void stores_offer_scan(void)
{
    nstores_offer = 0;
    for (int i = 0; i < nsbr && nstores_offer < MAXBR; i++)
        if (bridge_store(sbr[i].id) < 0 && installed_version(sbr[i].id) < 0) stores_offer[nstores_offer++] = i;
}
static void stores_list_get(ulist_t *L, int i, ulist_row_t *r)
{
    static char sm[200];
    (void)L;
    if (i >= nstores && i < nstores + nstores_offer) {          // a bridge the store offers
        const struct pin_store_game *o = &sbr[stores_offer[i - nstores]];
        const tce_t *bi = bridge_icon(o->id);
        r->title = o->title;
        r->sub = "Store Bridge \xC2\xB7 in the store \xC2\xB7 adds a section to the Store";
        r->icon = UI_ICON_DOWNLOAD; r->icol = MUTED;
        if (bi) { r->art = &bi->t; test_bridge_art++; }
        r->badge = "Get"; r->bcol = TK_RASPBERRY_LIGHT;
        r->chevron = 1;
        return;
    }
    if (i >= nstores) {
        r->title = "Add a store"; r->icon = UI_ICON_PLUS; r->icol = INK; r->chevron = 1;
        r->sub = "Other people can run pinstant stores too. Add one by its address.";
        return;
    }
    const struct pin_store_info *st = &stores[i];
    const char *bp = bridge_pkg(i);
    snprintf(sm, sizeof sm, "%s \xC2\xB7 %s", st->url, !st->enabled ? "Off" : st->signed_in ? "Signed in" : "Not signed in");
    if (st->enabled && st->signed_in && st->user_name[0]) snprintf(sm, sizeof sm, "%s \xC2\xB7 Signed in as %s", st->url, st->user_name);
    if (bp) snprintf(sm, sizeof sm, "Store Bridge \xC2\xB7 %s", !st->enabled ? "Off" : st->state == PIN_STORE_ERROR ? "Not working, it may need an update" :
                     "Shows another catalogue as a store section");
    r->title = st->name; r->sub = sm;
    r->tcol = st->enabled ? INK : MUTED;
    r->icon = bp ? UI_ICON_LINK : UI_ICON_GLOBE;
    r->icol = st->enabled ? (bp && st->state == PIN_STORE_ERROR ? TK_WARNING : TK_RASPBERRY_LIGHT) : MUTED;
    const tce_t *bi = bp && !(st->enabled && st->state == PIN_STORE_ERROR) ? bridge_icon(bp) : 0;
    if (bi) { r->art = &bi->t; test_bridge_art++; }
    r->badge = st->is_default ? "Default" : bp ? "Bridge" : !st->enabled ? "Off" : 0;
    r->bcol = st->enabled ? TK_RASPBERRY_LIGHT : MUTED;
    r->chevron = 1;
}

// Settings > Storage is one list (ui_list.h): everything installed, with
// its size and what it is, sorted and filtered as asked (OK on a row: what to
// do with it, DLG_APP), then the card's own actions and facts and the other
// devices. The rows are an order array over inst[], built again only when
// something changed; sizes on show are asked per row on screen.
enum { SR_APP, SR_SETUP, SR_INBOX, SR_FORMAT, SR_MOVE_SYS, SR_INFO_SYS, SR_INFO_VOL, SR_INFO_FMT, SR_DEV };
typedef struct { int kind, a; } sto_row_t;
#define STO_LIST_ID 0x100000
static sto_row_t *sto_rows;
static int sto_nrows, sto_cap, sto_napps, sto_sort, sto_filter;
static uint32_t sto_sig;
static ulist_t sto_list;
static ui_storage_dev_t sto_dv[4];
static int sto_ndev;
static const char *const sto_sort_name[] = { "Size", "Name", "Kind", "Last played" };
static const char *const sto_filter_name[] = { "Everything", "Games", "Apps", "Engines" };   // store bridges count as apps
static int sto_kind(const installed_t *e)             // 1 game, 2 app, 3 engine, 4 bridge
{
    return !strcmp(e->type, "engine") ? 3 : !strcmp(e->type, "bridge") ? 4 : !strcmp(e->type, "app") ? 2 : 1;
}
static int sto_cmp(const void *pa, const void *pb)
{
    const installed_t *a = &inst[((const sto_row_t *)pa)->a], *b = &inst[((const sto_row_t *)pb)->a];
    int r = 0;
    if (sto_sort == 0) r = a->size > b->size ? -1 : a->size < b->size ? 1 : 0;
    else if (sto_sort == 2) r = sto_kind(a) - sto_kind(b);
    else if (sto_sort == 3) r = a->last_played > b->last_played ? -1 : a->last_played < b->last_played ? 1 : 0;
    if (!r) r = strcasecmp(a->title, b->title);
    return r ? r : strcmp(a->id, b->id);
}
static void sto_add(int kind, int a)
{
    if (sto_nrows >= sto_cap) {
        int cap = sto_cap ? sto_cap * 2 : 256;
        sto_row_t *p = realloc(sto_rows, sizeof *p * (size_t)cap);
        if (!p) return;
        sto_rows = p; sto_cap = cap;
    }
    sto_rows[sto_nrows].kind = kind;
    sto_rows[sto_nrows++].a = a;
}
static void sto_build(void)
{
    int cs = card_state();
    sto_ndev = 0;
    sto_move_to = -1;
    int ninst_dev = 0;
    if (ui_storage && ui_storage->device)
        while (sto_ndev < 4 && ui_storage->device(sto_ndev, &sto_dv[sto_ndev]) == 0) {
            if (sto_dv[sto_ndev].can_install && sto_dv[sto_ndev].present) ninst_dev++;
            sto_ndev++;
        }
    uint32_t sig = 2166136261u;
    #define SIG(v) (sig = (sig ^ (uint32_t)(v)) * 16777619u)
    SIG(games_gen_seen); SIG(ninst); SIG(cs); SIG(sinfo.inbox_count); SIG(sto_sort); SIG(sto_filter); SIG(sto_ndev); SIG(sinfo.format);
    SIG(card_holds_system());
    for (int d = 0; d < sto_ndev; d++) {
        SIG(sto_dv[d].present); SIG(sto_dv[d].kind);
        if (sto_dv[d].kind != 0 && ninst_dev > 1 && sto_dv[d].can_install) { sto_move_to = d; snprintf(sto_move_label, sizeof sto_move_label, "%s", sto_dv[d].label); }
    }
    #undef SIG
    if (sig == sto_sig && sto_list.inited) return;
    char keep[65] = "";                  // the focus stays on the same thing when the order changes under it
    int cur = focus - STO_LIST_ID;
    if (sto_list.inited && cur >= 0 && cur < sto_nrows && sto_rows[cur].kind == SR_APP && sto_rows[cur].a < ninst && sig != sto_sig)
        snprintf(keep, sizeof keep, "%s", inst[sto_rows[cur].a].id);
    int keep_kind = sto_list.inited && cur >= 0 && cur < sto_nrows ? sto_rows[cur].kind : -1;
    sto_sig = sig;
    sto_nrows = 0;
    for (int i = 0; i < ninst; i++)
        if (!sto_filter || (sto_kind(&inst[i]) == 4 ? 2 : sto_kind(&inst[i])) == sto_filter) sto_add(SR_APP, i);
    sto_napps = sto_nrows;
    if (sto_napps > 1) qsort(sto_rows, (size_t)sto_napps, sizeof *sto_rows, sto_cmp);
    if (cs == PIN_CARD_FOREIGN) sto_add(SR_SETUP, 0);
    if (has_service(PIN_DASH_INBOX) && cs == PIN_CARD_READY && sinfo.inbox_count > 0) sto_add(SR_INBOX, 0);
    sto_add(SR_MOVE_SYS, 0);
    if (cs != PIN_CARD_NONE && cs != PIN_CARD_BUSY) sto_add(SR_FORMAT, 0);
    for (int d = 0; d < sto_ndev; d++) if (sto_dv[d].kind != 0) sto_add(SR_DEV, d);
    if (cs == PIN_CARD_READY || cs == PIN_CARD_NEWER) {
        if (card_holds_system()) sto_add(SR_INFO_SYS, 0);
        if (sinfo.volume_id[0]) sto_add(SR_INFO_VOL, 0);
        if (sinfo.format) sto_add(SR_INFO_FMT, 0);
    }
    sto_list.count = sto_nrows;
    int infocus = focus >= STO_LIST_ID && focus < STO_LIST_ID + 0x40000;
    ulist_reset(&sto_list);
    if (infocus && keep_kind >= 0) {     // (ulist puts the focus on the first row on a new version; say where instead)
        int to = -1;
        for (int i = 0; i < sto_nrows && to < 0; i++)
            if (sto_rows[i].kind == keep_kind && (keep_kind != SR_APP || !strcmp(inst[sto_rows[i].a].id, keep))) to = i;
        if (to >= 0) { sto_list.inited = 1; sto_list.seen_version = sto_list.version; sto_list.nhdr = 0;
                       if (sto_napps) sto_list.hdr[sto_list.nhdr++] = 0;
                       if (sto_napps < sto_nrows) sto_list.hdr[sto_list.nhdr++] = sto_napps;
                       focus = STO_LIST_ID + to; sto_list.cur = to; }
    }
}
static const char *sto_header(ulist_t *L, int i)
{
    static char h[96];
    (void)L;
    if (i == 0 && sto_napps) {
        if (sto_filter) snprintf(h, sizeof h, "%s \xC2\xB7 %d installed \xC2\xB7 by %s", sto_filter_name[sto_filter], sto_napps, sto_sort == 0 ? "size" : sto_sort == 1 ? "name" : sto_sort == 2 ? "kind" : "last played");
        else snprintf(h, sizeof h, "%d installed \xC2\xB7 by %s", sto_napps, sto_sort == 0 ? "size" : sto_sort == 1 ? "name" : sto_sort == 2 ? "kind" : "last played");
        return h;
    }
    return i == sto_napps ? "Game card and devices" : 0;
}
// An installed thing's icon, when the cache has it or the list has come to rest (a moving list asks for nothing new).
static const utex *sto_art(const ulist_t *L, const installed_t *e)
{
    uint64_t rev = pin_shell_app_art_revision(e->app, PIN_ART_ICON);
    char key[112];
    snprintf(key, sizeof key, "L%d:%s:%08lx%08lx", PIN_ART_ICON, e->id, (unsigned long)(rev >> 32), (unsigned long)(rev & 0xffffffffu));
    const tce_t *t = tc_slot(key);
    if (t) return t->t.id ? &t->t : 0;
    if (fabsf(L->scroll - L->scroll_t) > 120 || uploads_left <= 0) return 0;
    uploads_left--;
    struct pin_image im = pf_app_art(e->app, PIN_ART_ICON);
    if (!im.pixels) { tc_miss(key, art_retry(5000)); return 0; }
    t = tc_add(key, im, art_spec[PIN_ART_ICON].round, 128, 0);
    return t && t->t.id ? &t->t : 0;
}
static void sto_get(ulist_t *L, int i, ulist_row_t *r)
{
    static char sub[200], val[32];
    char a[32], c[32];
    const sto_row_t *row = &sto_rows[i];
    sub[0] = val[0] = 0;
    r->sub = sub; r->value = val;
    switch (row->kind) {
    case SR_APP: {
        const installed_t *e = &inst[row->a];
        ui_app_usage_t u;
        int ur = sto_usage(e->id, &u), k = sto_kind(e);
        const char *kind = k == 3 ? "Engine" : k == 4 ? "Store Bridge" : k == 2 ? (!strcasecmp(e->category, "Screen savers") ? "Screen saver" : "App") : "Game";
        char sv[40] = "", sp[40] = "";
        if (ur == 0) {
            fmt_size(val, sizeof val, u.app_bytes + u.save_bytes + u.suspend_bytes);
            fmt_size(a, sizeof a, u.app_bytes);
            if (u.save_bytes) { fmt_size(c, sizeof c, u.save_bytes); snprintf(sv, sizeof sv, " \xC2\xB7 saves %s", c); }
            if (u.suspend_bytes) { fmt_size(c, sizeof c, u.suspend_bytes); snprintf(sp, sizeof sp, " \xC2\xB7 suspended %s", c); r->badge = "Suspended"; r->bcol = TK_INFO; }
            snprintf(sub, sizeof sub, "%s \xC2\xB7 %s%s%s%s%s", kind, a, sv, sp, sto_ndev > 1 && u.device < sto_ndev ? " \xC2\xB7 on " : "",
                     sto_ndev > 1 && u.device < sto_ndev ? sto_dv[u.device].label : "");
        } else {
            fmt_size(val, sizeof val, e->size);
            snprintf(sub, sizeof sub, "%s%s", kind, ur == 1 ? " \xC2\xB7 counting\xE2\x80\xA6" : "");
        }
        r->title = e->title;
        r->vcol = INK;
        r->icon = k == 3 ? UI_ICON_CODE : k == 4 ? UI_ICON_LINK : k == 2 ? UI_ICON_SPARKLE : UI_ICON_GAMEPAD;
        r->art = sto_art(L, e);
        r->chevron = 1;
        break; }
    case SR_SETUP:
        r->title = "Set up this card"; r->icon = UI_ICON_CHECK; r->icol = TK_SUCCESS; r->chevron = 1;
        snprintf(sub, sizeof sub, "Adds a games folder and keeps your files");
        break;
    case SR_INBOX:
        r->title = "Install games from the card"; r->icon = UI_ICON_DOWNLOAD; r->icol = INK; r->chevron = 1;
        snprintf(sub, sizeof sub, "%d package%s in the inbox folder", sinfo.inbox_count, sinfo.inbox_count == 1 ? "" : "s");
        break;
    case SR_FORMAT:
        r->title = card_holds_system() ? "Erase games" : "Format card"; r->tcol = TK_ERROR; r->icon = UI_ICON_TRASH; r->icol = TK_ERROR; r->chevron = 1;
        snprintf(sub, sizeof sub, "%s", card_holds_system() ? "Erases games and saves; keeps the system" : "Erases everything on the card");
        break;
    case SR_MOVE_SYS:
        r->title = "Move the system to this SD card"; r->icon = UI_ICON_CARD; r->icol = INK; r->chevron = 1;
        snprintf(sub, sizeof sub, "Check backups and space before confirming");
        break;
    case SR_INFO_SYS:
        r->title = "This SD card also holds the system"; r->icon = UI_ICON_INFO; r->icol = INK;
        snprintf(sub, sizeof sub, "Power off before removing it");
        break;
    case SR_INFO_VOL: r->title = "Volume ID"; r->icon = UI_ICON_INFO; snprintf(val, sizeof val, "%s", sinfo.volume_id); break;
    case SR_INFO_FMT: r->title = "Card format version"; r->icon = UI_ICON_INFO; snprintf(val, sizeof val, "%d", sinfo.format); break;
    case SR_DEV: {
        const ui_storage_dev_t *d = &sto_dv[row->a];
        r->title = d->label[0] ? d->label : "System key"; r->icon = UI_ICON_GEAR;
        if (d->present) {
            fmt_size(a, sizeof a, d->size_bytes - d->free_bytes);
            fmt_size(c, sizeof c, d->free_bytes);
            snprintf(sub, sizeof sub, "%s used%s", a, d->read_only ? " \xC2\xB7 read-only" : "");
            snprintf(val, sizeof val, "%s free", c);
        } else snprintf(sub, sizeof sub, "Not connected");
        break; }
    }
}
static void storage_list(float px, float y, float pw)
{
    char b[96];
    sto_build();
    // sort and filter (Left/Right or OK steps through them), and the library
    float bx = px;
    snprintf(b, sizeof b, "Sort: %s", sto_sort_name[sto_sort]);
    if (button(624, bx, y, b, UI_ICON_SLIDERS, BTN_GLASS) == 2) { sto_sort = (sto_sort + 1) % 4; snd(PIN_SHELL_SOUND_SELECT); }
    bx += btn_w(b, UI_ICON_SLIDERS, 0) + TK_SPACE_2;
    snprintf(b, sizeof b, "Show: %s", sto_filter_name[sto_filter]);
    if (button(625, bx, y, b, UI_ICON_SEARCH, BTN_GLASS) == 2) { sto_filter = (sto_filter + 1) % 4; snd(PIN_SHELL_SOUND_SELECT); }
    float lw = btn_w("Your library", UI_ICON_CLOUD, 0);
    if (button(4499, px + pw - lw, y, "Your library", UI_ICON_CLOUD, BTN_GLASS) == 2) push_page(PG_LIBRARY, 0);
    y += 72 + TK_SPACE_2;
    sto_list.id0 = STO_LIST_ID;
    sto_list.get = sto_get;
    sto_list.header = sto_header;
    sto_list.empty_title = "Nothing to show";
    sto_list.empty_text = "Nothing installed matches this filter.";
    int real_count = sto_list.count;
    if (test_list_state == 1) sto_list.count = -1;                       // host tours: the list's own states
    else if (test_list_state == 2) sto_list.count = 0;
    sto_list.error = test_list_state == 3 ? "The card can\xE2\x80\x99t be read just now. Take it out and put it back in." : 0;
    int chosen = ulist(&sto_list, px, y, pw, HINT_Y - 12 - y, frame_pressed, 0);
    sto_list.count = real_count;
    if (key_info && dlg == DLG_NONE && ulist_active == &sto_list && ulist_focused(&sto_list) && focus - STO_LIST_ID < sto_napps &&      // I: straight to its page
        open_details(inst[sto_rows[focus - STO_LIST_ID].a].id)) return;
    if (chosen >= 0 && chosen < sto_nrows) {
        const sto_row_t *row = &sto_rows[chosen];
        switch (row->kind) {
        case SR_APP: open_app_dlg(row->a); sto_dlg_details = 1; break;
        case SR_SETUP: open_dlg(DLG_FOREIGN); break;
        case SR_INBOX:
            if (has_service(PIN_DASH_INBOX) && pin_shell_install_inbox() == 0) {
                my_job = 3;
                snprintf(dlg_title, sizeof dlg_title, "Installing games");
                open_dlg(DLG_PROGRESS);
            }
            break;
        case SR_FORMAT: open_dlg(DLG_FORMAT1); break;
        case SR_MOVE_SYS: open_dlg(DLG_MIGRATE_STOP); break;
        default: break;
        }
    }
}
// The focus id of a Storage row, for tests that knew the rows by their old ids
// (4400 + inst index; 620 set up, 621 format, 622 inbox, 623 move the system).
static int sto_test_id(int id)
{
    int kind = id == 620 ? SR_SETUP : id == 621 ? SR_FORMAT : id == 622 ? SR_INBOX : id == 623 ? SR_MOVE_SYS : id >= 4400 && id < 4499 ? SR_APP : -1;
    if (id >= 1420 && id <= 1440 && screen == SCR_SETTINGS && set_section == SET_STORES)       // Stores rows, "Add a store"
        return STORES_LIST_ID + (id == 1440 ? nstores + nstores_offer : id - 1420);
    if (kind < 0 || !(screen == SCR_SETTINGS && set_section == SET_CARD)) return id;
    for (int i = 0; i < sto_nrows; i++)
        if (sto_rows[i].kind == kind && (kind != SR_APP || sto_rows[i].a == id - 4400)) return STO_LIST_ID + i;
    return id;
}

// ---- Settings > Theme
static utex bg_thumb[8];
static char bg_names[8][48];
static int nbg_thumb = -1, nbg_names;
// A small picture of a theme: background, a panel, tiles, an accent pill.
static void theme_preview(float x, float y, float w, float h, int light, int acc)
{
    theme_t p;
    theme_make(light, acc, &p);
    ugfx_rrect(x, y, w, h, TK_RADIUS_MD, p.void_);
    float s = h / 180;
    ugfx_rrect(x + 16 * s, y + 14 * s, w - 32 * s, 18 * s, 9 * s, p.carbon);
    ugfx_rrect(x + 22 * s, y + 18 * s, 40 * s, 10 * s, 5 * s, p.acc_soft);
    for (int i = 0; i < 3; i++) ugfx_rrect(x + 16 * s + i * (w - 32 * s + 12 * s) / 3, y + 48 * s, (w - 32 * s - 24 * s) / 3, 60 * s, 8 * s, p.graphite);
    ugfx_rrect(x + 16 * s, y + 124 * s, 90 * s, 12 * s, 6 * s, p.ink);
    ugfx_rrect(x + 16 * s, y + 144 * s, 140 * s, 9 * s, 4 * s, p.muted);
    ugfx_rrect_grad(x + w - 116 * s, y + 124 * s, 100 * s, 30 * s, 15 * s, p.grad_l, p.grad_c, 0.45f, p.grad_d);
}
// Settings > Theme > Picture > From your phone (PLATFORM_PLAN 7c): a QR code
// for <store>/u/<code>; the shell does the session (ui_phone_upload).
const ui_phone_upload_t *ui_phone_upload;
static int phone_active;
static void open_phone_upload(void)
{
    if (!ui_phone_upload) {
        snprintf(dlg_title, sizeof dlg_title, "Coming soon");
        snprintf(dlg_text, sizeof dlg_text, "Sending a picture from your phone comes in an update. Pictures already sent appear here.");
        open_dlg(DLG_INFO);
        return;
    }
    ui_phone_upload->start();
    phone_active = 1;
    open_dlg(DLG_PHONE);
}
static void phone_cancel(void)
{
    if (phone_active && ui_phone_upload) ui_phone_upload->cancel();
    phone_active = 0;
}
// A QR code (black on a white tile with a 4-module quiet zone), encoded when
// the text changes; runs of dark modules are drawn as one rectangle each.
static void draw_qr(const char *text, float x, float y, float size)
{
    static char last[320];               // (a link is at most 255 characters)
    static uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(12)];
    static int ok;
    if (strcmp(last, text)) {
        uint8_t tmp[sizeof qr];
        snprintf(last, sizeof last, "%s", text);
        ok = qrcodegen_encodeText(text, tmp, qr, qrcodegen_Ecc_MEDIUM, 1, 12, qrcodegen_Mask_AUTO, true);
    }
    ugfx_rrect(x, y, size, size, TK_RADIUS_MD, 0xFFFFFFFFu);
    if (!ok) return;
    int n = qrcodegen_getSize(qr);
    float m = floorf(size / (n + 8));
    if (m > 2 && ((int)m & 1)) m -= 1;   // an even module: whole pixels on a half-size picture of the screen too
    float ox = x + floorf((size - m * n) / 2), oy = y + floorf((size - m * n) / 2);
    for (int r = 0; r < n; r++)
        for (int c = 0; c < n;) {
            if (!qrcodegen_getModule(qr, c, r)) { c++; continue; }
            int s = c;
            while (c < n && qrcodegen_getModule(qr, c, r)) c++;
            ugfx_rect(ox + s * m, oy + r * m, (c - s) * m, m, 0xFF000000u);
        }
}
static void bg_list_refresh(void)
{
    for (int i = 0; i < 8; i++) ugfx_tex_free(&bg_thumb[i]);
    snprintf(bg_names[0], sizeof bg_names[0], "%s", UI_BG_BUILTIN);      // the dashboard's own, first
    nbg_names = ui_bg_list ? ui_bg_list(bg_names + 1, 7) : 0;
    if (nbg_names < 0) nbg_names = 0;
    nbg_names++;
    nbg_thumb = 0;
}
#ifdef PIN_SHELL_HAS_WORK2
// Settings > Theme thumbnails: decoded and scaled on a worker, one at a time;
// the frame only uploads the 320x180 result.
static struct { struct pin_shell_work w; int live, idx; char name[48]; uint32_t *t; } bgt;
static void bg_thumb_run(void *arg)
{
    (void)arg;
    int w, h;
    uint32_t *px = bg_load_worker(bgt.name, &w, &h);
    bgt.t = px ? bg_scaled(px, w, h, 320, 180) : 0;
    free(px);
}
static void bg_thumb_step(void)
{
    if (bgt.live) {
        if (!pin_shell_work_done(&bgt.w)) return;
        bgt.live = 0;
        if (bgt.idx == nbg_thumb && !strcmp(bg_names[bgt.idx], bgt.name)) {   // still the list it was made for
            if (bgt.t) ugfx_tex_argb(&bg_thumb[nbg_thumb], bgt.t, 320, 180, 320, 12, 512);
            nbg_thumb++;
        }
        free(bgt.t); bgt.t = 0;
        return;
    }
    bgt.idx = nbg_thumb;
    snprintf(bgt.name, sizeof bgt.name, "%s", bg_names[nbg_thumb]);
    bgt.live = 1;
    bgt.w.fn = bg_thumb_run; bgt.w.arg = 0;
    pin_shell_work_submit2(&bgt.w, PIN_SHELL_WORK_VISIBLE | PIN_SHELL_WORK_F_IO);
}
#endif
int ui_scale_percent(void) { return ui_scale; }
void ui_panel_look(int *light, uint32_t *accent, int *blur, int *dim)
{
    *light = th_light;
    *accent = accents[th_accent].core & 0xffffff;
    *blur = look_glass == UGLASS_BLUR ? look_blur : 0;
    *dim = look_dim;
}
void ui_scale_set(int percent)
{
    if (percent < 100 || percent > 200 || percent % 25 || percent == ui_scale) return;
    ui_scale = percent;
    if ((ui_scale_save && ui_scale_save(ui_scale) < 0) ||
        (!ui_scale_save && ui_store_write && theme_save() < 0))
        toast(TO_WARN, UI_ICON_ALERT, "UI scale", "Could not save this setting");
}
static void theme_section(float px, float y, float pw, float rg)
{
    static const char *const sizes[] = { "100%", "125%", "150%", "175%", "200%" };
    int scale_index = (ui_scale - 100) / 25;
    if (choice_row_ex(1599, px, y, pw, 80, "UI scale", 0, sizes, 5, &scale_index, 1)) {
        ui_scale_set(100 + 25 * scale_index);
    }
    y += 80 + rg;
    if (phone_active && dlg != DLG_PHONE) phone_cancel();     // the dialog was closed (Esc): end the session
    static const char *bgv[] = { "Plain", "Gradient", "Picture", "Shader" }, *blurv[] = { "Off", "Soft", "Strong" };
    ugfx_text(UI_FONT_SHELF, px, y, INK, "Appearance");
    y += 64;                                       // room for the focused tile's growth and ring
    float tw = (pw - 24) / 2, thh = tw * 9 / 32;
    for (int m = 0; m < 2; m++) {
        float tx = px + m * (tw + 24);
        int f = focusable(1500 + m, tx, y, tw, thh + 64, TK_RADIUS_LG, 0);
        ugfx_surface(tx, y, tw, thh + 64, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
        theme_preview(tx + 12, y + 12, tw - 24, thh - 12, m, th_accent);
        int on = th_light == m;
        ugfx_text(UI_FONT_LABEL, tx + 20, vc(UI_FONT_LABEL, y + thh, 64), f || on ? INK : MUTED, m ? "Light" : "Dark");
        if (on) ugfx_icon(UI_ICON_CHECK, tx + tw - 20 - 32, y + thh + 16, 32, TK_RASPBERRY_LIGHT);
        if (f == 2 && !on) { snd(PIN_SHELL_SOUND_SELECT); theme_apply(m, th_accent); theme_save(); }
        fx_end();
    }
    y += thh + 64 + rg + 24;

    ugfx_text(UI_FONT_SHELF, px, y, INK, "Accent colour");
    y += 48;
    int shown = th_accent;
    int swatches = (int)fmaxf(1, pw / 96);
    for (int i = 0; i < TK_ACCENT_COUNT; i++) {
        if (i && i % swatches == 0) y += 96;
        float sx = px + (i % swatches) * 96;
        int f = focusable(1510 + i, sx, y, 80, 80, 40, 0);
        if (f) shown = i;
        ugfx_circle(sx + 40, y + 40, 32, accents[i].core);
        if (i == th_accent) ugfx_icon(UI_ICON_CHECK, sx + 24, y + 24, 32, accents[i].on);
        if (f == 2 && i != th_accent) { snd(PIN_SHELL_SOUND_SELECT); theme_apply(th_light, i); theme_save(); }
        fx_end();
    }
    float name_x = ((TK_ACCENT_COUNT - 1) % swatches + 1) * 96 + 16;
    if (name_x + 160 > pw) { y += 64; name_x = 0; }
    ugfx_text_fit(UI_FONT_LABEL, px + name_x, vc(UI_FONT_LABEL, y, 80), INK, accents[shown].name, pw - name_x);
    y += 80 + rg + 24;

    ugfx_text(UI_FONT_SHELF, px, y, INK, "Background");
    y += 48;
    int index = shader_index();
    int k = bg_shader[0] ? 3 : bg_kind;
    if (choice_row_ex(1520, px, y, pw, 88, "Behind everything",
                      k == 3 ? (index >= 0 ? apps[index].title : "Waiting for shader") : k == BG_PICTURE ? "A picture of yours, dimmed so text stays easy to read" :
                      k == BG_GRADIENT ? "A soft glow in your accent colour" : "The plain theme background", bgv, bg_shader[0] ? 4 : 3, &k, 1) && k < 3) {
        bg_shader[0] = 0;
        bg_kind = k;
        if (bg_kind == BG_PICTURE && !bg_name[0]) { if (nbg_thumb < 0) bg_list_refresh(); if (nbg_names) snprintf(bg_name, sizeof bg_name, "%s", bg_names[0]); }
        theme_save();
    }
    y += 88 + rg;
    if (bg_shader[0]) {
        slider_unit = "%";
        if (slider_row(1540, px, y, pw, 88, "Dim the shader", &shader_dim, 0, 80, 10)) theme_save();
        slider_unit = "";
        y += 88 + rg;
        static const char *fpsv[] = { "60 fps", "30 fps" };
        int fi = shader_fps == 30;
        if (choice_row_ex(1542, px, y, pw, 88, "Shader frame rate",
                          fi ? "Every other frame, with twice the time: a sharper picture" : "Every frame: the smoothest motion",
                          fpsv, 2, &fi, 1)) { shader_fps = fi ? 30 : 60; theme_save(); }
        y += 88 + rg;
    } else if (bg_kind == BG_PICTURE) {
        if (nbg_thumb < 0) bg_list_refresh();
#ifdef PIN_SHELL_HAS_WORK2
        if (bg_lazy() && nbg_thumb < nbg_names) bg_thumb_step();   // decoded and scaled on a worker, one at a time
        else
#endif
        if (nbg_thumb < nbg_names && ui_bg_load) {       // one thumbnail per frame
            int w, h;
            uint32_t *px0 = pf_bg_load(bg_names[nbg_thumb], &w, &h);
            uint32_t *t = px0 ? bg_scaled(px0, w, h, 320, 180) : 0;
            if (t) ugfx_tex_argb(&bg_thumb[nbg_thumb], t, 320, 180, 320, 12, 512);
            free(t);
            free(px0);
            nbg_thumb++;
        }
        float cw = 288, chh = 162, cx = px;
        int f = focusable(1529, cx, y, cw, chh, TK_RADIUS_MD, 0);
        ugfx_rrect(cx, y, cw, chh, TK_RADIUS_MD, TK_GRAPHITE);
        ugfx_icon(UI_ICON_CAMERA, cx + cw / 2 - 24, y + 36, 48, f ? TK_RASPBERRY_LIGHT : MUTED);
        text_c(UI_FONT_META_BOLD, cx + cw / 2, y + 100, INK, "From your phone");
        if (f == 2) open_phone_upload();
        fx_end();
        cx += cw + 20;
        for (int i = 0; i < nbg_names && cx + cw <= px + pw + 1; i++, cx += cw + 20) {
            int g = focusable(1530 + i, cx, y, cw, chh, TK_RADIUS_MD, 0);
            if (bg_thumb[i].id) ugfx_image(&bg_thumb[i], cx, y, cw, chh, 0xFFFFFFFFu);
            else ugfx_rrect(cx, y, cw, chh, TK_RADIUS_MD, TK_GRAPHITE);
            if (!strcmp(bg_names[i], bg_name)) {
                ugfx_circle(cx + cw - 26, y + 26, 18, thm.grad_c);
                ugfx_icon(UI_ICON_CHECK, cx + cw - 40, y + 12, 28, thm.on_acc);
            }
            if (g == 2) { snd(PIN_SHELL_SOUND_SELECT); snprintf(bg_name, sizeof bg_name, "%s", bg_names[i]); theme_save(); }
            fx_end();
        }
        y += chh + rg + 10;
        if (!nbg_names) {
            ugfx_text(UI_FONT_META, px, y, MUTED, "No pictures yet. Send one from your phone: it appears here.");
            y += 40;
        }
        if (slider_row(1540, px, y, pw, 88, "Dim the picture", &bg_dim, 0, 80, 10)) theme_save();
        y += 88 + rg;
        int bl = bg_blur;
        if (choice_row_ex(1541, px, y, pw, 88, "Blur", "Softens a busy picture behind the text", blurv, 3, &bl, 1)) { bg_blur = bl; theme_save(); }
        y += 88 + rg;
    }
    y += 24;
    ugfx_text(UI_FONT_SHELF, px, y, INK, "Style");
    y += 48;
    {
        // Blurred glass and the smoke ring are drawn by GPU programs: offered only where
        // this console has them and they have not failed (ui_gfx.h).
        // Glass: Off or On; when on, Glass blur 0 to 100% (0%: see-through without blur).
        static const char *glv[] = { "Off", "On" }, *qv[] = { "Balanced", "High" };
        int fxp = ugfx_fx_possible();
        int g = look_glass != UGLASS_OFF;
        if (choice_row_ex(1560, px, y, pw, 88, "Glass", g ? "Bars, buttons and panels are see-through, with a thin bright edge" :
                          "Bars, buttons and panels are flat and solid", glv, 2, &g, 1)) {
            look_glass = !g ? UGLASS_OFF : look_blur ? UGLASS_BLUR : UGLASS_SIMPLE; fx_trial_arm(); theme_save();
        }
        y += 88 + rg;
        if (g) {
            int bl = look_blur;
            slider_unit = "%";
            if (slider_row(1563, px, y, pw, 88, fxp ? "Glass blur" : "Glass blur (cards only here)", &bl, 0, 100, 1)) {
                look_blur = bl; look_glass = bl ? UGLASS_BLUR : UGLASS_SIMPLE; fx_trial_arm(); theme_save();   // live: the worker re-bakes
            }
            y += 88 + rg;
            if (!th_light) {                             // (the light theme's glass is white: not dimmed)
                int dm = look_dim;
                if (slider_row(1564, px, y, pw, 88, "Glass dim", &dm, 50, 100, 5)) { look_dim = dm; theme_save(); }
                y += 88 + rg;
            }
            slider_unit = "";
        }
        {
            // every style; Smoke ring only where the GPU program is there. The row itself shows it.
            static const char *hl_name[HL_N] = { "Outline", "Smoke ring", "Glow", "Neon", "Shimmer", "Lift", "Underline" };
            static const char *hl_say[HL_N] = {
                "A solid outline round what you have selected", "A ring of moving smoke round what you have selected",
                "A soft glow in your accent colour that slowly breathes", "A bright line with a tight glow, like a neon tube",
                "A thin accent edge with a light running round it", "What you have selected rises, with a deeper shadow",
                "A short accent bar under what you have selected" };
            int map[HL_N], nm = 0, cur = 0;
            for (int i = 0; i < HL_N; i++) if (i != HL_SMOKE || fxp) { if (i == look_hl) cur = nm; map[nm++] = i; }
            const char *names[HL_N];
            for (int i = 0; i < nm; i++) names[i] = hl_name[map[i]];
            int still = reduce_motion && (look_hl == HL_SMOKE || look_hl == HL_GLOW || look_hl == HL_SHIMMER);
            char say[120];
            snprintf(say, sizeof say, "%s%s", hl_say[look_hl], still ? " (still: Reduce motion is on)" : "");
            if (choice_row_ex(1561, px, y, pw, 88, "Highlight", say, names, nm, &cur, 1)) { hl_set(map[cur]); fx_trial_arm(); theme_save(); }
            y += 88 + rg;
        }
        if (fxp) {
            if (look_glass == UGLASS_BLUR || look_ring == URING_SMOKE) {
                int q = look_quality == UQUALITY_HIGH;
                if (choice_row_ex(1562, px, y, pw, 88, "Effect quality", q ? "Every effect is redrawn every frame, at full size" :
                                  "Effects are redrawn every second frame and the ring at half size: lighter on the console",
                                  qv, 2, &q, 1)) { look_quality = q ? UQUALITY_HIGH : UQUALITY_BALANCED; theme_save(); }
                y += 88 + rg;
            }
        } else if (ugfx_fx_fault()) {
            ugfx_text_wrap(UI_FONT_META, px, y, MUTED, "Blurred glass and the smoke ring were switched off after a graphics problem. They are offered again after a restart.", pw, 2);
            y += 64;
        }
    }
    y += 24;
    ugfx_text(UI_FONT_SHELF, px, y, INK, "Motion");
    y += 48;
    if (toggle_row(1550, px, y, pw, 88, "Reduce motion", "Pages appear without fading and lists move without gliding", &reduce_motion)) {
        snd(PIN_SHELL_SOUND_SELECT);
        theme_save();
    }
}

// Screen saver and audio rotations share a catalogue, never membership.
int (*ui_saver_preview)(const char *id);
void (*ui_saver_inhibit)(int on);
static const int saver_mins[] = { 0, 1, 2, 5, 10, 15, 30 };
static int saver_mi = 3;
#define SAVER_MAX 64
struct rotation { int count, defaults; char id[SAVER_MAX][65]; };
static struct rotation rotations[2];
static char saver_json[2 * SAVER_MAX * 68 + 128];
static int is_music_viz(int k)
{
    return is_saver(&apps[k]) && pin_shell_app_has_tag(aapp[k], "visualiser");
}
static int rotation_index(const struct rotation *r, const char *id)
{
    for (int i = 0; i < r->count; i++) if (!strcmp(r->id[i], id)) return i;
    return -1;
}
static void rotation_drop(struct rotation *r, int i)
{
    if (i < 0 || i >= r->count) return;
    r->count--;
    memmove(r->id + i, r->id + i + 1, (size_t)(r->count - i) * sizeof r->id[0]);
}
static int rotation_add(struct rotation *r, const char *id)
{
    if (!id[0] || strlen(id) > 64 || rotation_index(r, id) >= 0) return 0;
    if (r->count == SAVER_MAX) return -1;
    snprintf(r->id[r->count++], sizeof r->id[0], "%s", id);
    return 1;
}
static void rotation_read(struct rotation *r, const char *key, const char *legacy)
{
    memset(r, 0, sizeof *r);
    const char *p = strstr(saver_json, key);
    int array = p != 0;
    if (!p) p = strstr(saver_json, legacy);
    // IDs use only unescaped package characters. An explicit [] is empty.
    p = p ? strchr(p, ':') : 0;
    if (p && array) p = strchr(p, '[');
    while (p && *++p) {
        if (*p == ']' || *p == '}') break;
        if (*p != '"') continue;
        const char *end = strchr(++p, '"');
        if (!end) break;
        if (end > p && end - p <= 64) {
            char id[65];
            memcpy(id, p, end - p); id[end - p] = 0;
            if (!strchr(id, '\\') && !strchr(id, '\n') &&
                (array || (strcmp(id, "off") && strcmp(id, "random")))) rotation_add(r, id);
        }
        if (!array) break;
        p = end;
    }
    r->defaults = !array && !r->count;
}
static void saver_load(void)
{
    int n = ui_saver_cfg_read ? ui_saver_cfg_read(saver_json, (int)sizeof saver_json)
          : ui_store_read ? pf_store_read("screensaver.json", saver_json, sizeof saver_json - 1) : -1;
    saver_json[n > 0 && n < (int)sizeof saver_json ? n : 0] = 0;
    int m = pref_int(saver_json, "timeout_min", 5);
    for (int i = 0; i < 7; i++) if (saver_mins[i] == m) saver_mi = i;
    rotation_read(rotations, "\"rotation\"", "\"choice\"");
    rotation_read(rotations + 1, "\"audio_rotation\"", "\"music_choice\"");
}
static void saver_defaults(void)
{
    // Wait for the installed-app scan. Upgrade a single 7.2 choice in place.
    for (int j = 0; j < 2; j++) if (rotations[j].defaults && napps) {
        for (int k = 0; k < napps; k++)
            if (is_saver(&apps[k]) && is_music_viz(k) == j) rotation_add(rotations + j, apps[k].id);
        rotations[j].defaults = 0;
    }
}
static int saver_save(void)
{
    int n = snprintf(saver_json, sizeof saver_json, "{\"timeout_min\":%d", saver_mins[saver_mi]);
    for (int j = 0; j < 2; j++) {
        const struct rotation *r = rotations + j;
        n += snprintf(saver_json + n, sizeof saver_json - n, ",\"%s\":[", j ? "audio_rotation" : "rotation");
        for (int i = 0; i < r->count; i++)
            n += snprintf(saver_json + n, sizeof saver_json - n, "%s\"%s\"", i ? "," : "", r->id[i]);
        saver_json[n++] = ']';
    }
    saver_json[n++] = '}'; saver_json[n++] = '\n'; saver_json[n] = 0;
    if (ui_saver_cfg_write ? ui_saver_cfg_write(saver_json, n) >= 0
                           : ui_store_write && ui_store_write("screensaver.json", saver_json, n) >= 0) return 1;
    saver_load();
    toast(TO_WARN, UI_ICON_ALERT, "Could not save rotations", "Check the system drive.");
    return 0;
}
static void saver_removed(const char *id)
{
    if (bg_shader[0] && !strcmp(id, bg_shader)) { bg_shader[0] = 0; theme_save(); }
    int changed = 0;
    for (int j = 0; j < 2; j++) {
        int i = rotation_index(rotations + j, id);
        if (i >= 0) { rotation_drop(rotations + j, i); changed = 1; }
    }
    if (changed) { saver_defaults(); saver_save(); }
}
static void draw_saver_dialog(void)
{
    int k = 0;
    while (k < napps && strcmp(apps[k].id, sto_id)) k++;
    if (k == napps || !is_saver(&apps[k])) { close_dlg(); return; }
    int audio = is_music_viz(k), regular = rotation_index(rotations, sto_id);
    int music = rotation_index(rotations + 1, sto_id);
    int shader = ui_shader_frame && !strcmp(apps[k].format, "shadertoy");
    int current = shader && !strcmp(bg_shader, sto_id);
    const char *labels[] = { "Preview", regular < 0 ? "Add to screen saver rotation" : "Remove from screen saver rotation",
        music < 0 ? "Add to audio rotation" : "Remove from audio rotation", "Uninstall",
        current ? "Restore previous background" : "Set as background" };
    int icons[] = { UI_ICON_PLAY, regular < 0 ? UI_ICON_PLUS : UI_ICON_CHECK,
        UI_ICON_VOLUME, UI_ICON_TRASH, current ? UI_ICON_CHECK : UI_ICON_TV };
    // Keep the existing action IDs stable and put Uninstall last.
    const int order[] = { 0, 1, 2, 4, 3 };
    float w = 844, h = shader ? 612 : 516, x = (W - w) / 2, y = (H - h) / 2;
    ugfx_surface(x, y, w, h, TK_RADIUS_XL, USURF_DIALOG, TK_GRAPHITE);
    ugfx_text_fit(UI_FONT_DIALOG, x + 40, y + 32, INK, sto_title, w - 80);
    int pick = -1;
    int pos = 0;
    for (int j = 0; j < 5; j++) {
        int i = order[j];
        if (i == 4 && !shader) continue;
        int enable = i == 0 ? !!ui_saver_preview : i == 2 ? audio : i == 3 ? !!ui_storage : 1;
        ucol ink = enable ? INK : MUTED;
        if (row(enable ? 1800 + i : 0, x + 32, y + 108 + pos++ * 96, w - 64, 86,
                icons[i], ink, labels[i], ink, i == 2 && !audio ? "Only for audio-reactive shaders" : 0, 0) == 2) pick = i;
    }
    if (pick < 0) return;
    close_dlg();
    if (pick == 0) {
        if (ui_saver_preview(sto_id) < 0) toast(TO_WARN, UI_ICON_ALERT, "Preview unavailable", sto_title);
    } else if (pick == 4) {
        char previous[sizeof bg_shader];
        memcpy(previous, bg_shader, sizeof previous);
        snprintf(bg_shader, sizeof bg_shader, "%s", current ? "" : sto_id);
        if (theme_save() < 0) {
            memcpy(bg_shader, previous, sizeof bg_shader);
            toast(TO_WARN, UI_ICON_ALERT, "Could not save background", "Check the system drive.");
        } else toast(TO_OK, UI_ICON_CHECK, current ? "Previous background restored" : "Background set", current ? "" : sto_title);
    } else if (pick == 3) {
        sto_pending = 1;
        snprintf(dlg_title, sizeof dlg_title, "Uninstall %s?", sto_title);
        snprintf(dlg_text, sizeof dlg_text, "%s", current ?
            "This restores your previous background and removes the shader from both rotations. Its saves stay on this console." :
            "This removes the screen saver from both rotations. Its saves stay on this console.");
        open_dlg(DLG_APP_CONFIRM);
    } else {
        struct rotation *r = rotations + pick - 1;
        int i = rotation_index(r, sto_id);
        if (i >= 0) rotation_drop(r, i);
        else if (rotation_add(r, sto_id) < 0) {
            toast(TO_WARN, UI_ICON_ALERT, "Rotation full", "Remove a screen saver first.");
            return;
        }
        saver_save();
    }
}
static void saver_section(float px, float y, float pw, float rg)
{
    static const char *minv[] = { "Off", "1 minute", "2 minutes", "5 minutes", "10 minutes", "15 minutes", "30 minutes" };
    saver_defaults();
    ugfx_text(UI_FONT_SHELF, px, y, INK, "Shaders");
    y += 48;
    int m = saver_mi;
    if (choice_row_ex(1600, px, y, pw, 88, "Start screen saver after",
                      m ? "When nothing has been pressed for this long on the dashboard" : "It never starts by itself",
                      minv, 7, &m, 1)) { saver_mi = m; saver_save(); }
    y += 88 + rg + 12;
    char caption[96];
    snprintf(caption, sizeof caption, "%d in screen saver rotation    %d in audio rotation", rotations[0].count, rotations[1].count);
    ugfx_text(UI_FONT_META, px, y, MUTED, caption);
    y += 64;
    int ns = 0, cols = 4;
    float gx = 24, tw = (pw - (cols - 1) * gx) / cols, th = tw * 9 / 16;
    float rh = th + CARD_INFO_H + 32;
    for (int k = 0; k < napps; k++) {
        const struct pin_app_info *a = &apps[k];
        if (!is_saver(a)) continue;
        int i = ns++, in = rotation_index(rotations, a->id) >= 0;
        int audio = rotation_index(rotations + 1, a->id) >= 0;
        float tx = px + i % cols * (tw + gx), ty = y + i / cols * rh;
        int f = card_open(1611 + i, tx, ty, tw, a->id, a->title, 0, 0, 0, 0);
        const char *sub = !strcmp(bg_shader, a->id) ? "Dashboard background" : in && audio ? "Both rotations" : in ? "In screen saver rotation" : audio ? "In audio rotation" :
                          is_music_viz(k) ? "Audio reactive" : a->creator_name;
        card_info(tx, ty + th, tw, a->title, sub, 0, 0, 0, 0);
        card_close();
        if (f == 2) {
            snprintf(sto_id, sizeof sto_id, "%s", a->id);
            snprintf(sto_title, sizeof sto_title, "%s", a->title);
            open_dlg(DLG_SAVER);
        }
    }
    if (!ns) ugfx_text_wrap(UI_FONT_META, px, y, MUTED, "Find shaders in the Store under Apps.", pw, 2);
}

#include "ui_platform.inc"         // Settings > <the platform>: the host's own settings (PPS1)

// Settings > Network: one network UI, the mini-dash's (the OS owns Wi-Fi:
// networks, passwords, country). Here only what the link is, read-only, on a
// panel that opens the mini-dash at its Wi-Fi page; Back there comes back to
// this panel (we are paused meanwhile, and the focus stays put).
int (*ui_open_net_settings)(void);
int (*ui_net_link)(ui_net_link_t *out);
#define NET_PANEL_ID 633
static void wifi_bars(float x, float y, float s, int rssi, ucol on)
{
    int lit = !rssi ? 4 : rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -78 ? 2 : 1;
    float bw = s / 6, gap = (s - 4 * bw) / 3;
    for (int i = 0; i < 4; i++) {
        float h = s * (i + 1) / 4;
        ugfx_rrect(x + i * (bw + gap), y + s - h, bw, h, bw / 2, i < lit ? on : ucol_a(on, 0.25f));
    }
}
// Full-screen network picker for pad-only hosts. The host supplies the
// radio and key grid. The dashboard owns colours, type and logical pixels.
static void panel_begin(const char *title, const char *status, int keyboard)
{
    layout_size();
    ugfx_clear_color(TK_VOID);
    ugfx_begin();
    draw_background();
    ugfx_rect(0, 0, W, H, ucol_a(TK_VOID, 0.74f));
    float x = SX + 4;
    if (keyboard) ugfx_icon(UI_ICON_KEYBOARD, x, 32, 40, TK_RASPBERRY_LIGHT);
    else wifi_bars(x, 32, 40, -45, TK_RASPBERRY_LIGHT);
    ugfx_text_fit(UI_FONT_TITLE_2, x + 60, vc(UI_FONT_TITLE_2, 16, 72), INK, title, W - 2*x - 360);
    text_r(UI_FONT_META_BOLD, W-x, vc(UI_FONT_META_BOLD, 16, 72), MUTED, status);
}
int (*ui_osk_frame)(long ms, unsigned held);
void ui_wifi_begin(const char *title, const char *status) { panel_begin(title, status, 0); }
void ui_keyboard_begin(const char *title, const char *status) { panel_begin(title, status, 1); }
void ui_keyboard_end(void) { ui_wifi_end(UI_WIFI_KEYS); }
void ui_wifi_list(const ui_wifi_entry *rows, int count, int selected, const char *note)
{
    float x = SX + 6, width = W - 2*x;
    int visible = (int)((HINT_Y - 96) / 86);
    if (visible < 1) visible = 1;
    int first = (int)clampf(selected - visible/2, 0, count > visible ? count-visible : 0);
    if (note && *note) {
        text_c(UI_FONT_BODY_BOLD, W/2, vc(UI_FONT_BODY_BOLD, 96, HINT_Y-96), INK, note);
        return;
    }
    for (int i = first; i < count && i < first + visible; i++) {
        float y = 96 + (i-first)*86, h = 72;
        int active = i == selected;
        ucol fg = active ? LIT_INK : INK;
        ugfx_surface(x, y, width, h, TK_RADIUS_MD, active ? USURF_LIT : USURF_PANEL, TK_CARBON);
        if (active) ugfx_rrect_line(x-4, y-4, width+8, h+8, TK_RADIUS_MD+4, 3, TK_RASPBERRY_LIGHT);
        if (rows[i].rssi) wifi_bars(x+24, y+20, 32, rows[i].rssi, fg);
        else ugfx_icon(rows[i].icon, x+24, y+20, 32, fg);
        ugfx_text_fit(UI_FONT_BODY_BOLD, x+80, vc(UI_FONT_BODY_BOLD,y,h), fg, rows[i].name, width-390);
        text_r(UI_FONT_META_BOLD, x+width-26, vc(UI_FONT_META_BOLD,y,h), active ? fg : MUTED, rows[i].detail);
    }
}
void ui_keyboard_preview(const char *preview, const char *note)
{
    float x = SX+4, w = W-2*x;
    ugfx_surface(x, 92, w, 58, TK_RADIUS_MD, USURF_PANEL, TK_CARBON);
    ugfx_text_fit(UI_FONT_BODY_BOLD, x+22, vc(UI_FONT_BODY_BOLD,92,58), INK, preview, w-320);
    text_r(UI_FONT_META_BOLD, x+w-22, vc(UI_FONT_META_BOLD,92,58), TK_RASPBERRY_LIGHT, note);
}
void ui_keyboard_key(int row, int unit, int span, const char *label, int focused)
{
    float col = (W-2*SX)/24, rh = fminf(88, (HINT_Y-162)/5);
    float x = SX+unit*col+4, y = 162+row*rh+4, w = span*col-8, h = rh-8;
    ugfx_surface(x,y,w,h,12,focused ? USURF_LIT : USURF_PANEL,TK_CARBON);
    if (focused) ugfx_rrect_line(x-3,y-3,w+6,h+6,15,3,TK_RASPBERRY_LIGHT);
    int font = ugfx_text_w(UI_FONT_BODY_BOLD,label) > w-8 ? UI_FONT_META_BOLD : UI_FONT_BODY_BOLD;
    text_c(font,x+w/2,vc(font,y,h),focused ? LIT_INK : INK,label);
}
void ui_wifi_end(int mode)
{
    hint_t list[] = {{"R","Rescan"},{"Enter","Select"},{"Esc","Back"}};
    hint_t keyboard[] = {{"R","Shift"},{"I","Space"},{"Enter","Type"},{"Esc","Delete"}};
    hint_t confirm[] = {{"Enter","Select"},{"Esc","Back"}};
    int prev = hint_pad;
    if (mode == UI_WIFI_KEYS) hint_pad = 1;
    if (mode == UI_WIFI_KEYS) {
        ugfx_text(UI_FONT_META_BOLD,SX,vc(UI_FONT_META_BOLD,HINT_Y,TK_HINTBAR_H),MUTED,"Select  Cancel");
        draw_hints(keyboard,4);
    } else if (mode == UI_WIFI_LIST) draw_hints(list,3);
    else if (mode == UI_WIFI_CONFIRM) draw_hints(confirm,2);
    hint_pad = prev;
    ugfx_end();
}

#include "ui_wifi.inc"

static float net_panel(float x, float y, float w)
{
    struct pin_shell_net_info nt;
    pin_shell_net(&nt);
    ui_net_link_t ln;
    int have = ui_net_link && ui_net_link(&ln) == 0;
    int on = nt.state == PIN_NET_ONLINE, wifi = have && ln.wifi;
    char sub[160], meta[64];
    const char *title;
    if (on) {
        title = "Connected";
        if (wifi) {
            const char *band = ln.channel >= 1 && ln.channel <= 14 ? " \xC2\xB7 2.4 GHz" : ln.channel >= 32 ? " \xC2\xB7 5 GHz" : "";
            const char *sig = !ln.rssi_dbm ? "" : ln.rssi_dbm >= -55 ? " \xC2\xB7 Strong signal" : ln.rssi_dbm >= -67 ? " \xC2\xB7 Good signal" :
                              ln.rssi_dbm >= -78 ? " \xC2\xB7 Weak signal" : " \xC2\xB7 Very weak signal";
            snprintf(sub, sizeof sub, "Wi-Fi \xC2\xB7 %s%s%s", ln.ssid[0] ? ln.ssid : "network", band, sig);
        } else snprintf(sub, sizeof sub, "Wired network");
        snprintf(meta, sizeof meta, "IP address %s", nt.ip[0] ? nt.ip : "not yet");
    } else {
        title = nt.state == PIN_NET_CONNECTING ? "Connecting\xE2\x80\xA6" : "Not connected";
        if (nt.state == PIN_NET_CONNECTING && wifi && ln.ssid[0]) snprintf(sub, sizeof sub, "Wi-Fi \xC2\xB7 %s", ln.ssid);
        else snprintf(sub, sizeof sub, "%s", wifi ? "Choose a Wi-Fi network" : "Plug in a network cable, or join a Wi-Fi network");
        meta[0] = 0;
    }
    ucol ic = on ? TK_SUCCESS : nt.state == PIN_NET_CONNECTING ? TK_WARNING : MUTED;
    float h = 32 + 48 + 4 + 32 + 4 + 28 + 32;
    int f = ui_open_net_settings ? focusable(NET_PANEL_ID, x, y, w, h, TK_RADIUS_LG, 1) : 0;
    ugfx_surface(x, y, w, h, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
    float bx = x + 32, by = y + (h - 96) / 2;
    if (wifi && on) {
        ugfx_rrect(bx, by, 96, 96, TK_RADIUS_LG, ucol_a(ic, 0.16f));
        wifi_bars(bx + 24, by + 24, 48, ln.rssi_dbm, ic);
    } else icon_box(bx, by, 96, TK_RADIUS_LG, ucol_a(ic, 0.16f), on ? UI_ICON_WIRED : UI_ICON_OFFLINE, 48, ic);
    // the way in: "Network settings" and a chevron, right
    float tx = bx + 96 + 32, tw = x + w - 32 - tx;
    if (ui_open_net_settings) {
        const char *go = wifi && w < 800 ? "Wi-Fi" : "Network settings";
        float rx = x + w - 32, gw = ugfx_text_w(UI_FONT_BODY, go);
        ugfx_icon(UI_ICON_CHEVRON, rx - 24, y + (h - 24) / 2, 24, f ? TK_RASPBERRY_LIGHT : MUTED);
        ugfx_text(UI_FONT_BODY, rx - 24 - 12 - gw, vc(UI_FONT_BODY, y, h), f ? INK : MUTED, go);
        tw -= 24 + 12 + gw + 32;
    }
    ugfx_text_fit(UI_FONT_TITLE_2, tx, y + 32, INK, title, tw);
    ugfx_text_fit(UI_FONT_BODY, tx, y + 32 + 48 + 4, MUTED, sub, tw);
    if (meta[0]) ugfx_text_fit(UI_FONT_META, tx, y + 32 + 48 + 4 + 32 + 4, MUTED, meta, tw);
    if (ui_open_net_settings) fx_end();
    if (f == 2 && ui_open_net_settings && ui_open_net_settings() < 0)
        toast(TO_WARN, UI_ICON_ALERT, "Could not open network settings", "Please try again.");
    return y + h;
}

static void draw_settings(void)
{
    static const char *secs[SET_N] = { "Storage", "Account", "Stores", "Network", "Engines", "System", "Theme", "Shaders", "Platform" };
    secs[SET_PERF] = ui_pset_title();     // the host names its own section ("Raspberry Pi 400")
    static const int ord[SET_N] = { SET_CARD, SET_ACCOUNT, SET_THEME, SET_SAVER, SET_STORES, SET_NETWORK, SET_ENGINES, SET_SYSTEM, SET_PERF };
    float nx = SX, ny = H < 760 ? 136 : 160;
    float nav_w = W < 1400 ? 244 : 380;
    int row_count = (int)((HINT_Y - ny + 6) / 78);
    if (row_count < 1) row_count = 1;
    if (row_count > SET_N) row_count = SET_N;
    int first = 0;
    for (int k = 0; k < SET_N; k++)
        if (ord[k] == (focus >= 600 && focus < 600 + SET_N ? focus - 600 : set_section))
            first = (int)clampf(k - row_count / 2, 0, SET_N - row_count);
    // the categories on a glass card (the theme's glass, as the other cards), in the
    // primary text colour: bare grey text was hard to read over a bright background
    ugfx_surface(nx - 12, ny - 12, nav_w + 24, row_count * (72 + 6) - 6 + 24, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
    clip_push(0, (int)ny - 12, (int)(nx + nav_w + 24), row_count * 78 + 18);
    for (int k = 0; k < SET_N; k++) {
        int i = ord[k];
        float ry = ny + (k - first) * (72 + 6);
        int f = focusable(600 + i, nx, ry, nav_w, 72, TK_RADIUS_MD, 1);
        if (f) set_section = i;
        if (set_section == i) {          // the open one: the lit pill and an accent bar at its start
            ugfx_surface(nx, ry, nav_w, 72, TK_RADIUS_MD, USURF_LIT, 0);
            ugfx_rrect(nx + 10, ry + 20, 5, 72 - 40, 2.5f, th_light ? LIT_INK : TK_RASPBERRY_LIGHT);
        }
        ugfx_text(UI_FONT_LABEL, nx + 28, vc(UI_FONT_LABEL, ry, 72), set_section == i ? LIT_INK : INK, secs[i]);
        fx_end();
    }

    clip_pop();
    float px = nx + nav_w + 48, pw = (float)W - SX - px, y = ny, rg = 14;
    char a[48], b[128], c[64];
    float *ss = &scr_scroll[SCR_SETTINGS], *sst = &scr_scroll_t[SCR_SETTINGS];
    if (set_section != SET_THEME && set_section != SET_SAVER && set_section != SET_SYSTEM && set_section != SET_PERF) *sst = 0;   // the long ones scroll (Storage's list scrolls itself)
    if (set_section == SET_THEME || set_section == SET_SAVER || set_section == SET_PERF) {
        y -= *ss;
        // the platform's section: rows of live text; clipped between the top bar and the hints
        // so a value never reads beside the tab pill or through the key hints
        if (set_section == SET_PERF || H < 800) clip_push(0, (int)CONTENT_TOP, W, (int)HINT_Y - (int)CONTENT_TOP);
        else clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
        if (set_section == SET_THEME) theme_section(px, y, pw, rg);
        else if (set_section == SET_PERF) platform_section(px, y, pw, rg);
        else saver_section(px, y, pw, rg);
        const item_t *fi = find_item(it, nit, focus);
        if (dlg == DLG_NONE && fi && fi->x >= px - 20) keep_visible(sst, fi->y + *ss, fi->y + fi->h + *ss, CONTENT_TOP, HINT_Y);
        clip_pop();
    } else if (set_section == SET_CARD) {
        int cs = card_state();
        if (cs == PIN_CARD_READY || cs == PIN_CARD_NEWER || cs == PIN_CARD_BUSY) {
            snprintf(b, sizeof b, "%s%s \xC2\xB7 %d game%s%s", fs_text(sinfo.fs), cs == PIN_CARD_BUSY ? "" : " \xC2\xB7 Set up for pinstant",
                     ngames, ngames == 1 ? "" : "s", sinfo.read_only ? " \xC2\xB7 read-only" : "");
            float h = 32 + 48 + 4 + 32 + 14 + 22 + 10 + 26 + 32;
            ugfx_surface(px, y, pw, h, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
            icon_box(px + 32, y + 32, 96, TK_RADIUS_LG, ucol_a(TK_SUCCESS, 0.16f), UI_ICON_CARD, 48, TK_SUCCESS);
            float tx = px + 32 + 96 + 32, tw = pw - (tx - px) - 32, ty = y + 32;
            ugfx_text_fit(UI_FONT_TITLE_2, tx, ty, INK, card_name(), tw);
            ugfx_text_fit(UI_FONT_BODY, tx, ty + 48 + 4, MUTED, cs == PIN_CARD_BUSY && sinfo.busy_text[0] ? sinfo.busy_text : b, tw);
            int pm = sinfo.size_bytes ? (int)((sinfo.size_bytes - sinfo.free_bytes) * 1000 / sinfo.size_bytes) : 0;
            if (cs == PIN_CARD_BUSY && pin_shell_job_progress() >= 0) pm = pin_shell_job_progress();
            float by = ty + 48 + 4 + 32 + 14;
            bar(tx, by, tw, 22, pm, cs == PIN_CARD_BUSY ? BAR_BRAND : BAR_SYNC);
            ugfx_tnum(1);
            fmt_size(a, sizeof a, sinfo.size_bytes - sinfo.free_bytes);
            snprintf(c, sizeof c, "%s used", a);
            ugfx_text(UI_FONT_META, tx, by + 22 + 10, MUTED, c);
            fmt_size(a, sizeof a, sinfo.free_bytes);
            fmt_size(c, sizeof c, sinfo.size_bytes);
            snprintf(b, sizeof b, "%s free of %s", a, c);
            text_r(UI_FONT_META, tx + tw, by + 22 + 10, MUTED, b);
            ugfx_tnum(0);
            y += h + rg;
        } else {
            int icon = cs == PIN_CARD_NONE ? UI_ICON_CARD_MISSING : UI_ICON_ALERT;
            ucol ic = cs == PIN_CARD_NONE ? MUTED : cs == PIN_CARD_ERROR ? TK_ERROR : TK_WARNING;
            const char *t = cs == PIN_CARD_FOREIGN ? "Not set up for games: it has other files on it" :
                            cs == PIN_CARD_UNREADABLE ? "Can\xE2\x80\x99t be read: no FAT32 or exFAT volume" : 0;
            if (cs == PIN_CARD_NONE) snprintf(b, sizeof b, "Insert a game card. FAT32 or exFAT, it stays readable on a PC.");
            else if (cs == PIN_CARD_ERROR) snprintf(b, sizeof b, "%s", sinfo.error[0] ? sinfo.error : "Take it out and put it back in.");
            else { fmt_size(a, sizeof a, sinfo.size_bytes); snprintf(b, sizeof b, "%s%s%s \xC2\xB7 %s", sinfo.size_bytes ? a : "", sinfo.fs ? " \xC2\xB7 " : "", fs_text(sinfo.fs), t); }
            y = summary(px, y, pw, icon, ic, cs == PIN_CARD_NONE ? "No game card" : cs == PIN_CARD_ERROR ? "Game card problem" : card_name(), b) + rg;
        }
        storage_list(px, y, pw);
    } else if (set_section == SET_ACCOUNT && !has_service(PIN_DASH_ACCOUNT)) {
        y = summary(px, y, pw, UI_ICON_USER, MUTED, "Local play", "This dashboard uses a local game library.") + rg;
    } else if (set_section == SET_ACCOUNT) {
        struct pin_account ac;
        pin_shell_account(&ac);
        int in = ac.state == PIN_ACCT_SIGNED_IN;
        int as = 0;                      // the account calls work on the default store
        char who[160];
        snprintf(who, sizeof who, "%s%s%s", in ? "Your library and cloud saves are linked to this account" :
                 "Sign in on your phone or computer with a short code. No passwords to type here",
                 nstores > 1 && as >= 0 && as < nstores ? " \xC2\xB7 " : ".", nstores > 1 && as >= 0 && as < nstores ? stores[as].name : "");
        y = summary(px, y, pw, UI_ICON_USER, in ? TK_SUCCESS : MUTED, in ? ac.user_name : "Not signed in", who) + rg;
        if (in) {
            if (row(630, px, y, pw, 88, UI_ICON_POWER, INK, "Sign out", INK, "Games on your game card keep working offline", 0) == 2) open_dlg(DLG_SIGNOUT);
        } else if (row(631, px, y, pw, 88, UI_ICON_USER_PLUS, INK, "Sign in", INK, "Get games from the store and sync your saves", 0) == 2)
            push_page(PG_SIGNIN, 0);
        y += 88 + rg;
        if (ui_cloud && ui_cloud->set_auto) {
            if (toggle_row(632, px, y, pw, 88, "Send suspended games to the cloud",
                           cloud_auto ? "Continue them on your other consoles. Uses your network in the background" :
                                        "Off \xC2\xB7 suspended games stay on this game card", &cloud_auto)) {
                prefs_save();
                toast(TO_INFO, UI_ICON_CLOUD, cloud_auto ? "Cloud suspends on" : "Cloud suspends off",
                      cloud_auto ? "New suspends go to the cloud" : "New suspends stay on this game card");
            }
            y += 88 + rg;
        }
    } else if (set_section == SET_STORES && !has_service(PIN_DASH_BROWSE)) {
        y = summary(px, y, pw, UI_ICON_GLOBE, TK_RASPBERRY_LIGHT, "Store unavailable",
                    host.delivery ? host.delivery : "Use installed games from Home.") + rg;
    } else if (set_section == SET_STORES) {
        snprintf(b, sizeof b, "%d of %d on \xC2\xB7 the Store shows games from every store that\xE2\x80\x99s on", nstores_on, nstores);
        y = summary(px, y, pw, UI_ICON_GLOBE, TK_RASPBERRY_LIGHT, "Stores", b) + rg;
        // one list: every store and bridge, the bridges the store offers, then "Add a store"
        test_bridge_art = 0;
        if (has_service(PIN_DASH_INSTALL) && store_ready()) stores_offer_scan(); else nstores_offer = 0;
        static uint32_t sig;
        uint32_t s2 = (uint32_t)nstores * 31u + (uint32_t)nstores_on + (uint32_t)nstores_offer * 977u;
        int rows = nstores + nstores_offer + 1;
        if (s2 != sig || !stores_list.inited) { sig = s2; if (stores_list.inited && stores_list.count != rows) ulist_reset(&stores_list); }
        stores_list.id0 = STORES_LIST_ID;
        stores_list.count = rows;
        stores_list.get = stores_list_get;
        int ch = ulist(&stores_list, px, y, pw, fminf(HINT_Y - 12 - y, stores_list.count * 80 + 2 * ULIST_PAD), frame_pressed, 0);
        if (ch >= 0 && ch < nstores) { dlg_store = ch; rename_on = 0; open_dlg(DLG_STORE); }
        else if (ch >= nstores && ch < nstores + nstores_offer) push_page(PG_STORE_GAME, sbr[stores_offer[ch - nstores]].id);
        else if (ch == rows - 1) {
            add_url[0] = 0;
            probing = adding = 0;
            open_dlg(DLG_ADD_STORE);
        }
    } else if (set_section == SET_NETWORK && !has_service(PIN_DASH_NETWORK)) {
        y = summary(px, y, pw, UI_ICON_OFFLINE, MUTED, "Offline", "No network service is available.") + rg;
    } else if (set_section == SET_NETWORK) {
        y = net_panel(px, y, pw) + rg;
        struct pin_shell_net_info nt;
        pin_shell_net(&nt);
        if (has_service(PIN_DASH_BROWSE)) {
            row(0, px, y, pw, 72, -1, 0, "Store server", INK, 0, nt.server[0] ? nt.server : "Not set"); y += 72 + rg;
            row(0, px, y, pw, 72, -1, 0, "Store", INK, 0, nt.server_ok ? "Reachable" : "Not reachable");
        }
    } else if (set_section == SET_ENGINES) {
        snprintf(b, sizeof b, nfmts ? "%d format%s \xC2\xB7 engines run games made for other systems" :
                              "Engines run games made for other systems, like NES", nfmts, nfmts == 1 ? "" : "s");
        y = summary(px, y, pw, UI_ICON_GAMEPAD, nfmts ? TK_SUCCESS : MUTED, nfmts ? "Engines" : "No engines installed", b) + rg;
        for (int i = 0; i < nfmts; i++) {
            struct pin_format_info *f = &fmts[i];
            char list[160] = "", one[80];
            for (int e = 0; e < f->n_engines; e++) {
                snprintf(one, sizeof one, "%s%s %s", e ? " \xC2\xB7 " : "", f->engines[e].name, f->engines[e].version_name);
                strncat(list, one, sizeof list - strlen(list) - 1);
            }
            const char *vals[PIN_SHELL_MAX_ENGINES];
            for (int e = 0; e < f->n_engines; e++) vals[e] = f->engines[e].name;
            int d = f->default_engine;
            if (focus == 640 + i && key_info && dlg == DLG_NONE && d >= 0 && d < f->n_engines && open_details(f->engines[d].id)) return;   // I: the engine's page
            if (choice_row(640 + i, px, y, pw, 88, f->name, list, vals, f->n_engines, &d) && d != f->default_engine) {
                pin_shell_format_set_default(f->format, f->engines[d].id);
                games_gen_seen = 0xFFFFFFFFu;
                snprintf(c, sizeof c, "%s games now run on %s", f->name, f->engines[d].name);
                toast(TO_OK, UI_ICON_CHECK, "Default engine changed", c);
            }
            y += 88 + rg;
            if (y + 88 > HINT_Y) break;
        }
        if (y + 88 <= HINT_Y && row(659, px, y, pw, 88, UI_ICON_SEARCH, INK, "Find engines in the store", INK,
                                     pin_shell_store_state() == PIN_STORE_READY ? "Store \xC2\xB7 Engines" : "The store is offline", 0) == 2 &&
            pin_shell_store_state() == PIN_STORE_READY) {
            snprintf(store_cat, sizeof store_cat, "Engines");
            search_q[0] = 0;
            store_creator[0] = 0;
            store_inited = 1;
            store_apply_filter();
            go_screen(SCR_STORE);
        }
    } else {
        y -= *ss;
        clip_push(0, CLIP_TOP, W, (int)HINT_Y - CLIP_TOP);
        float h = 32 + 96 + 32;
        ugfx_surface(px, y, pw, h, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
        ugfx_logo(UI_LOGO_ICON_96, px + 32, y + 32, 1);
        float tx = px + 32 + 96 + 32;
        ugfx_text(UI_FONT_WORDMARK, tx, y + 32 - 4, INK, "pinstant");
        static char built[24];
        if (!built[0]) {                                       // __DATE__ is "Dec  5 2026"
            static const char *d = __DATE__;
            snprintf(built, sizeof built, "%d %.3s %s", atoi(d + 4), d, d + 7);
        }
        devb_load();
        if (devb.os_name[0])                                   // the kernel's semver name ("7.0.0", "7.0.0-dev.20261212+948f949")
            snprintf(b, sizeof b, "Your games. Now. \xC2\xB7 OS %s%s", devb.os_name,
                     devb.os_dev && devb.keep ? " \xC2\xB7 updates held" : "");
        else
            snprintf(b, sizeof b, "Your games. Now. \xC2\xB7 built %s%s", built,
                     !devb.os_dev ? "" : devb.keep ? " \xC2\xB7 dev build, updates held" : " \xC2\xB7 dev build");
        ugfx_text_fit(UI_FONT_BODY, tx, y + 32 + 58, MUTED, b, pw - (tx - px) - 32);
        y += h + rg;
        if (has_service(PIN_DASH_ACCOUNT) && ui_cloud && ui_cloud->name && ui_cloud->set_name) {
            if (!(text_active && txt_buf == cname_buf) && was_id != 1464) {   // (not while typing, nor before text_row sees the end)
                const char *nm = ui_cloud->name();
                snprintf(cname_buf, sizeof cname_buf, "%s", nm && nm[0] ? nm : "Pinstant console");
            }
            if (text_row(1464, px, y, pw, 88, "Console name", "Your other consoles show it when you choose between suspends", cname_buf, (int)sizeof cname_buf)) {
                if (ui_cloud->set_name(cname_buf) == 0) toast(TO_OK, UI_ICON_CHECK, "Console name changed", cname_buf);
                else { snd(PIN_SHELL_SOUND_ERROR); toast(TO_WARN, UI_ICON_ALERT, "The name wasn\xE2\x80\x99t kept", "It\xE2\x80\x99s stored on the game card. Is one in?"); }
            }
            y += 88 + rg;
        }
        {
            struct pin_shell_version v;
            char cur[64] = "";
            int nv = pin_shell_version_count(), latest = pin_shell_version_follow_latest();
            for (int i = 0; i < nv; i++)
                if (pin_shell_version_get(i, &v) == 0 && v.running) {
                    if (v.number > 0) snprintf(cur, sizeof cur, "Version %ld", v.number);
                    else snprintf(cur, sizeof cur, "%s", v.version);
                }
            if (devb.shell_name[0]) snprintf(cur, sizeof cur, "%s", devb.shell_name);   // semver, "-dev..." for a developer build
            char pin_[40] = "";
            for (int i = 0; i < nv; i++)
                if (pin_shell_version_get(i, &v) == 0 && v.pinned) {
                    if (v.number > 0) snprintf(pin_, sizeof pin_, "version %ld", v.number);
                    else snprintf(pin_, sizeof pin_, "%s", v.version);
                }
            snprintf(b, sizeof b, latest ? "Always the latest" : pin_[0] ? "Pinned to %s" : "Chosen by hand", pin_);
            if (devb.shell_dev) { size_t l = strlen(b); snprintf(b + l, sizeof b - l, devb.keep ? " \xC2\xB7 updates held" : ""); }
#ifdef PIN_SHELL_HAS_DASHBOARDS
            int nd = has_service(PIN_DASH_VERSIONS) ? pin_shell_dashboard_count() : 0;
            for (int i = 0; i < nd; i++) {
                struct pin_dashboard_info d;
                if (pin_shell_dashboard_get(i, &d) || d.running) continue;
                char label[128];
                snprintf(label, sizeof label, "Use %s", d.title);
                if (row(18300+i, px, y, pw, 88, UI_ICON_HOME, INK, label, INK,
                        "Switch dashboard and keep your games and settings", NULL) == 2) ask_dashboard(&d);
                y += 88 + rg;
            }
#endif
            if (has_service(PIN_DASH_VERSIONS)) {
                if (row(1460, px, y, pw, 88, UI_ICON_REFRESH, INK, "Dashboard version", INK, b, cur[0] ? cur : 0) == 2) open_dlg(DLG_VERSIONS);
                y += 88 + rg;
            } else if (host.delivery) {
                row(0, px, y, pw, 88, UI_ICON_REFRESH, INK, "Updates", INK, host.delivery, NULL);
                y += 88 + rg;
            }
            if (has_service(PIN_DASH_PAIRING)) {
                struct pin_remote_info ri;
                pin_shell_remote(&ri);
                snprintf(b, sizeof b, ri.enabled ? "On \xC2\xB7 %d PC%s paired \xC2\xB7 the store shows dev builds" :
                                                   "Off \xC2\xB7 for developing on this console: paired PCs, dev builds", ri.n_paired, ri.n_paired == 1 ? "" : "s");
                if (row(1461, px, y, pw, 88, UI_ICON_CODE, ri.enabled ? TK_WARNING : INK, "Developer mode", INK, b, ri.enabled ? "On" : "Off") == 2) open_dlg(DLG_REMOTE);
                y += 88 + rg;
            }
            if (has_service(PIN_DASH_AUTO_UPDATE)) {
                int enabled = auto_games_on;
                if (toggle_row(1465, px, y, pw, 88, "Auto update games",
                        auto_games_save_error ? "Could not save this setting. Try again." :
                        "Updates when the dashboard is idle. Pauses when you play.", &enabled))
                    (void)auto_games_set(enabled);
                y += 88 + rg;
            }
            if (ui_stay_set) {                     // a kernel that can (OS 7): the shell set this hook
                int on = keep_live;
                if (toggle_row(1468, px, y, pw, 88, "Keep games running in the background",
                        on ? "A game plays on in its card while you use the dashboard"
                           : "Off: a game pauses when you go to the dashboard, as before", &on)) {
                    if (ui_stay_set(on) == 0) { keep_live = on; prefs_save(); }
                    else toast(TO_WARN, UI_ICON_ALERT, "Couldn\xE2\x80\x99t change it", "This console\xE2\x80\x99s system doesn\xE2\x80\x99t offer it");
                }
                y += 88 + rg;
            }
            if (has_service(PIN_DASH_UI_SOUND)) {
                if (toggle_row(1462, px, y, pw, 88, "Sounds", "Quiet clicks when you move, select and go back", &snd_on)) {
                    prefs_save();
                    snd(PIN_SHELL_SOUND_SELECT);
                }
                y += 88 + rg;
                if (snd_on) {
                    if (slider_row(1463, px, y, pw, 88, "Sound volume", &snd_vol, 10, 100, 10)) prefs_save();   // (the move sound plays at the new level)
                    y += 88 + rg;
                }
            }
            y += 10;
        }
        if (row(1466, px, y, pw, 88, UI_ICON_INFO, INK, "Licences and source code", INK,
                "What the console software is made of, and where its source is", 0) == 2) {
            push_page(PG_LICENCE, "");
            pages[npages - 1].shot = LIC_SYSTEM;
        }
        y += 88 + rg;
        const item_t *fi = find_item(it, nit, focus);           // keep the focused row on screen
        if (dlg == DLG_NONE && fi && fi->x >= px - 20) keep_visible(sst, fi->y + *ss, fi->y + fi->h + *ss, CONTENT_TOP, HINT_Y);
        clip_pop();
    }
}

static void go_engines_settings(void)
{
    go_screen(SCR_SETTINGS);
    set_section = SET_ENGINES;
    focus = 600 + SET_ENGINES;
}

// ------------------------------------------------------------------ game detail
static struct pin_store_detail sdet;
static int sdet_state;                   // 0 ready 1 loading -1 error

// "About this game" key/value rows (spec Details: 21px, slate rule).
static float kv_row(float x, float y, float w, const char *k, const char *v, ucol vcol)
{
    ugfx_text(UI_FONT_META, x, y + 9, MUTED, k);
    float kw = ugfx_text_w(UI_FONT_META, k) + TK_SPACE_2;
    float vw = fminf(ugfx_text_w(UI_FONT_META_BOLD, v), w - kw);
    ugfx_text_fit(UI_FONT_META_BOLD, x + w - vw, y + 9, vcol, v, w - kw);
    ugfx_rect(x, y + 9 + 26 + 9, w, 1, TK_SLATE);
    return y + 45;
}

static void draw_links(float x, float y, const struct pin_link *l, int n, float w)
{
    for (int i = 0; i < n; i++) {
        ugfx_icon(UI_ICON_LINK, x, y + i * 34 + 2, 24, MUTED);
        char b[160];
        snprintf(b, sizeof b, "%s: %s", l[i].type, l[i].url);
        ugfx_text_fit(UI_FONT_META, x + 34, y + i * 34, MUTED, b, w - 34);
    }
}

// ---- Licence & links. A link opens as a QR code of its address (there is no
// browser yet): dark modules on white whatever the theme, the address in text
// beneath for typing. The facts come from the package's manifest (installed),
// the store's entry, or the list below for the console software itself.
static char qr_url[260], qr_label[64];
static void open_qr(const char *label, const char *url)
{
    snprintf(qr_label, sizeof qr_label, "%s", label && label[0] ? label : "Link");
    snprintf(qr_url, sizeof qr_url, "%s", url);
    open_dlg(DLG_QR);
}
// An address in lines of at most w (it has no spaces to wrap at): returns the lines; draws with draw.
static int url_lines(int draw, int font, float x, float y, ucol c, const char *u, float w, int max)
{
    int n = 0;
    while (*u && n < max) {
        char ln[260];
        int k = 0;
        while (u[k]) {
            int nx = k + 1;
            while ((u[nx] & 0xC0) == 0x80) nx++;
            memcpy(ln, u, (size_t)nx);
            ln[nx] = 0;
            if (k && ugfx_text_w(font, ln) > w) break;
            k = nx;
        }
        memcpy(ln, u, (size_t)k);
        ln[k] = 0;
        if (draw) ugfx_text(font, x, y + n * ugfx_line(font), c, ln);
        u += k;
        n++;
    }
    return n;
}

#ifdef PIN_SHELL_HAS_LICENCE
static struct pin_licence lic_c;         // the entry on show
static char lic_c_id[65];
static int lic_c_src = -1, lic_c_state;
static uint32_t lic_c_gen;
static const struct pin_licence *system_licence(void)
{
    static struct pin_licence L;
    static const char *const part[][3] = {       // name, licence, who (the source release's table)
        { "Pinstant OS (kernel)", "GPL-2.0-only", "" },
        { "Pinstant dashboard", "GPL-2.0-or-later", "" },
        { "Pinstant SDK and runtime libraries", "MIT", "" },
        { "Plus Jakarta Sans", "OFL-1.1", "The Plus Jakarta Sans Project Authors" },
        { "Open Sans (boot text)", "Apache-2.0", "Steve Matteson" },
        { "QR Code generator library", "MIT", "Project Nayuki" },
        { "FatFs", "BSD-1-Clause", "ChaN" },
        { "lwIP", "BSD-3-Clause", "Swedish Institute of Computer Science" },
        { "mbedTLS", "Apache-2.0 OR GPL-2.0-or-later", "The Mbed TLS Contributors" },
        { "zstd", "BSD-3-Clause OR GPL-2.0", "Meta Platforms" },
        { "stb_image, stb_vorbis", "MIT", "Sean Barrett" },
        { "minimp3", "CC0-1.0", "" },
        { "dr_flac", "Unlicense OR MIT-0", "David Reid" },
        { "FAAD2", "GPL-2.0-or-later", "Code from FAAD2 is copyright (c) Nero AG, www.nero.com" },
        { "Opus", "BSD-3-Clause", "Xiph.Org Foundation and contributors" },
        { "Mesa (V3D headers and shader code)", "MIT", "" },
        { "Parts written from Linux and U-Boot drivers", "GPL-2.0", "" },
        { "Lua (store bridge scripts)", "MIT", "Lua.org, PUC-Rio" },
        { "Mozilla root certificates", "MPL-2.0", "" },
        { "Quake", "GPL-2.0-or-later", "id Software" },
        { "Raspberry Pi boot firmware", "Broadcom binary licence", "" },
    };
    if (!L.n_parts) {
        snprintf(L.license, sizeof L.license, "GPL-2.0-only");
        snprintf(L.note, sizeof L.note, "The console software (Pinstant OS and this dashboard) is free software under the GNU General Public "
                 "License, version 2. It comes with no warranty. The source of this release, and of the parts listed here, is at the address below.");
        snprintf(L.links[0].type, sizeof L.links[0].type, "source");
        snprintf(L.links[0].label, sizeof L.links[0].label, "Source code");
        snprintf(L.links[0].url, sizeof L.links[0].url, "https://pinstant.ezmuze.co.uk/files/source/SOURCE.md");
        snprintf(L.links[1].type, sizeof L.links[1].type, "website");
        snprintf(L.links[1].label, sizeof L.links[1].label, "Pinstant store");
        snprintf(L.links[1].url, sizeof L.links[1].url, "https://pinstant.ezmuze.co.uk");
        L.n_links = 2;
        for (unsigned i = 0; i < sizeof part / sizeof part[0] && L.n_parts < PIN_LICENCE_MAX_PARTS; i++) {
            struct pin_licence_part *P = &L.parts[L.n_parts++];
            snprintf(P->name, sizeof P->name, "%s", part[i][0]);
            snprintf(P->license, sizeof P->license, "%s", part[i][1]);
            snprintf(P->copyright, sizeof P->copyright, "%s", part[i][2]);
        }
        L.parts_total = L.n_parts;
    }
    return &L;
}
// The licence facts of `id` from `src`: 0 ready (*out), 1 loading, -1 none.
static int lic_get(int src, const char *id, const struct pin_licence **out)
{
    *out = &lic_c;
    if (src == LIC_SYSTEM) { *out = system_licence(); return 0; }
    if (src == LIC_STORE) {
        static struct pin_store_detail d;
        int st = pin_shell_store_detail(id, &d);
        if (st == 0) st = pin_shell_store_licence(store_of(&d.s), id, &lic_c);
        lic_c_src = -1;                  // (not the cached app)
        return st;
    }
    uint32_t gen = pin_shell_apps_generation();
    if (lic_c_src != src || strcmp(lic_c_id, id) || lic_c_gen != gen) {   // reads the manifest: once per app
        int ai = app_index_of(id);       // games, and engines, apps and bridges (their own page)
        lic_c_state = ai >= 0 && pin_shell_app_licence(ai, &lic_c) == 0 ? 0 : -1;
        lic_c_src = src; lic_c_gen = gen;
        snprintf(lic_c_id, sizeof lic_c_id, "%s", id);
    }
    return lic_c_state;
}
static int lic_any(const struct pin_licence *L)
{
    return L->license[0] || L->note[0] || L->copyright[0] || L->n_links || L->n_parts || L->text_size > 0;
}
// A link's site, for the short rows: "https://example.org/a/b" -> "example.org".
static void url_host(char *o, size_t n, const char *u)
{
    const char *p = strstr(u, "://");
    p = p ? p + 3 : u;
    if (!strncmp(p, "www.", 4)) p += 4;
    snprintf(o, n, "%.*s", (int)strcspn(p, "/?#"), p);
}
// The details pages' "Licence & links" block (ids id0..id0+8): the licence, a
// row that opens the licence page, and the links, each a QR code when chosen.
static void licence_block(int id0, float x, float y, float w, int src, const char *id)
{
    const struct pin_licence *L;
    if (lic_get(src, id, &L) != 0) return;
    if (!lic_any(L)) { kv_row(x, y, w, "Licence", "Not stated", MUTED); return; }
    const char *v = L->license[0] ? L->license : "See the details";
    float vw = fminf(ugfx_text_w(UI_FONT_META_BOLD, v), w - 150) + 30;
    int f = focusable(id0, x - 8, y + 3, w + 16, 40, 10, 0);
    ugfx_text(UI_FONT_META, x, y + 9, MUTED, "Licence");
    ugfx_text_fit(UI_FONT_META_BOLD, x + w - vw, y + 9, TK_RASPBERRY_LIGHT, v, vw - 30);
    ugfx_icon(UI_ICON_CHEVRON, x + w - 24, y + 10, 24, TK_RASPBERRY_LIGHT);
    fx_end();
    ugfx_rect(x, y + 44, w, 1, TK_SLATE);
    y += 45;
    if (f == 2) { push_page(PG_LICENCE, id); pages[npages - 1].shot = src; return; }
    for (int i = 0; i < L->n_links && i < 8 && y + 45 <= HINT_Y - 4; i++) {
        char host[64];
        url_host(host, sizeof host, L->links[i].url);
        f = focusable(id0 + 1 + i, x - 8, y + 3, w + 16, 40, 10, 0);
        ugfx_icon(UI_ICON_LINK, x, y + 10, 24, TK_RASPBERRY_LIGHT);
        float lw = ugfx_text_fit(UI_FONT_META_BOLD, x + 34, y + 9, INK, L->links[i].label, w * 0.55f);
        float hw = fminf(ugfx_text_w(UI_FONT_META, host), w - 34 - lw - 16);
        if (hw > 40) ugfx_text_fit(UI_FONT_META, x + w - hw, y + 9, MUTED, host, hw);
        fx_end();
        ugfx_rect(x, y + 44, w, 1, TK_SLATE);
        y += 45;
        if (f == 2) open_qr(L->links[i].label, L->links[i].url);
    }
}

// The full licence text, wrapped once into lines (it can be 100 KiB or more).
static char *lic_txt;
static int lic_txt_n, lic_txt_src = -1, *lic_ln, lic_nln, lic_ln_cap;
static char lic_txt_id[65];
static float lic_scroll, lic_scroll_t;
static void lic_line(int start, int len)
{
    if (lic_nln >= lic_ln_cap) {
        int cap = lic_ln_cap ? lic_ln_cap * 2 : 1024;
        int *p = realloc(lic_ln, sizeof *p * 2 * (size_t)cap);
        if (!p) return;
        lic_ln = p; lic_ln_cap = cap;
    }
    lic_ln[lic_nln * 2] = start;
    lic_ln[lic_nln * 2 + 1] = len;
    lic_nln++;
}
static int lic_text_load(int src, const char *id, int size, int font, float maxw)
{
    if (lic_txt && lic_txt_src == src && !strcmp(lic_txt_id, id)) return 0;
    if (size <= 0) return -1;
    if (size > 512 * 1024) size = 512 * 1024;
    char *t = malloc((size_t)size + 2);
    if (!t) return -1;
    int n = src == LIC_STORE ? ({ static struct pin_store_detail d; pin_shell_store_detail(id, &d) == 0 ?
                                  pin_shell_store_licence_text(store_of(&d.s), id, t, size + 1) : -1; })
                             : ({ int ai = app_index_of(id); ai >= 0 ? pin_shell_app_licence_text(ai, t, size + 1) : -1; });
    if (n <= 0) { free(t); return -1; }
    free(lic_txt);
    lic_txt = t; lic_txt_n = n; lic_txt_src = src; lic_nln = 0;
    snprintf(lic_txt_id, sizeof lic_txt_id, "%s", id);
    lic_scroll = lic_scroll_t = 0;
    int w = 0;                           // tidy: no CRs, tabs and form feeds as spaces / line ends
    for (int i = 0; i < n; i++) {
        char c = t[i];
        if (c == '\r') continue;
        t[w++] = c == '\t' ? ' ' : c == '\f' ? '\n' : c;
    }
    t[w] = 0;
    n = lic_txt_n = w;
    float spw = ugfx_text_w(font, " ");
    for (int i = 0; i < n;) {            // one paragraph a turn
        int ls = i;
        float lw = 0;
        for (;;) {
            int j = i;
            while (j < n && t[j] == ' ') j++;
            int k = j;
            while (k < n && t[k] != ' ' && t[k] != '\n' && k - j < 96) k++;
            while (k < n && k > j && (t[k] & 0xC0) == 0x80) k--;      // (never inside a UTF-8 character)
            char word[100];
            memcpy(word, t + j, (size_t)(k - j));
            word[k - j] = 0;
            float ww = ugfx_text_w(font, word), sw = (j - i) * spw;
            if (i > ls && lw + sw + ww > maxw) { lic_line(ls, i - ls); ls = j; lw = ww; }
            else lw += sw + ww;
            i = k;
            if (i >= n || t[i] == '\n') { lic_line(ls, i - ls); i++; break; }
            if (k == j) { i++; }         // (cannot happen: a guard against standing still)
        }
    }
    return 0;
}

static void lic_title(char *o, size_t n, int src, const char *id)
{
    o[0] = 0;
    if (src == LIC_SYSTEM) snprintf(o, n, "Pinstant console software");
    else if (src == LIC_STORE) { static struct pin_store_detail d; if (pin_shell_store_detail(id, &d) == 0) snprintf(o, n, "%s", d.s.title); }
    else { int k = inst_index(id), gi = game_index(id); if (k >= 0) snprintf(o, n, "%s", inst[k].title); else if (gi >= 0) snprintf(o, n, "%s", games[gi].title); }
    if (!o[0]) snprintf(o, n, "%s", id);
}

// PG_LICENCE: everything the package says about its licence. Left: licence,
// copyright, the note and the way to the full text (its own page). Right:
// one list (ui_list.h) of the links (a QR code each) and the third-party
// parts inside.
#define LIC_LIST_ID (ULIST_ID_MIN + 0x40000)
static ulist_t lic_list;
static const struct pin_licence *lic_list_L;
static char lic_list_key[80];
static const char *lic_list_header(ulist_t *U, int i)
{
    static char h[64];
    const struct pin_licence *L = lic_list_L;
    (void)U;
    if (i == 0 && L->n_links) return "Links";
    if (i == L->n_links && L->n_parts) {
        snprintf(h, sizeof h, "Also inside \xC2\xB7 %d part%s, each under its own licence", L->parts_total, L->parts_total == 1 ? "" : "s");
        return h;
    }
    return 0;
}
static void lic_list_get(ulist_t *U, int i, ulist_row_t *r)
{
    static char nm[96];
    const struct pin_licence *L = lic_list_L;
    (void)U;
    if (i < L->n_links) {
        r->title = L->links[i].label; r->sub = L->links[i].url; r->value = "QR code";
        r->icon = UI_ICON_LINK; r->icol = TK_RASPBERRY_LIGHT;
        return;
    }
    const struct pin_licence_part *P = &L->parts[i - L->n_links];
    snprintf(nm, sizeof nm, "%s%s%s", P->name, P->version[0] ? " " : "", P->version);
    r->title = nm; r->sub = P->copyright; r->value = P->license[0] ? P->license : "Not stated";
    r->chevron = P->url[0] != 0;
}
static void draw_licence_page(page_t *p)
{
    const struct pin_licence *L;
    int st = lic_get(p->shot, p->id, &L);
    if (st != 0) {
        if (st < 0) {
            float y = empty_state(SX, 176, 900, UI_ICON_ALERT, TK_WARNING, "Nothing to show", "The licence details of this one can\xE2\x80\x99t be read just now.");
            if (button(712, SX, y, "Back", -1, BTN) == 2) pop_page();
        } else empty_state(SX, 176, 900, UI_ICON_CLOUD_SYNC, MUTED, "Loading\xE2\x80\xA6", 0);
        return;
    }
    char title[96], b[200];
    lic_title(title, sizeof title, p->shot, p->id);
    float x = SX, w = 640, y = 150;
    ugfx_text(UI_FONT_TITLE_1, x, y, INK, "Licence & links");
    ugfx_text_fit(UI_FONT_BODY, x, y + 68, MUTED, title, w);
    y += 68 + 44;
    y = kv_row(x, y, w, "Licence", L->license[0] ? L->license : "Not stated", L->license[0] ? INK : MUTED);
    if (L->copyright[0]) y += ugfx_text_wrap(UI_FONT_META, x, y + 12, INK, L->copyright, w, 3) * ugfx_line(UI_FONT_META) + 20;
    static utbox_t tb_note;
    if (L->note[0]) y += utbox(&tb_note, 7903, x, y + 8, w, 9 * ugfx_line(UI_FONT_BODY), UI_FONT_BODY, MUTED, TK_VOID, L->note) + 8;
    y += 28;
    int first = 0;
    if (L->text_size > 0) {
        if (L->text_size >= 2048) snprintf(b, sizeof b, "The whole text, about %d KB", (L->text_size + 512) / 1024);
        else snprintf(b, sizeof b, "The whole text");
        if (y + 88 > HINT_Y - 12) y = HINT_Y - 12 - 88;
        if (row(780, x, y, w, 88, UI_ICON_INFO, INK, "Read the full licence", INK, b, 0) == 2) {
            push_page(PG_LICTEXT, p->id);
            pages[npages - 1].shot = p->shot;
            return;
        }
        first = 780;
    }
    // the list: links, then parts
    char key[80];
    snprintf(key, sizeof key, "%d:%s:%d:%d", p->shot, p->id, L->n_links, L->n_parts);
    if (strcmp(key, lic_list_key)) { snprintf(lic_list_key, sizeof lic_list_key, "%s", key); ulist_reset(&lic_list); }
    lic_list_L = L;
    lic_list.id0 = LIC_LIST_ID;
    lic_list.count = L->n_links + L->n_parts;
    lic_list.get = lic_list_get;
    lic_list.header = lic_list_header;
    lic_list.empty_title = "No links or parts listed";
    lic_list.empty_text = "This package says nothing more about what is inside.";
    float lx = x + w + 56;
    int i = ulist(&lic_list, lx, 150, (float)W - SX - lx, HINT_Y - 12 - 150, frame_pressed, 0);
    if (i >= 0 && i < L->n_links) open_qr(L->links[i].label, L->links[i].url);
    else if (i >= L->n_links && i < lic_list.count) {
        const struct pin_licence_part *P = &L->parts[i - L->n_links];
        char nm[96];
        snprintf(nm, sizeof nm, "%s%s%s", P->name, P->version[0] ? " " : "", P->version);
        if (P->url[0]) open_qr(nm, P->url);
        else {
            snprintf(dlg_title, sizeof dlg_title, "%s", nm);
            snprintf(dlg_text, sizeof dlg_text, "Licence: %s%s%.110s", P->license[0] ? P->license : "not stated", P->copyright[0] ? ". " : "", P->copyright);
            open_dlg(DLG_INFO);
        }
    }
    if (lic_list.count > 0) first = first && focus == 780 ? 780 : first ? first : LIC_LIST_ID + lic_list.cur;
    if (!first) { item(799, x, 150, w, 200, 0); first = 799; }   // nothing to choose: the page still holds the focus (Back leaves)
    if (dlg == DLG_NONE && (!focus || !find_item(it, nit, focus))) focus = lic_list.count > 0 ? LIC_LIST_ID + lic_list.cur : first;
}

// PG_LICTEXT: the full text; up/down and the page keys scroll it.
static void draw_lictext_page(page_t *p, unsigned pressed)
{
    const struct pin_licence *L;
    const int font = UI_FONT_META;
    float x = SX, w = 1320, top = 250, bot = HINT_Y - 24, lh = ugfx_line(font);
    char title[96], b[96];
    lic_title(title, sizeof title, p->shot, p->id);
    if (lic_get(p->shot, p->id, &L) != 0 || lic_text_load(p->shot, p->id, L->text_size, font, w - 64) != 0) { pop_page(); return; }
    float view = bot - top - 48, max = fmaxf(0, lic_nln * lh - view);
    if (dlg == DLG_NONE) {
        if (pressed & UIK_UP) lic_scroll_t -= 3 * lh;
        if (pressed & UIK_DOWN) lic_scroll_t += 3 * lh;
        if (pressed & UIK_PAGE_UP) lic_scroll_t -= view - lh;
        if (pressed & UIK_PAGE_DOWN) lic_scroll_t += view - lh;
    }
    lic_scroll_t = fminf(fmaxf(lic_scroll_t, 0), max);
    lic_scroll = reduce_motion ? lic_scroll_t : approach(lic_scroll, lic_scroll_t, 14);
    ugfx_text(UI_FONT_TITLE_1, x, 150, INK, "Licence");
    ugfx_text_fit(UI_FONT_BODY, x + ugfx_text_w(UI_FONT_TITLE_1, "Licence") + 24, 150 + 30, MUTED, title, w - 300);
    ugfx_surface(x, top, w, bot - top, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
    clip_push((int)x, (int)top + 24, (int)w, (int)(bot - top - 48));
    int l0 = (int)(lic_scroll / lh);
    for (int l = l0 < 0 ? 0 : l0; l < lic_nln; l++) {
        float ly = top + 24 + l * lh - lic_scroll;
        if (ly > bot) break;
        char ln[260];
        int n = lic_ln[l * 2 + 1] > 255 ? 255 : lic_ln[l * 2 + 1];
        if (!n) continue;
        memcpy(ln, lic_txt + lic_ln[l * 2], (size_t)n);
        ln[n] = 0;
        ugfx_text(font, x + 32, ly, INK, ln);
    }
    clip_pop();
    if (max > 0) {                       // where we are
        float th = bot - top - 48, kh = fmaxf(48, th * view / (lic_nln * lh));
        ugfx_rrect(x + w - 16, top + 24, 6, th, 3, TK_SLATE);
        ugfx_rrect(x + w - 16, top + 24 + (th - kh) * (lic_scroll / max), 6, kh, 3, MUTED);
        int a = (int)(lic_scroll / lh) + 1, z = (int)((lic_scroll + view) / lh);
        snprintf(b, sizeof b, "Lines %d\xE2\x80\x93%d of %d", a, z > lic_nln ? lic_nln : z, lic_nln);
        ugfx_tnum(1);
        text_r(UI_FONT_META, x + w, 150 + 34, MUTED, b);
        ugfx_tnum(0);
    }
    item(790, x, top, w, bot - top, 0);   // holds the focus; no ring on a whole panel
    focus = dlg == DLG_NONE ? 790 : focus;
}
#else
#define licence_block(id0, x, y, w, src, id) ((void)0)
#endif

// Hero header (spec Details): the item's hero as the page's background, logo, meta line.
static float detail_top(const char *id, const char *title, const char *meta)
{
    char hk[80];
    snprintf(hk, sizeof hk, "i%s", id);
    const utex *game = game_texture(id, 960, 0);
    if (game) {
        // A live, slightly cropped hero under the title, scrim and controls.
        ugfx_image_uv(game, 0, 0, W, H, 0.04f, 0.04f, 0.96f, 0.96f, TK_WHITE);
        hero_scrim(1);
        // The metadata needs stable contrast even over bright moving frames.
        ugfx_rect_grad(0, H*0.29f, W, H*0.20f, CLEAR(TK_VOID), ucol_a(TK_VOID, 0.74f));
        ugfx_rect(0, H*0.49f, W, H*0.51f, ucol_a(TK_VOID, 0.74f));
        ugfx_art_backdrop();
    } else bg_hero(bg_place(), hk, 0);
    float y = 176;
    y += game_logo(id, title, SX, y, 640, 220, 1) + 18;
    ugfx_text_fit(UI_FONT_LABEL, SX, y, MUTED, meta, 1100);
    y += 28 + 18 + 10;
    return fminf(y, 540 - 72 - 32);
}

#ifdef PIN_SHELL_HAS_DASHBOARDS
static void draw_dashboard_page(page_t *p)
{
    struct pin_dashboard_info d;
    if (!installed_dashboard(p->id, &d)) { pop_page(); return; }
    char meta[96];
    snprintf(meta, sizeof meta, "%s  \xC2\xB7  Version %d",
             d.running ? "Current dashboard" : "Installed dashboard", d.version);
    float by = detail_top(d.id, d.title, meta);
    if (d.running) {
        if (button(DASH_DEFAULT_BUTTON, SX, by, "Back to Apps", UI_ICON_HOME, BTN_GLASS) == 2) pop_page();
    } else {
        float bx = SX;
        int once = 0;
#ifdef PIN_SHELL_HAS_OPEN_ONCE
        once = pin_shell_dashboard_can_open_once();
        if (once) {
            if (button(DASH_ONCE_BUTTON, bx, by, "Open once", UI_ICON_PLAY, BTN_PRIMARY) == 2 &&
                pin_shell_dashboard_open_once(d.id) < 0)
                toast(TO_WARN, UI_ICON_ALERT, "Could not open dashboard", "Check the installation and wait for downloads to finish");
            bx += btn_w("Open once", UI_ICON_PLAY, 0) + TK_SPACE_2;
        }
#endif
        if (button(DASH_DEFAULT_BUTTON, bx, by, "Make default", UI_ICON_HOME,
                   once ? BTN_GLASS : BTN_PRIMARY) == 2) ask_dashboard(&d);
        ugfx_text_fit(UI_FONT_BODY, SX, by + 104, MUTED, once ?
                      "Open once keeps your usual dashboard for the next startup." :
                      "Open this dashboard now and every time you start the console.", W - 2 * SX);
    }
}
#endif

static void draw_game_page(page_t *p)
{
    int gi = game_index(p->id);
    if (gi < 0) { pop_page(); return; }
    struct pin_app_info *g = &games[gi];
    char meta[160], sz[32], d[40], ab[24];
    snprintf(meta, sizeof meta, "%s%s \xC2\xB7 %s", g->duo ? "Duo \xC2\xB7 " : "", g->category[0] ? g->category : "Game", g->creator_name);
    float by = detail_top(g->id, g->title, meta);
    float bx = SX;
    static struct pin_store_detail gdet;   // this game in the store: is there an update (or one under way)?
    int upd = 0;
    if (pin_shell_store_state() == PIN_STORE_READY && pin_shell_store_detail(g->id, &gdet) == 0 && !strcmp(gdet.s.id, g->id)) {
        struct pin_dl_status ds;
        pin_shell_download_status(g->id, &ds);
        upd = gdet.s.latest_version > g->version || ds.state == PIN_DL_FAILED || ds.state == PIN_DL_QUEUED ||
              ds.state == PIN_DL_DOWNLOADING || ds.state == PIN_DL_INSTALLING;
    }
    if (upd) {
        bx = store_actions(750, bx, by, &gdet.s, 0);          // Update + Play (or progress, or Try again)
        if (!focus || focus == 710 || ((focus == 751 || focus == 757) && !find_item(it, nit, focus)))   // Update gone: Try again
            focus = find_item(it, nit, 757) ? 757 : find_item(it, nit, 751) ? 751 : 750;
    } else if (button(710, bx, by, "Play", UI_ICON_PLAY, g->playable ? BTN_PRIMARY : BTN) == 2) {
        if (g->playable) launch_game(gi);
        else {
            snprintf(dlg_title, sizeof dlg_title, "%s needs a newer system", g->title);
            snprintf(dlg_text, sizeof dlg_text, "It was made for SDK API %d, which this console doesn\xE2\x80\x99t support yet.", g->sdk_api);
            open_dlg(DLG_INFO);
        }
    }
    if (!upd) bx += btn_w("Play", UI_ICON_PLAY, 0) + TK_SPACE_2;
    if (!upd && (!focus || focus == 750 || focus == 751 || focus == 757)) focus = 710;   // updated: on to Play
    if (!upd) bx = duo_button(gi, 719, bx, by);
    struct pin_dl_status gds;
    pin_shell_download_status(g->id, &gds);
    if (gds.state != PIN_DL_FAILED && pin_shell_store_state() == PIN_STORE_READY) {   // a failed update has its reason there
        if (button(711, bx, by, "View in the store", UI_ICON_SEARCH, BTN_GLASS) == 2) push_page(PG_STORE_GAME, g->id);
        bx += btn_w("View in the store", UI_ICON_SEARCH, 0) + TK_SPACE_2;
    }
    if (ui_storage && !upd && button(713, bx, by, "Manage", UI_ICON_GEAR, BTN_GLASS) == 2)   // uninstall, saves, move: as in Settings > Storage
        for (int k = 0; k < ninst; k++) if (!strcmp(inst[k].id, g->id)) { open_app_dlg(k); break; }

    float ty = 540;
    static utbox_t tb_game;
    utbox(&tb_game, 7900, SX, ty, 760, 8 * ugfx_line(UI_FONT_ROW), UI_FONT_ROW, INK, TK_VOID, g->description[0] ? g->description : "No description yet.");
    float mx = 904, mw = 400;
    ugfx_text(UI_FONT_TAB, mx, ty, INK, "About this game");
    if (g->format[0]) cart_badge(mx, ty - 14, mw + 10, 40 + 20, g->format, g->engine_name, g->engine_id);   // its engine's wordmark, right of the heading
    float ky = ty + 34;
    ky = kv_row(mx, ky, mw, "Category", g->category[0] ? g->category : "\xE2\x80\x94", INK);
    badge_t b;
    if (age_badge(&b, ab, sizeof ab, g->age_system, g->age_value)) ky = kv_row(mx, ky, mw, "Age rating", ab, INK);
    ky = kv_row(mx, ky, mw, "Creator", g->creator_name, TK_RASPBERRY_LIGHT);
    {
        int gi = (int)(g - games), o = gi >= 0 && gi < ngames ? pin_shell_app_origin(gapp[gi]) : 0;
        if (o == PIN_SHELL_ORIGIN_SIDELOADED) ky = kv_row(mx, ky, mw, "From", "Sideloaded", TK_WARNING);
        else if (nstores > 1) ky = kv_row(mx, ky, mw, "From", o >= 0 ? store_name(o) : "A store you removed", o >= 0 ? INK : MUTED);
    }
    if (g->format[0]) {
        char ro[112];
        snprintf(ro, sizeof ro, "%s (%s)", g->engine_name, g->format_name);
        const struct pin_format_info *fi = format_info(g->format);
        const char *eid = g->engine_id;
        if (eid[0] && inst_index(eid) >= 0) {
            float vw = fminf(ugfx_text_w(UI_FONT_META_BOLD, ro), mw - 130) + 30;
            int f = focusable(714, mx - 8, ky + 3, mw + 16, 40, 10, 0);
            ugfx_text(UI_FONT_META, mx, ky + 9, MUTED, "Runs on");
            ugfx_text_fit(UI_FONT_META_BOLD, mx + mw - vw, ky + 9, TK_RASPBERRY_LIGHT, ro, vw - 30);
            ugfx_icon(UI_ICON_CHEVRON, mx + mw - 24, ky + 10, 24, TK_RASPBERRY_LIGHT);
            fx_end();
            ugfx_rect(mx, ky + 44, mw, 1, TK_SLATE);
            ky += 45;
            if (f == 2) {
                if (fi && (fi->n_engines > 1 || g->engine_pinned)) choose_engine(fi, g);
                else push_page(PG_ITEM, eid);
                return;
            }
        } else ky = kv_row(mx, ky, mw, "Runs on", ro, INK);
    }
#ifdef PIN_SHELL_HAS_LICENCE
    licence_block(740, mx, ky, mw, LIC_APP, g->id);
#else
    draw_links(mx, ky + 14, g->links, g->n_links, mw);
#endif

    float ax = (float)W - SX - 424, aw = 424;
    ugfx_surface(ax, ty, aw, 254, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
    ugfx_text(UI_FONT_TAB, ax + 24, ty + 24, INK, "On this card");
    float ry = ty + 24 + 26 + 4;
    fmt_item_size(sz, sizeof sz, g->size_bytes);
    ry = kv_row(ax + 24, ry, aw - 48, "Size", sz[0] ? sz : "\xE2\x80\x94", INK);
    ry = kv_row(ax + 24, ry, aw - 48, "Version", g->version_name[0] ? g->version_name : "\xE2\x80\x94", INK);
    if (g->last_played > 0) { fmt_when(d, sizeof d, g->last_played); ry = kv_row(ax + 24, ry, aw - 48, "Last played", d, INK); }
    else ry = kv_row(ax + 24, ry, aw - 48, "Last played", "Not yet", MUTED);
    kv_row(ax + 24, ry, aw - 48, "Game ID", g->id, MUTED);
}

// PG_ITEM: the page of an installed engine, app, screen saver or store
// bridge (and of a game whose engine is missing): what it is, where it came
// from, version and size, licence and links, "Manage" for the action dialog;
// for an engine the systems it plays and, in a list (ui_list.h), the
// installed games that run on it, each opening its own page.
#define ITEM_LIST_ID (ULIST_ID_MIN + 0xC0000)
static ulist_t item_list;
static struct pin_app_info item_a;
static char item_key[65], item_plays[160], item_default[160];
static uint32_t item_gen;
static int *item_g, item_ng, item_gcap, item_other;   // inst[] indexes of the games that run on it; games of its systems on another engine
static struct { char id[65], name[64], fmt[32]; } item_alt[4];   // the other installed engines for its systems
static int item_nalt;
static void item_join(char *o, size_t n, const char *s)
{
    if (o[0]) strncat(o, ", ", n - strlen(o) - 1);
    strncat(o, s, n - strlen(o) - 1);
}
static void item_build(int k)
{
    item_ng = item_other = item_nalt = 0;
    item_plays[0] = item_default[0] = 0;
    memset(&item_a, 0, sizeof item_a);
    if (pin_shell_app_get(inst[k].app, &item_a)) {
        snprintf(item_a.id, sizeof item_a.id, "%s", inst[k].id);
        snprintf(item_a.title, sizeof item_a.title, "%s", inst[k].title);
        snprintf(item_a.type, sizeof item_a.type, "%s", inst[k].type);
    }
    if (strcmp(item_a.type, "engine")) return;
    for (int i = 0; i < nfmts; i++) {
        const struct pin_format_info *f = &fmts[i];
        int mine = -1;
        for (int e = 0; e < f->n_engines; e++) if (!strcmp(f->engines[e].id, item_a.id)) mine = e;
        if (mine < 0) continue;
        item_join(item_plays, sizeof item_plays, f->name[0] ? f->name : f->format);
        if (mine == f->default_engine) item_join(item_default, sizeof item_default, f->name[0] ? f->name : f->format);
        for (int e = 0; e < f->n_engines && item_nalt < 4; e++) {
            int dup = e == mine || inst_index(f->engines[e].id) < 0;
            for (int q = 0; q < item_nalt; q++) if (!strcmp(item_alt[q].id, f->engines[e].id)) dup = 1;
            if (dup) continue;
            snprintf(item_alt[item_nalt].id, 65, "%s", f->engines[e].id);
            snprintf(item_alt[item_nalt].name, 64, "%s", f->engines[e].name);
            snprintf(item_alt[item_nalt++].fmt, 32, "%s", f->name[0] ? f->name : f->format);
        }
        for (int g = 0; g < ngames; g++) {
            if (strcmp(games[g].format, f->format)) continue;
            if (strcmp(games[g].engine_id, item_a.id)) { item_other++; continue; }
            int ik = inst_index(games[g].id);
            if (ik < 0) continue;
            if (item_ng == item_gcap) {
                int nc = item_gcap ? item_gcap * 2 : 64;
                int *ng = realloc(item_g, sizeof *ng * (size_t)nc);
                if (!ng) break;
                item_g = ng; item_gcap = nc;
            }
            item_g[item_ng++] = ik;
        }
    }
    if (!item_plays[0]) snprintf(item_plays, sizeof item_plays, "%s", item_a.provides);
}
static const char *item_header(ulist_t *L, int i)
{
    static char h[64];
    (void)L;
    if (i) return 0;
    snprintf(h, sizeof h, "%d installed game%s on it", item_ng, item_ng == 1 ? " runs" : "s run");
    return h;
}
static void item_get(ulist_t *L, int i, ulist_row_t *r)
{
    static char sub[96], val[32];
    const installed_t *e = &inst[item_g[i]];
    int gi = game_index(e->id);
    char d[40] = "";
    if (e->last_played > 0) fmt_when(d, sizeof d, e->last_played);
    snprintf(sub, sizeof sub, "%s%s%s%s", gi >= 0 ? games[gi].format_name : "", gi >= 0 && games[gi].format_name[0] ? " \xC2\xB7 " : "",
             d[0] ? "Last played " : "Not played yet", d);
    fmt_size(val, sizeof val, e->size);
    r->title = e->title; r->sub = sub; r->value = val;
    r->art = sto_art(L, e);
    r->icon = UI_ICON_GAMEPAD; r->icol = MUTED;
    r->chevron = 1;
}
static void draw_item_page(page_t *p)
{
    int k = inst_index(p->id);
    if (k < 0) { pop_page(); return; }                 // uninstalled while its page was open
    uint32_t gen = pin_shell_apps_generation();
    if (strcmp(item_key, p->id) || item_gen != gen) {
        item_build(k);
        snprintf(item_key, sizeof item_key, "%s", p->id);
        item_gen = gen;
        ulist_reset(&item_list);
    }
    const struct pin_app_info *a = &item_a;
    int eng = !strcmp(a->type, "engine"), app = !strcmp(a->type, "app"), br = !strcmp(a->type, "bridge"), sav = app && is_saver(a);
    const char *kind = eng ? (a->duo ? "Engine \xC2\xB7 Duo" : "Engine") : br ? "Store Bridge" : sav ? "Screen saver" : app ? "App" : "Game";
    const char *what = eng ? "engine" : br ? "store bridge" : sav ? "screen saver" : app ? "app" : "game";
    char meta[160], sz[32], d[40], b[200];
    if (a->creator_name[0]) snprintf(meta, sizeof meta, "%s \xC2\xB7 %s", kind, a->creator_name);
    else snprintf(meta, sizeof meta, "%s", kind);
    float by = detail_top(a->id, a->title, meta), bx = SX;
    if (app && !sav) {
        if (button(710, bx, by, "Open", UI_ICON_PLAY, BTN_PRIMARY) == 2) { launch_app(a->id, a->title); return; }
        bx += btn_w("Open", UI_ICON_PLAY, 0) + TK_SPACE_2;
    } else if (sav && ui_saver_preview) {
        if (button(710, bx, by, "Preview", UI_ICON_PLAY, BTN_PRIMARY) == 2 && ui_saver_preview(a->id) < 0)
            toast(TO_WARN, UI_ICON_ALERT, "Couldn\xE2\x80\x99t start it", "Try again in a moment");
        bx += btn_w("Preview", UI_ICON_PLAY, 0) + TK_SPACE_2;
    }
    int origin = pin_shell_app_origin(inst[k].app);
    if (origin >= 0 && pin_shell_store_state() == PIN_STORE_READY) {
        if (button(711, bx, by, "View in the store", UI_ICON_SEARCH, BTN_GLASS) == 2) { push_page(PG_STORE_GAME, a->id); return; }
        bx += btn_w("View in the store", UI_ICON_SEARCH, 0) + TK_SPACE_2;
    }
    if (ui_storage && button(713, bx, by, "Manage", UI_ICON_GEAR, BTN_GLASS) == 2) open_app_dlg(k);   // uninstall, saves, move

    float ty = 540;
    static utbox_t tb_item;
    float ly = ty + utbox(&tb_item, 7901, SX, ty, 760, (eng ? 3 : 8) * ugfx_line(UI_FONT_ROW), UI_FONT_ROW, INK, TK_VOID,
                          a->description[0] ? a->description : "No description yet.") + 20;
    if (eng) {
        item_list.id0 = ITEM_LIST_ID;
        item_list.count = item_ng;
        item_list.get = item_get;
        item_list.header = item_header;
        item_list.empty_icon = UI_ICON_GAMEPAD;
        item_list.empty_title = item_other ? "No games run on it right now" : "No games for it yet";
        item_list.empty_text = item_other ? "Another engine is the default for its systems (Settings > Engines)."
                                          : "Games for its systems show up here once they are installed.";
        float lh = HINT_Y - 12 - ly;                    // as tall as its rows, up to the room there is
        if (item_ng > 0) lh = fminf(lh, ULIST_HDR_H + item_ng * 80 + 2 * ULIST_PAD);
        int c = ulist(&item_list, SX, ly, 760, lh, frame_pressed, 0);
        if (c >= 0 && c < item_ng) { push_page(PG_GAME, inst[item_g[c]].id); return; }
    } else if (!app && !br && a->format[0]) {          // a game with no engine for its format
        snprintf(b, sizeof b, "It needs an engine for %s games, and none is installed. Find one in the Store under Engines.",
                 a->format_name[0] ? a->format_name : a->format);
        ugfx_icon(UI_ICON_ALERT, SX, ly + 2, 28, TK_WARNING);
        ugfx_text_wrap(UI_FONT_BODY, SX + 40, ly, MUTED, b, 720, 3);
    }

    float mx = 904, mw = 400;
    snprintf(b, sizeof b, "About this %s", what);
    ugfx_text(UI_FONT_TAB, mx, ty, INK, b);
    float ky = ty + 34;
    ky = kv_row(mx, ky, mw, "Kind", kind, INK);
    if (a->creator_name[0]) ky = kv_row(mx, ky, mw, "Creator", a->creator_name, INK);
    ky = kv_row(mx, ky, mw, "From", origin == PIN_SHELL_ORIGIN_SIDELOADED ? "Sideloaded" : origin >= 0 ? store_name(origin) : "A store you removed",
                origin == PIN_SHELL_ORIGIN_SIDELOADED ? TK_WARNING : origin >= 0 ? INK : MUTED);
    if (eng) {
        ky = kv_row(mx, ky, mw, "Plays", item_plays[0] ? item_plays : "\xE2\x80\x94", INK);
        if (strcmp(item_plays, item_default)) ky = kv_row(mx, ky, mw, "Default for", item_default[0] ? item_default : "None of them", item_default[0] ? INK : MUTED);
        for (int q = 0; q < item_nalt; q++) {          // a system with several engines: the way to the others
            snprintf(b, sizeof b, "Also for %s", item_alt[q].fmt);
            float vw = fminf(ugfx_text_w(UI_FONT_META_BOLD, item_alt[q].name), mw - 170) + 30;
            int f = focusable(715 + q, mx - 8, ky + 3, mw + 16, 40, 10, 0);
            ugfx_text(UI_FONT_META, mx, ky + 9, MUTED, b);
            ugfx_text_fit(UI_FONT_META_BOLD, mx + mw - vw, ky + 9, TK_RASPBERRY_LIGHT, item_alt[q].name, vw - 30);
            ugfx_icon(UI_ICON_CHEVRON, mx + mw - 24, ky + 10, 24, TK_RASPBERRY_LIGHT);
            fx_end();
            ugfx_rect(mx, ky + 44, mw, 1, TK_SLATE);
            ky += 45;
            if (f == 2) { push_page(PG_ITEM, item_alt[q].id); return; }
        }
    }
#ifdef PIN_SHELL_HAS_LICENCE
    licence_block(740, mx, ky, mw, LIC_APP, a->id);
#else
    draw_links(mx, ky + 14, a->links, a->n_links, mw);
#endif

    float ax = (float)W - SX - 424, aw = 424;
    ugfx_surface(ax, ty, aw, 254, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
    ugfx_text(UI_FONT_TAB, ax + 24, ty + 24, INK, "On this card");
    float ry = ty + 24 + 26 + 4;
    ui_app_usage_t u;
    fmt_size(sz, sizeof sz, sto_usage(a->id, &u) == 0 ? u.app_bytes + u.save_bytes + u.suspend_bytes : inst[k].size);
    ry = kv_row(ax + 24, ry, aw - 48, "Size", sz, INK);
    ry = kv_row(ax + 24, ry, aw - 48, "Version", a->version_name[0] ? a->version_name : "\xE2\x80\x94", INK);
    if (eng) { snprintf(b, sizeof b, "%d", item_ng); ry = kv_row(ax + 24, ry, aw - 48, "Games on it", b, item_ng ? INK : MUTED); }
    else if (a->last_played > 0) { fmt_when(d, sizeof d, a->last_played); ry = kv_row(ax + 24, ry, aw - 48, "Last used", d, INK); }
    else ry = kv_row(ax + 24, ry, aw - 48, "Last used", "Not yet", MUTED);
    kv_row(ax + 24, ry, aw - 48, "Package ID", a->id, MUTED);

    if (dlg == DLG_NONE && (!focus || !find_item(it, nit, focus))) {      // first: the main button, then whatever there is
        static const int pref[] = { 710, 711, 713, ITEM_LIST_ID, 740 };
        focus = 0;
        for (int i = 0; i < 5 && !focus; i++) if (find_item(it, nit, pref[i])) focus = pref[i];
        if (!focus) { item(799, SX, ty, 760, 120, 0); focus = 799; }     // nothing to choose: the page still holds the focus (Back leaves)
    }
}

static void draw_store_game_page(page_t *p)
{
    if (sdet_state != 0 || strcmp(sdet.s.id, p->id)) {
        sdet_state = pin_shell_store_detail(p->id, &sdet);
        if (sdet_state != 0) {
            if (sdet_state < 0) {
                float y = empty_state(SX, 176, 900, UI_ICON_ALERT, TK_WARNING, "Game not found",
                                      "The store doesn\xE2\x80\x99t have this game any more.");
                if (button(712, SX, y, "Back", -1, BTN) == 2) pop_page();
            } else empty_state(SX, 176, 900, UI_ICON_CLOUD_SYNC, MUTED, "Loading\xE2\x80\xA6", 0);
            return;
        }
    } else pin_shell_store_detail(p->id, &sdet);
    struct pin_store_game *s = &sdet.s;
    char meta[200], sz[32], ab[24], rc[32];
    fmt_item_size(sz, sizeof sz, s->size_bytes);
    if (s->creator_name[0]) snprintf(meta, sizeof meta, "%s \xC2\xB7 %s%s%s", s->category, s->creator_name, size_sep(sz), sz);
    else snprintf(meta, sizeof meta, "%s%s%s", s->category, size_sep(sz), sz);
    float by = detail_top(s->id, s->title, meta);
    float sbx = store_actions(720, SX, by, s, 0);
    {                                    // installed, and not a game (those have Play): the way to its own page
        struct pin_dl_status ds;
        pin_shell_download_status(s->id, &ds);
        if (ds.state != PIN_DL_FAILED && game_index(s->id) < 0 && inst_index(s->id) >= 0 && sbx + btn_w("On this console", UI_ICON_INFO, 0) < (float)W - SX &&
            button(728, sbx, by, "On this console", UI_ICON_INFO, BTN_GLASS) == 2) { push_page(PG_ITEM, s->id); return; }
    }
    if (!focus || ((focus == 721 || focus == 727) && !find_item(it, nit, focus))) {   // main action first (not the creator)
        static const int pref[] = { 727, 721, 720, 725, 722, 726 };
        for (int k = 0; k < 6; k++) if (find_item(it, nit, pref[k])) { focus = pref[k]; break; }
    }

    float ty = 540;
    static utbox_t tb_store;
    float sy = ty + utbox(&tb_store, 7902, SX, ty, 760, (sdet.n_shots ? 4 : 6) * ugfx_line(UI_FONT_ROW), UI_FONT_ROW, INK, TK_VOID,
                          sdet.description[0] ? sdet.description : "No description yet.") + 22, sw = 176, sh = 99;
    for (int i = 0; i < sdet.n_shots && i < 4; i++) {
        float x = SX + i * (sw + 14);
        char k[8];
        snprintf(k, sizeof k, "s%d", i);
        const tce_t *t = store_img_fill(k, s->id, sdet.shots[i], 16.0f / 9, 14.0f / 176, 512);   // any shape: fills the 16:9 slot
        int f = focusable(730 + i, x, sy, sw, sh, 14, 0);
        if (t) ugfx_image(&t->t, x, sy, sw, sh, TK_WHITE);
        else ugfx_rrect(x, sy, sw, sh, 14, TK_GRAPHITE);
        fx_end();
        if (f == 2) { push_page(PG_SHOT, s->id); pages[npages - 1].shot = i; }
    }
    if (s->rating_count) stars(SX, sy + sh + 22, s->rating_x10, s->rating_count);
    else ugfx_text(UI_FONT_META, SX, sy + sh + 22, MUTED, "No ratings yet");

    float mx = 904, mw = 400;
    const char *about = !strcmp(s->type, "engine") ? "About this engine" : !strcmp(s->type, "bridge") ? "About this store bridge" :
                        !strcasecmp(s->category, "Screen savers") || !strcasecmp(s->category, "screensaver") ? "About this screen saver" :
                        !strcmp(s->type, "app") ? "About this app" : "About this game";
    ugfx_text(UI_FONT_TAB, mx, ty, INK, about);
    if (s->pending || s->dev) {
        badge_t db[2];
        int nd = store_badge_add(s, db, 0, 2);
        badges(mx + ugfx_text_w(UI_FONT_TAB, about) + 16, ty - 4, db, nd);
    }
    float ky = ty + 34;
    ky = kv_row(mx, ky, mw, "Category", s->category[0] ? s->category : "\xE2\x80\x94", INK);
    badge_t b;
    if (age_badge(&b, ab, sizeof ab, s->age_system, s->age_value)) ky = kv_row(mx, ky, mw, "Age rating", ab, INK);
    if (bridge_pkg(store_of(s))) {       // a bridge has no creator pages: the name only, when the source gave one
        if (s->creator_name[0]) ky = kv_row(mx, ky, mw, "Creator", s->creator_name, INK);
    } else {   // creator: a link to the creator page
        float cw = ugfx_text_w(UI_FONT_META_BOLD, s->creator_name) + 30;
        int f = focusable(700, mx + mw - cw - 8, ky + 3, cw + 12, 40, 10, 0);
        ugfx_text(UI_FONT_META_BOLD, mx + mw - cw, ky + 9, TK_RASPBERRY_LIGHT, s->creator_name);
        ugfx_icon(UI_ICON_CHEVRON, mx + mw - 24, ky + 10, 24, TK_RASPBERRY_LIGHT);
        fx_end();
        ugfx_text(UI_FONT_META, mx, ky + 9, MUTED, "Creator");
        ugfx_rect(mx, ky + 44, mw, 1, TK_SLATE);
        ky += 45;
        if (f == 2) push_page(PG_CREATOR, s->creator_id);
    }
    if (s->version_name[0]) {
        char vl[96];
        snprintf(vl, sizeof vl, "%s%s%s", s->version_name, s->dev ? " \xC2\xB7 dev build" : "", s->pending ? " \xC2\xB7 awaiting approval" : "");
        ky = kv_row(mx, ky, mw, "Version", vl, s->pending ? TK_WARNING : INK);
    }
    if (bridge_pkg(store_of(s))) {
        char fb[96];
        snprintf(fb, sizeof fb, "%.60s (Store Bridge)", store_name(store_of(s)));
        ky = kv_row(mx, ky, mw, "From", fb, INK);
    } else if (store_name(store_of(s))[0]) ky = kv_row(mx, ky, mw, "Store", store_name(store_of(s)), INK);
    if (s->format[0]) {
        char ro[112];
        const struct pin_format_info *fi = format_info(s->format);
        if (!strcmp(s->type, "engine")) snprintf(ro, sizeof ro, "Runs %s games", s->format_name);
        else if (fi) {
            int installed = game_index(s->id);
            const char *name = installed >= 0 && games[installed].engine_name[0] ? games[installed].engine_name
                               : fi->engines[fi->default_engine].name;
            snprintf(ro, sizeof ro, "%s (%s)", name, fi->name);
        }
        else snprintf(ro, sizeof ro, "%s (engine needed)", s->format_name);
        ky = kv_row(mx, ky, mw, !strcmp(s->type, "engine") ? "Engine" : "Runs on", ro, fi || !strcmp(s->type, "engine") ? INK : TK_WARNING);
    }
#ifdef PIN_SHELL_HAS_LICENCE
    licence_block(740, mx, ky, mw, LIC_STORE, s->id);
#else
    draw_links(mx, ky + 14, sdet.links, sdet.n_links, mw);
#endif

    float ax = (float)W - SX - 424, aw = 424;
    ugfx_surface(ax, ty, aw, 208, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
    ugfx_text(UI_FONT_TAB, ax + 24, ty + 24, INK, "Download");
    float ry = ty + 24 + 26 + 4;
    ry = kv_row(ax + 24, ry, aw - 48, "Size", sz, INK);
    int iv = installed_version(s->id);
    ry = kv_row(ax + 24, ry, aw - 48, "On this card", iv >= 0 ? (s->latest_version > iv ? "Update available" : "Installed") : "Not installed",
                iv >= 0 ? (s->latest_version > iv ? TK_INFO : TK_SUCCESS) : MUTED);
    snprintf(rc, sizeof rc, "%d", s->rating_count);
    kv_row(ax + 24, ry, aw - 48, "Ratings", rc, INK);
}

static void draw_creator_page(page_t *p)
{
    float *sc = &p->scroll, *st = &p->scroll_t;
    char name[64];
    if (pin_shell_store_creator_name(p->id, name, sizeof name) != 0) snprintf(name, sizeof name, "%s", p->id);
    if (strcmp(store_creator, p->id)) {
        snprintf(store_creator, sizeof store_creator, "%s", p->id);
        store_cat[0] = 0;
        search_q[0] = 0;
        store_apply_filter();
    }
    store_refresh(0);
    float y = 150 - *sc;
    ugfx_rrect_grad(SX, y, 96, 96, 48, thm.grad_l, thm.grad_c, 0.5f, thm.grad_d);
    char ini[2] = { name[0], 0 };
    text_c(UI_FONT_TITLE_2, SX + 48, y + 24, thm.on_acc, ini);
    ugfx_text(UI_FONT_TITLE_1, SX + 96 + TK_SPACE_3, y - 4, INK, name);
    char sub[48];
    if (nsres >= 0) snprintf(sub, sizeof sub, "Creator \xC2\xB7 %d game%s", nsres, nsres == 1 ? "" : "s");
    else snprintf(sub, sizeof sub, "Creator");
    ugfx_text(UI_FONT_BODY, SX + 96 + TK_SPACE_3, y + 60, MUTED, sub);
    game_view_switch(184 - *sc);
    if (nsres < 0) { spinner(SX + 48, 400, 36, MUTED); return; }
    clip_push(0, CLIP_TOP, W, H - CLIP_TOP);
    store_grid(316, *sc, st, 800, 5, 0, 0);
    clip_pop();
    bottom_fade(120);
}

// Widget toolkit sampler (mock shell only, F7): every item type an engine's
// overlay tab can declare (6d), drawn in the system style.
static void draw_toolkit_page(page_t *p)
{
    (void)p;
    static int tg = 1, ch = 1, sl = 70;
    static const char *const scale[] = { "Off", "Sharp", "CRT", "Smooth" };
    ugfx_text(UI_FONT_TITLE_1, SX, 150, INK, "Engine tab items");
    ugfx_text(UI_FONT_BODY, SX, 150 + 68, MUTED, "Button \xC2\xB7 toggle \xC2\xB7 choice \xC2\xB7 slider \xC2\xB7 info line \xC2\xB7 save-state slots");
    float x = SX, w = 860, y = 270, rg = 14;
    row(760, x, y, w, 88, UI_ICON_REFRESH, INK, "Reset game", INK, "Like pressing the console's reset button", 0); y += 88 + rg;
    toggle_row(761, x, y, w, 88, "Rewind", "Hold L to go back a few seconds", &tg); y += 88 + rg;
    choice_row_ex(762, x, y, w, 88, "Screen filter", 0, scale, 4, &ch, 1); y += 88 + rg;
    slider_row(763, x, y, w, 88, "Volume", &sl, 0, 100, 5); y += 88 + rg;
    row(0, x, y, w, 72, -1, 0, "Region", INK, 0, "PAL \xC2\xB7 50 Hz");
    const tce_t *t0 = ngames ? game_art(0, PIN_ART_CARD) : 0, *t1 = ngames > 1 ? game_art(1, PIN_ART_CARD) : 0;
    slot_t slots[3] = { { t0 ? &t0->t : 0, "Slot 1", "Today, 19:30" }, { t1 ? &t1->t : 0, "Slot 2", "Yesterday" }, { 0, "Empty slot", "Save here" } };
    ugfx_text(UI_FONT_SHELF, 1040, 270, INK, "Save states");
    slot_list(770, 1040, 270 + 40 + TK_SPACE_3, (float)W - SX - 1040, slots, 3);
}

// Device-code sign-in (spec SignIn).
static void draw_signin_page(page_t *p)
{
    (void)p;
    struct pin_account ac;
    int ss = signin_store >= 0 && signin_store < nstores ? signin_store : 0;
    pin_shell_store_account(ss, &ac);
    if (ac.state == PIN_ACCT_SIGNED_IN) {
        toast(TO_OK, UI_ICON_CHECK, nstores > 1 ? store_name(ss) : "Signed in", ac.user_name);
        signin_store = 0;
        stores_gen_seen = 0xFFFFFFFFu;
        pop_page();
        return;
    }
    if (ac.state == PIN_ACCT_SIGNED_OUT) pin_shell_store_sign_in(ss);
    if (key_alt && ac.state != PIN_ACCT_STARTING) { pin_shell_sign_in_cancel(); pin_shell_store_sign_in(ss); }
    float px = SX, py = 170, pw = (float)W - 2 * SX, ph = (float)H - 110 - py;
    ugfx_surface(px, py, pw, ph, TK_RADIUS_XL, USURF_PANEL, TK_CARBON);
    float x = px + 80, y = py + 72;
    ugfx_text(UI_FONT_TITLE_1, x, y, INK, "Sign in on your phone or computer");
    y += 60 + 30;
    if (ac.state == PIN_ACCT_DEVICE_CODE) {
        ugfx_circle(x + 26, y + 26, 26, TK_GRAPHITE);
        text_c(UI_FONT_TILE, x + 26, vc(UI_FONT_TILE, y, 52), INK, "1");
        float w = ugfx_text(UI_FONT_STEP, x + 72, vc(UI_FONT_STEP, y, 52), INK, "Go to ");
        ugfx_text(UI_FONT_TILE, x + 72 + w, vc(UI_FONT_TILE, y, 52), TK_RASPBERRY_LIGHT, ac.verify_url);
        y += 52 + 30;
        ugfx_circle(x + 26, y + 26, 26, TK_GRAPHITE);
        text_c(UI_FONT_TILE, x + 26, vc(UI_FONT_TILE, y, 52), INK, "2");
        ugfx_text(UI_FONT_STEP, x + 72, vc(UI_FONT_STEP, y, 52), INK, "Enter this code");
        y += 52 + 30;
        float cw = ugfx_text_w(UI_FONT_CODE, ac.user_code) + 80;
        ugfx_rrect(x + 72, y, cw, 176, TK_RADIUS_LG, TK_VOID);
        ugfx_rrect_line(x + 72, y, cw, 176, TK_RADIUS_LG, 3, TK_SLATE);
        ugfx_text(UI_FONT_CODE, x + 72 + 40, y + 18, INK, ac.user_code);
        y += 176 + 36;
        spinner(x + 86, y + 18, 28, MUTED);
        ugfx_text(UI_FONT_BODY_LG, x + 72 + 36, y, MUTED, "Waiting for you to sign in\xE2\x80\xA6");
        if (ac.expires_s > 0) {
            char e[48];
            snprintf(e, sizeof e, "Code expires in %d:%02d", ac.expires_s / 60, ac.expires_s % 60);
            ugfx_tnum(1);
            text_r(UI_FONT_META, px + pw - 80, y + 6, MUTED, e);
            ugfx_tnum(0);
        }
    } else if (ac.state == PIN_ACCT_ERROR) {
        icon_box(x, y, 64, TK_RADIUS_MD, ucol_a(TK_ERROR, 0.16f), UI_ICON_ALERT, 36, TK_ERROR);
        ugfx_text_wrap(UI_FONT_BODY_LG, x + 88, y + 14, INK, ac.error[0] ? ac.error : "Signing in didn\xE2\x80\x99t work.", pw - 260, 3);
        if (button(741, x, y + 120, "Try again", UI_ICON_REFRESH, BTN_PRIMARY) == 2) pin_shell_sign_in();
    } else {
        spinner(x + 16, y + 18, 28, MUTED);
        ugfx_text(UI_FONT_BODY_LG, x + 52, y, MUTED, "Getting a code\xE2\x80\xA6");
        if (pin_shell_store_state() == PIN_STORE_OFFLINE)
            ugfx_text(UI_FONT_BODY, x, y + 56, TK_WARNING, "The console is offline. Signing in needs the network.");
    }
    item(740, px, py, pw, ph, TK_RADIUS_XL);         // the page (Esc cancels); no ring on a whole panel
    ugfx_icon(UI_ICON_INFO, SX, (float)H - 26 - 28, 24, MUTED);
    ugfx_text(UI_FONT_META, SX + 34, (float)H - 26 - 28, MUTED, "Signing in is optional. Your games work offline either way.");
}

static void draw_shot_page(page_t *p, unsigned pressed)
{
    if (pin_shell_store_detail(p->id, &sdet) != 0 || !sdet.n_shots) { pop_page(); return; }
    if (pressed & UIK_LEFT) p->shot = (p->shot + sdet.n_shots - 1) % sdet.n_shots;
    if (pressed & UIK_RIGHT) p->shot = (p->shot + 1) % sdet.n_shots;
    ugfx_rect(0, 0, (float)W, (float)H, TK_VOID);
    char k[8];
    snprintf(k, sizeof k, "S%d", p->shot);
    const tce_t *t = store_img(k, p->id, sdet.shots[p->shot], 0, 2048);
    float iw = 1600, ih = iw * 9 / 16;                  // the 1600x900 viewer: filled, any shape cropped (top-right kept), never stretched
    if (t) ugfx_image_cover_at(&t->t, (W - iw) / 2, (H - ih) / 2 - 20, iw, ih, t->aspect > 0 ? t->aspect : 16.0f / 9, 1, 0, TK_WHITE);
    else spinner(W / 2, H / 2, 48, MUTED);
    char c[96];
    snprintf(c, sizeof c, "%s \xC2\xB7 %d of %d", sdet.s.title, p->shot + 1, sdet.n_shots);
    ugfx_tnum(1);
    text_c(UI_FONT_BODY, W / 2.0f, H - 80, MUTED, c);
    ugfx_tnum(0);
    item(750, (W - iw) / 2, (H - ih) / 2 - 20, iw, ih, 0);
}

// ------------------------------------------------------------------ dialogs
// .ps-dialog: glass, radius-xl, shadow-panel; head (icon box + h2 + badge),
// body, optional choices, the actions footer in glass-deep. Fades and rises 16px.
static void draw_dialog(void)
{
    float t = bez((now_ms - dlg_t0) / (float)TK_MOTION_DIALOG);
    // Glass blur on: what is behind goes soft as well as dark (the scrim in the same pass)
    if (!ugfx_frost_screen_tint(t, ucol_a(TK_SCRIM, t))) ugfx_rect(0, 0, (float)W, (float)H, ucol_a(TK_SCRIM, t));
    ugfx_backdrop_dim(ucol_a(TK_SCRIM, t));           // the dialog's glass reuses the top bar's copy of the screen
    cur_zone = 2;
    if (dlg == DLG_JUMP_SYS) { draw_jump_dialog(); return; }
    if (dlg == DLG_ENGINE) { draw_engine_dialog(); return; }
    if (dlg == DLG_SAVER) { draw_saver_dialog(); return; }
    const char *title = "", *body = "", *step = 0, *note = 0, *box = 0;
    int icon = UI_ICON_INFO, danger_ico = 0, danger = 0, split = 0, choices = 0, srows = 0, addf = 0, pst = 0, sysb = 0;
    struct pin_store_identity pid;
    static char perr[96];
    ucol ic = INK;
    char b1[512], s1[32], t1[96];
    const char *btn[3] = { 0, 0, 0 };
    int style[3] = { BTN, BTN, BTN };
    float dw = 960;
    struct pin_account ac;
    pin_shell_account(&ac);
    switch (dlg) {
    case DLG_ADOPT_UPDATE:
        title="Update and attach to store?";icon=UI_ICON_UPDATE;dw=1080;
        snprintf(b1,sizeof b1,"Replace the local installation of %s (v%d) with %s (v%d) from %s? Future updates will come from this store. Suspended resume state may become incompatible. Snapshot files and ordinary saves will be kept.",
                 adopt_update.title,adopt_update.from,adopt_update.version_name,adopt_update.to,adopt_update.store_name);
        body=b1;btn[0]="Cancel";btn[1]="Update and attach";style[1]=BTN_PRIMARY;split=1;
        break;
    case DLG_MIGRATE_STOP:
        title = "Prepare the SD migration";
        body = "Background apps and music must stop before scanning. Your packages and saves stay installed. Quit any running or suspended game and finish transfers first. Nothing is erased during this check.";
        btn[0] = "Cancel"; btn[1] = "Stop apps and scan"; split = 1;
        break;
    case DLG_MIGRATE_PLAN:
        title = migration.state == PIN_MIGRATION_ERROR ? "Migration unavailable" : migration.state == PIN_MIGRATION_READY ? "Review the SD migration" : "Checking migration backups";
        step = "Step 1 of 2"; body = migration.message;
        if (migration.state == PIN_MIGRATION_READY) {
            snprintf(b1, sizeof b1, "Saves: kept. Suspended games: %s. Games/media: %s (%u of %u games). All other SD files will be erased. Keep the USB key for recovery.",
                migration.selected_flags & 1 ? "kept" : "NOT preserved", migration.selected_flags & 2 ? "copied" : "NOT preserved",
                migration.games_selected, migration.games_total);
            body = b1; btn[1] = "Continue";
            fmt_size(s1, sizeof s1, migration.card_sectors * 512);
            snprintf(t1, sizeof t1, "%s / %s SD. Keep the USB system key for recovery.", card_name(), s1);
            box = t1;
        }
        btn[0] = "Cancel"; split = 1;
        break;
    case DLG_MIGRATE_CONFIRM:
        title = "Erase and rebuild this SD card?"; step = "Step 2 of 2";
        body = "This erases the SD card after verifying the selected backups on the USB key. Keep both connected. After completion, power off before removing the USB key. An interruption requires a fresh review and confirmation.";
        btn[0] = "Cancel"; btn[1] = "Erase and migrate"; style[1] = BTN_DANGER; split = 1; danger = danger_ico = 1;
        break;
    case DLG_MIGRATE_RUN:
        title = migration.state == PIN_MIGRATION_DONE ? "Migration complete" : migration.state == PIN_MIGRATION_ERROR ? "Migration stopped" : "Moving the system to SD";
        body = migration.message;
        snprintf(b1, sizeof b1, "%u%% complete. Keep the USB system key and this SD card connected.", migration.progress / 10);
        box = b1;
        if (migration.state == PIN_MIGRATION_DONE || migration.state == PIN_MIGRATION_ERROR) btn[0] = "Close";
        break;
    case DLG_FOREIGN:                    // spec CardSetup
        icon = UI_ICON_CARD; ic = TK_RASPBERRY_LIGHT; dw = 1080;
        title = "This card isn\xE2\x80\x99t set up for games";
        fmt_size(s1, sizeof s1, sinfo.size_bytes);
        snprintf(b1, sizeof b1, "\xE2\x80\x9C%s\xE2\x80\x9D \xC2\xB7 %s \xC2\xB7 %s \xC2\xB7 has other files on it", card_name(), s1, fs_text(sinfo.fs));
        body = b1;
        choices = 1;
        note = "The card stays untouched until you choose.";
        btn[0] = "Not now"; style[0] = BTN_GLASS;
        break;
    case DLG_UNREADABLE:
        icon = UI_ICON_ALERT; ic = TK_WARNING;
        title = "This game card can\xE2\x80\x99t be read";
        body = "There\xE2\x80\x99s no FAT32 or exFAT volume on it. Formatting sets it up for games and erases what\xE2\x80\x99s on it.";
        btn[0] = "Not now"; btn[1] = "Format card"; style[1] = BTN_DANGER; split = 1;
        break;
    case DLG_FORMAT1:
        icon = UI_ICON_TRASH; danger_ico = danger = 1; step = "Step 1 of 2";
        snprintf(t1, sizeof t1, "Format \xE2\x80\x9C%s\xE2\x80\x9D?", card_name());
        title = t1;
        body = card_holds_system() ? "This erases the games partition, including games, saves, suspended games and other files. The system partition stays on this SD card." :
            "Formatting erases everything on this game card: installed games, saves and any other files.";
        btn[0] = "Cancel"; btn[1] = "Continue"; style[1] = BTN_DANGER; split = 1;
        break;
    case DLG_FORMAT2:                    // spec Settings (step 2)
        icon = UI_ICON_TRASH; danger_ico = danger = 1; step = "Step 2 of 2";
        snprintf(t1, sizeof t1, "Erase \xE2\x80\x9C%s\xE2\x80\x9D?", card_name());
        title = t1;
        snprintf(b1, sizeof b1, "Everything on this card will be deleted, including %d game%s and any local saves that aren\xE2\x80\x99t in the cloud. This can\xE2\x80\x99t be undone.",
                 ngames, ngames == 1 ? "" : "s");
        body = b1;
        if (card_holds_system()) body = "All games, local saves, suspended games and other files in the games partition will be deleted. The system partition stays. This cannot be undone.";
        if (ac.state == PIN_ACCT_SIGNED_IN) box = "Your cloud saves stay safe in your account.";
        btn[0] = "Cancel"; btn[1] = card_holds_system() ? "Erase games" : "Erase card"; style[1] = BTN_DANGER; split = 1;
        break;
    case DLG_PROGRESS:
        icon = UI_ICON_CARD; ic = TK_RASPBERRY_LIGHT;
        title = sinfo.busy_text[0] ? sinfo.busy_text : dlg_title;
        body = my_job == 3 ? "Installing games from the card\xE2\x80\x99s inbox folder." : "Keep the game card in until this is done.";
        break;
    case DLG_NEWER:
        icon = UI_ICON_ALERT; ic = TK_WARNING;
        title = "This card is from a newer system";
        body = "A newer version of pinstant set it up. You can play its games, but nothing on it can be installed or changed until this console is updated.";
        btn[0] = "OK";
        break;
    case DLG_CARD_ERROR:
        icon = UI_ICON_ALERT; danger_ico = 1;
        title = "Game card problem";
        snprintf(b1, sizeof b1, "%s Your progress up to the last save is safe.", sinfo.error[0] ? sinfo.error : "The game card stopped working.");
        body = b1;
        btn[0] = "OK";
        break;
    case DLG_LAUNCH_ERR:
    case DLG_INFO:
        icon = dlg == DLG_INFO ? UI_ICON_INFO : UI_ICON_ALERT; danger_ico = dlg != DLG_INFO;
        title = dlg_title; body = dlg_text;
        btn[0] = "OK";
        break;
    case DLG_STORE: {                    // one store: sign in/out, on/off, rename, remove
        const struct pin_store_info *st = &stores[dlg_store < nstores ? dlg_store : 0];
        icon = bridge_pkg(dlg_store) ? UI_ICON_LINK : UI_ICON_GLOBE; ic = TK_RASPBERRY_LIGHT;
        title = st->name;
        if (bridge_pkg(dlg_store)) snprintf(b1, sizeof b1, "Store Bridge \xC2\xB7 %s", bridge_pkg(dlg_store));
        else snprintf(b1, sizeof b1, "%s%s", st->url, st->is_default ? " \xC2\xB7 the default store. It can be turned off but not removed." : "");
        body = b1;
        srows = 1;
        btn[0] = "Close";
        break;
    }
    case DLG_APP:
        icon = UI_ICON_GEAR; ic = TK_RASPBERRY_LIGHT; dw = 1080;
        title = sto_title;
        {
            ui_app_usage_t u;
            if (sto_usage(sto_id, &u) == 0) {
                char x1[24], x2[24], x3[24];
                fmt_size(x1, sizeof x1, u.app_bytes); fmt_size(x2, sizeof x2, u.save_bytes); fmt_size(x3, sizeof x3, u.suspend_bytes);
                snprintf(b1, sizeof b1, "The game or app takes %s, its saves %s%s%s.", x1, x2, u.suspend_bytes ? ", its suspended state " : "",
                         u.suspend_bytes ? x3 : "");
            } else snprintf(b1, sizeof b1, "What to do with it on this console.");
        }
        body = b1;
        sysb = 1;
        btn[0] = "Close";
        break;
    case DLG_SAVES:                      // Cancel first, so it has the focus
        icon = UI_ICON_ALERT; ic = TK_WARNING; dw = 1080;
        title = dlg_title; body = dlg_text;
        btn[0] = "Cancel"; btn[1] = "Discard suspend"; btn[2] = "Resume anyway";
        break;
    case DLG_CLOUD: {                    // the same game suspended here and on another console
        char a[40], b[40];
        fmt_when(a, sizeof a, cf_cur.here_created);
        fmt_when(b, sizeof b, cf_cur.cloud_created);
        icon = UI_ICON_CLOUD_SYNC; ic = TK_RASPBERRY_LIGHT; dw = 1080;
        snprintf(t1, sizeof t1, "%s was suspended in two places", cf_cur.title[0] ? cf_cur.title : cf_cur.id);
        title = t1;
        snprintf(b1, sizeof b1, "Here on %s (%s) and on %s (%s). Which one do you want to keep? The other one is kept in the cloud for 7 days.",
                 cf_cur.here_name[0] ? cf_cur.here_name : "this console", a, cf_cur.cloud_name[0] ? cf_cur.cloud_name : "another console", b);
        body = b1;
        static char take[80];
        snprintf(take, sizeof take, "Take %.40s\xE2\x80\x99s", cf_cur.cloud_name[0] ? cf_cur.cloud_name : "the other one");
        btn[0] = "Decide later"; btn[1] = "Keep this console\xE2\x80\x99s"; btn[2] = take;
        break;
    }
    case DLG_SWITCH:                     // Cancel first, so it has the focus
        icon = UI_ICON_PAUSE; danger_ico = danger = 1;
        title = dlg_title; body = dlg_text;
        btn[0] = "Cancel"; btn[1] = sw_resume ? "Quit and continue" : "Quit and start";
        style[1] = BTN_DANGER; split = 1;
        break;
    case DLG_APP_CONFIRM:
        icon = UI_ICON_TRASH; danger_ico = danger = 1;
        title = dlg_title; body = dlg_text;
        btn[0] = "Cancel";
        btn[1] = sto_pending == 3 ? "Clear saves" : sto_pending == 4 ? "Delete it" : sto_pending >= 5 ? "Delete and uninstall" : "Uninstall";
        style[1] = BTN_DANGER; split = 1;
        break;
    case DLG_QR:
        icon = UI_ICON_LINK; ic = TK_RASPBERRY_LIGHT; dw = 1080;
        title = qr_label;
        body = 0;
        sysb = 1;
        btn[0] = "Close";
        break;
    case DLG_PHONE: {
        ui_upload_t u;
        memset(&u, 0, sizeof u);
        if (ui_phone_upload) ui_phone_upload->poll(&u);
        icon = UI_ICON_CAMERA; ic = TK_RASPBERRY_LIGHT; dw = 1080;
        title = "Send a picture from your phone";
        body = 0;
        sysb = 1;
        if (u.state == UI_UP_EXPIRED || u.state == UI_UP_FAILED) { btn[0] = "New code"; btn[1] = "Cancel"; }
        else btn[0] = "Cancel";
        break;
    }
    case DLG_APP_JOB:
        icon = UI_ICON_TRASH; ic = TK_RASPBERRY_LIGHT;
        title = dlg_title; body = dlg_text;
        sysb = 1;
        break;
    case DLG_VERSIONS:
        icon = UI_ICON_REFRESH; ic = TK_RASPBERRY_LIGHT; dw = 1080;
        title = "Dashboard version";
        body = "Pick the version this console starts. Picking an older one rolls back; your settings stay, because every version shares them.";
        sysb = 1;
        btn[0] = "Close";
        {
            struct pin_shell_version v;
            int nv = pin_shell_version_count(), pend = 0;
            for (int i = 0; i < nv; i++) if (pin_shell_version_get(i, &v) == 0 && v.active && !v.running && v.installed) pend = 1;
            if (pend) { btn[0] = "Later"; btn[1] = "Restart now"; style[1] = BTN_PRIMARY; split = 1; }
        }
        break;
    case DLG_REMOTE:
        icon = UI_ICON_CODE; ic = TK_WARNING; dw = 1080;
        title = "Developer mode";
        body = "For a console you develop on: PCs you pair can install and debug software with pinctl, and the store shows dev builds. Off by default.";
        sysb = 1;
        btn[0] = "Close";
        break;
#ifdef PIN_SHELL_HAS_DASHBOARDS
    case DLG_DASHBOARD:
        icon = UI_ICON_HOME; ic = TK_RASPBERRY_LIGHT;
        snprintf(t1, sizeof t1, "Make %s your default?", chosen_dash.title);
        title = t1;
        body = "This dashboard will open now and at startup. You can switch back in Settings > System.";
        btn[0] = "Cancel"; btn[1] = "Make default"; style[1] = BTN_PRIMARY;
        break;
#endif
    case DLG_STORE_REMOVE:
        icon = UI_ICON_TRASH; danger_ico = danger = 1;
        snprintf(t1, sizeof t1, "Remove \xE2\x80\x9C%s\xE2\x80\x9D?", stores[dlg_store < nstores ? dlg_store : 0].name);
        title = t1;
        body = "Its games stay on your game card and keep working, but they won\xE2\x80\x99t get updates and their saves won\xE2\x80\x99t sync.";
        btn[0] = "Cancel"; btn[1] = "Remove"; style[1] = BTN_DANGER; split = 1;
        break;
    case DLG_ADD_STORE:
        icon = UI_ICON_PLUS; ic = TK_RASPBERRY_LIGHT; dw = 1080;
        title = "Add a store";
        body = "Type the store\xE2\x80\x99s address, like http://store.example:8095. pinstant checks who it is before adding it.";
        addf = 1;
        if (probing) {
            int rr = pin_shell_store_identity(add_url, &pid);
            pst = rr == 0 ? 2 : rr == 1 ? 1 : -1;
            if (pst == -1) snprintf(perr, sizeof perr, "%s", pin_shell_store_error()[0] ? pin_shell_store_error() : "No pinstant store answered at that address.");
            if (pst == 2 && pid.already_added) { pst = -1; snprintf(perr, sizeof perr, "%s is already on your list.", pid.name); }
        }
        if (adding) {
            int rr = pin_shell_store_add(add_url, 0);
            if (rr == 0) { toast(TO_OK, UI_ICON_CHECK, "Store added", "Its games now show in the Store"); adding = probing = 0; text_active = 0; stores_gen_seen = 0xFFFFFFFFu; store_apply_filter(); close_dlg(); return; }
            if (rr < 0) { adding = 0; pst = -1; snprintf(perr, sizeof perr, "%s", pin_shell_store_error()[0] ? pin_shell_store_error() : "The store couldn\xE2\x80\x99t be added."); }
        }
        btn[0] = "Cancel"; btn[1] = adding ? "Adding\xE2\x80\xA6" : pst == 2 ? "Add store" : "Check"; style[1] = BTN_PRIMARY;
        split = 1;
        break;
    case DLG_DUO:
        icon = UI_ICON_GAMEPAD;
        title = "Play Duo";
        body = ui_duo_ready && ui_duo_ready()
             ? "Player 2 connected. Choose a mode for two players on this screen. Home opens the menu for both players."
             : "Player 2, press A to join. Assign a controller to Player 2 in Devices. You can also connect after starting.";
        btn[0] = "Cancel"; btn[1] = "Co-op"; btn[2] = "Deathmatch";
        style[1] = BTN_PRIMARY;
        break;
    case DLG_DEVMODE:
        icon = UI_ICON_CODE; ic = TK_WARNING;
        title = dev_want ? "Turn on developer mode?" : "Turn off developer mode?";
        body = dev_want ? "PCs on your network that you pair can control this console: screenshots, input and installing software. "
                          "The store also shows dev builds that haven\xE2\x80\x99t been reviewed. Turn it on only on a console you develop on."
                        : "PCs can\xE2\x80\x99t connect and dev builds disappear from the store. Installed dev builds stay and keep working.";
        btn[0] = "Cancel"; btn[1] = dev_want ? "Turn on" : "Turn off"; split = 1;
        break;
    case DLG_PSET:
        icon = UI_ICON_ALERT; ic = TK_WARNING;
        title = pps_ask.label;
        body = pps_ask.warning;
        btn[0] = "Cancel"; btn[1] = "Change it"; split = 1;
        break;
    case DLG_SIGNOUT:
        icon = UI_ICON_USER;
        title = "Sign out?";
        body = "Games on your game card keep working offline. Your library and saves come back when you sign in again.";
        btn[0] = "Cancel"; btn[1] = "Sign out"; split = 1;
        break;
    }
    int nb = 0;
    while (nb < 3 && btn[nb]) nb++;

    // measure
    dw = fminf(dw, W - 48);
    float pad = H < 760 ? 24 : 56, cw = dw - 2 * pad;
    float head_w = cw - 64 - TK_SPACE_3 - (step ? 170 : 0);
    int tl = ugfx_text_lines(UI_FONT_DIALOG, title, head_w, 2);
    float head_h = fmaxf(64, tl * ugfx_line(UI_FONT_DIALOG));
    int bl = ugfx_text_lines(UI_FONT_BODY_LG, body, cw, 5);
    float h = pad + head_h + 20 + bl * ugfx_line(UI_FONT_BODY_LG);
    if (box) h += 24 + 68;
    if (choices) h += 32 + 200;
    if (dlg == DLG_PROGRESS) h += 32 + 22;
    // DLG_STORE: up to four action rows (or the rename field)
    int nsr = 0;
    const char *sr_main[4], *sr_small[4];
    int sr_icon[4], sr_act[4];
    ucol sr_col[4];
    if (srows && rename_on) h += 32 + 56;
    else if (srows) {
        const struct pin_store_info *st = &stores[dlg_store < nstores ? dlg_store : 0];
        static char sm0[96];
        int is_bridge = bridge_pkg(dlg_store < nstores ? dlg_store : 0) != 0;      // no account, no rename, and it leaves by being uninstalled
        if (st->enabled && !is_bridge) {
            snprintf(sm0, sizeof sm0, st->signed_in ? "Signed in%s%s \xC2\xB7 its games keep working offline" : "Get games from it and sync their saves",
                     st->signed_in && st->user_name[0] ? " as " : "", st->signed_in ? st->user_name : "");
            sr_main[nsr] = st->signed_in ? "Sign out" : "Sign in"; sr_small[nsr] = sm0;
            sr_icon[nsr] = st->signed_in ? UI_ICON_POWER : UI_ICON_USER_PLUS; sr_col[nsr] = INK; sr_act[nsr++] = st->signed_in ? 1 : 0;
        }
        sr_main[nsr] = st->enabled ? "Turn off" : "Turn on";
        sr_small[nsr] = st->enabled ? "The Store stops showing it. Its games stay installed and playable." : "Show its games in the Store again";
        sr_icon[nsr] = UI_ICON_POWER; sr_col[nsr] = INK; sr_act[nsr++] = 2;
        if (is_bridge) {
            sr_main[nsr] = "Uninstall"; sr_small[nsr] = "Removes the bridge. Games you got through it stay, without updates";
            sr_icon[nsr] = UI_ICON_TRASH; sr_col[nsr] = TK_ERROR; sr_act[nsr++] = 5;
        } else {
        sr_main[nsr] = "Rename"; sr_small[nsr] = "The name it has on this console";
        sr_icon[nsr] = UI_ICON_KEYBOARD; sr_col[nsr] = INK; sr_act[nsr++] = 3;
        }
        if (!st->is_default && !is_bridge) {
            sr_main[nsr] = "Remove"; sr_small[nsr] = "Its games keep working but get no updates";
            sr_icon[nsr] = UI_ICON_TRASH; sr_col[nsr] = TK_ERROR; sr_act[nsr++] = 4;
        }
        h += 32 + nsr * (80 + 10) - 10;
    }
    if (sysb) h += sys_dlg_body(0, 0, 0, cw, &nsr);
    if (addf) {
        h += 32 + 56;                                    // the address field
        if (pst == 1 || pst == -1) h += 24 + 32;          // checking / why it failed
        if (pst == 2) h += 24 + 196 + 16 + 68;            // who it is + the not-reviewed warning
    }
    float act_h = nb ? 32 + 72 + 32 : 56;
    h += (nb ? 56 : 0) + act_h;
    float dx = (W - dw) / 2, dy = (H - h) / 2 + (1 - t) * TK_MOTION_DIALOG_RISE;

    ugfx_set_alpha(t);
    ugfx_glow(dx, dy + TK_SHADOW_PANEL_Y, dw, h, TK_RADIUS_XL, TK_SHADOW_PANEL_BLUR / 2.0f, TK_SHADOW_PANEL_COLOR);
    // blurred glass: the dialog shows the copy of the screen the top bar took (one copy fewer a frame)
    ugfx_surface(dx, dy, dw, h, TK_RADIUS_XL, USURF_DIALOG, GLASS);
    if (!ugfx_glass()) ugfx_rrect_line(dx, dy, dw, h, TK_RADIUS_XL, 1, 0x1AFFFFFFu);
    float x = dx + pad, y = dy + pad;
    if (danger_ico) icon_box(x, y, 64, TK_RADIUS_MD, ucol_a(TK_ERROR, 0.16f), icon, 36, TK_ERROR);
    else icon_box(x, y, 64, TK_RADIUS_MD, TK_SLATE, icon, 36, ic);
    ugfx_text_wrap(UI_FONT_DIALOG, x + 64 + TK_SPACE_3, y + (head_h - tl * ugfx_line(UI_FONT_DIALOG)) / 2, INK, title, head_w, 2);
    if (step) {
        badge_t b = { BD_DANGER, UI_ICON_ALERT, step };
        badge(x + cw - badge_w(&b), y + 15, &b);
    }
    y += head_h + 20;
    ugfx_text_wrap(UI_FONT_BODY_LG, x, y, MUTED, body, cw, 5);
    y += bl * ugfx_line(UI_FONT_BODY_LG);
    if (box) {
        y += 24;
        ugfx_rrect(x, y, cw, 68, TK_RADIUS_MD, TK_GRAPHITE);
        ugfx_icon(UI_ICON_CLOUD_CHECK, x + 22, y + 22, 24, TK_SUCCESS);
        ugfx_text(UI_FONT_BODY, x + 22 + 24 + 14, vc(UI_FONT_BODY, y, 68), MUTED, box);
        y += 68;
    }
    int clicked = -1;
    if (choices) {
        // .ps-dialog-choices: two .ps-choice cards; the safe one is focused first
        y += 32;
        float chw = (cw - TK_SPACE_4) / 2, chh = 200;
        static const char *cb[2] = { "Use this card", "Format card" };
        static const char *cs_[2] = { "Keeps your files and adds a games folder. You can play from it straight away.",
                                      "Erases everything on the card and sets it up fresh. You\xE2\x80\x99ll be asked to confirm." };
        if (!focus) focus = ID_BTN(10);
        for (int i = 0; i < 2; i++) {
            float cx = x + i * (chw + TK_SPACE_4);
            int f = focusable(ID_BTN(10 + i), cx, y, chw, chh, TK_RADIUS_LG, 0);
            ugfx_rrect(cx, y, chw, chh, TK_RADIUS_LG, TK_GRAPHITE);
            ugfx_icon(i ? UI_ICON_TRASH : UI_ICON_CHECK, cx + 28, y + 30, 48, i ? TK_ERROR : TK_SUCCESS);
            ugfx_text(UI_FONT_TITLE_3, cx + 28 + 48 + 20, y + 28, i ? TK_ERROR : INK, cb[i]);
            ugfx_text_wrap(UI_FONT_BODY, cx + 28 + 48 + 20, y + 28 + 38 + 4, MUTED, cs_[i], chw - 28 - 48 - 20 - 28, 4);
            fx_end();
            if (f == 2) clicked = 10 + i;
        }
        y += chh;
    }
    // a text field: the store address / a store's new name
    float fld_y = 0;
    char *fld = addf ? add_url : srows && rename_on ? rename_buf : 0;
    if (fld) {
        y += 32;
        fld_y = y;
        int ff = focusable(ID_BTN(30), x, y, cw, 56, 28, 0);
        if (!focus) focus = ID_BTN(30);
        int on = text_active && txt_buf == fld;
        ugfx_rrect(x, y, cw, 56, 28, TK_GRAPHITE);
        ugfx_rrect_line(x, y, cw, 56, 28, 2, on ? TK_RASPBERRY_LIGHT : TK_SLATE);
        ugfx_icon(addf ? UI_ICON_LINK : UI_ICON_KEYBOARD, x + 20, y + 16, 24, MUTED);
        const char *ph = fld[0] ? fld : on ? "" : addf ? "Press Enter to type the address" : "Press Enter to type a name";
        float qw = ugfx_text_fit(UI_FONT_BODY, x + 58, vc(UI_FONT_BODY, y, 56), fld[0] ? INK : MUTED, ph, cw - 80);
        if (on && ((now_ms / 500) & 1)) ugfx_rect(x + 60 + (fld[0] ? qw : 0), y + 14, 2, 28, TK_RASPBERRY_LIGHT);
        fx_end();
        if (ff == 2) { txt_esc = 0; text_active = 1; txt_buf = fld; txt_cap = addf ? (int)sizeof add_url : (int)sizeof rename_buf; }
        if (!ff && on) text_active = 0;
        static int fld_was_on;
        if (fld_was_on && !on) {                       // typing ended (Enter / Esc / focus moved)
            if (rename_on) clicked = 21;               // rename
            else if (addf && fld[0]) { probing = 0; pst = 0; if (!txt_esc) clicked = 1; }   // check the (new) address
        }
        fld_was_on = text_active && txt_buf == fld;
        y += 56;
        if (addf && (pst == 1 || pst == -1)) {
            y += 24;
            if (pst == 1) { spinner(x + 14, y + 16, 24, MUTED); ugfx_text(UI_FONT_BODY, x + 40, vc(UI_FONT_BODY, y, 32), MUTED, "Checking the address\xE2\x80\xA6"); }
            else { ugfx_icon(UI_ICON_ALERT, x, y + 4, 24, TK_ERROR); ugfx_text_fit(UI_FONT_BODY, x + 36, vc(UI_FONT_BODY, y, 32), TK_ERROR, perr, cw - 36); }
            y += 32;
        }
        if (addf && pst == 2) {
            // who it is (from GET /api/v1/store), then the trust warning (7a)
            y += 24;
            ugfx_rrect(x, y, cw, 196, TK_RADIUS_LG, TK_GRAPHITE);
            icon_box(x + 28, y + 28, 72, TK_RADIUS_MD, ucol_a(TK_RASPBERRY_LIGHT, 0.16f), UI_ICON_GLOBE, 36, TK_RASPBERRY_LIGHT);
            float tx = x + 28 + 72 + 24, tw = cw - (tx - x) - 28;
            ugfx_text_fit(UI_FONT_TITLE_3, tx, y + 24, INK, pid.name, tw);
            char who[200];
            snprintf(who, sizeof who, "%s%s%s", pid.operator_name[0] ? "Run by " : "", pid.operator_name, pid.operator_name[0] ? " \xC2\xB7 " : "");
            strncat(who, pid.url, sizeof who - strlen(who) - 1);
            ugfx_text_fit(UI_FONT_META, tx, y + 24 + 40, MUTED, who, tw);
            ugfx_text_wrap(UI_FONT_BODY, tx, y + 24 + 40 + 34, INK, pid.description[0] ? pid.description : "No description.", tw, 2);
            y += 196 + 16;
            ugfx_rrect(x, y, cw, 68, TK_RADIUS_MD, ucol_a(TK_WARNING, 0.12f));
            ugfx_icon(UI_ICON_ALERT, x + 22, y + 22, 24, TK_WARNING);
            ugfx_text_fit(UI_FONT_BODY, x + 22 + 24 + 14, vc(UI_FONT_BODY, y, 68), INK,
                          "pinstant hasn\xE2\x80\x99t reviewed this store or its games. Only add stores you trust.", cw - 22 - 24 - 14 - 22);
            y += 68;
        }
    }
    (void)fld_y;
    if (srows && !rename_on) {
        y += 32;
        if (!focus) focus = ID_BTN(20);
        for (int i = 0; i < nsr; i++) {
            if (row(ID_BTN(20 + i), x, y, cw, 80, sr_icon[i], sr_col[i], sr_main[i], sr_col[i], sr_small[i], 0) == 2) clicked = 100 + sr_act[i];
            y += 80 + 10;
        }
    }
    if (sysb) y += sys_dlg_body(1, x, y, cw, &clicked);
    if (dlg == DLG_PROGRESS) {
        int pr = pin_shell_job_progress();
        y += 32;
        bar(x, y, cw - 100, 22, pr < 0 ? 0 : pr, BAR_BRAND);
        char pc[16];
        snprintf(pc, sizeof pc, "%d%%", pr < 0 ? 0 : pr / 10);
        ugfx_tnum(1);
        text_r(UI_FONT_TILE, x + cw, y - 6, INK, pc);
        ugfx_tnum(0);
        item(ID_BTN(9), dx, dy, dw, h, 0);              // holds the focus while the job runs
    }
    // actions footer (glass-deep, a hairline on top; tinted on danger dialogs)
    float fy = dy + h - act_h;
    if (nb) {
        ugfx_clip((int)dx, (int)fy, (int)dw, (int)(act_h + 1));
        ugfx_rrect(dx, fy - TK_RADIUS_XL, dw, act_h + TK_RADIUS_XL, TK_RADIUS_XL, TK_GLASS_DEEP);
        if (danger) ugfx_rrect(dx, fy - TK_RADIUS_XL, dw, act_h + TK_RADIUS_XL, TK_RADIUS_XL, 0x14F06464u);
        ugfx_rect(dx, fy, dw, 1, 0x0FFFFFFFu);
        ugfx_noclip();
        float by = fy + 32;
        if (note) {
            ugfx_icon(UI_ICON_INFO, x, by + 24, 24, MUTED);
            ugfx_text(UI_FONT_BODY, x + 36, vc(UI_FONT_BODY, by, 72), MUTED, note);
        }
        if (!focus) focus = ID_BTN(0);                  // Cancel / Not now / OK first
        if (split && nb == 2) {
            if (button_ex(ID_BTN(0), x, by, 240, btn[0], -1, style[0], 0) == 2) clicked = 0;
            float w1 = fmaxf(240, btn_w(btn[1], -1, 0));
            if (button_ex(ID_BTN(1), x + cw - w1, by, 240, btn[1], -1, style[1], 0) == 2) clicked = 1;
        } else {
            float bx = x + cw;
            for (int i = nb - 1; i >= 0; i--) {
                float bw = fmaxf(240, btn_w(btn[i], -1, 0));
                bx -= bw;
                if (button_ex(ID_BTN(i), bx, by, 240, btn[i], -1, style[i], 0) == 2) clicked = i;
                bx -= TK_SPACE_6;
            }
        }
    }
    if (danger) ugfx_rrect_line(dx - 3, dy - 3, dw + 6, h + 6, TK_RADIUS_XL + 3, 3, ucol_a(TK_ERROR, t));
    cur_zone = 1;
    ugfx_set_alpha(1);
    if (clicked < 0) return;
    switch (dlg) {
    case DLG_ADOPT_UPDATE:
        close_dlg();
        if(clicked==1){
            int r=pin_shell_store_adopt_update(adopt_update.store,adopt_update.store_id,adopt_update.id,adopt_update.from,adopt_update.to);
            if(!r)toast(TO_INFO,UI_ICON_DOWNLOAD,"Updating",adopt_update.title);
            else toast(TO_WARN,UI_ICON_ALERT,"Update not started","The store or local version changed. Review the details and try again.");
        }
        break;
    case DLG_MIGRATE_STOP:
        close_dlg();
        if (clicked == 1) {
            migration.size = sizeof migration;
            int r = pin_shell_migration_plan ? pin_shell_migration_plan(3, &migration) : -2;
            if (!r) open_dlg(DLG_MIGRATE_PLAN);
            else {
                snprintf(dlg_title, sizeof dlg_title, "Migration unavailable");
                snprintf(dlg_text, sizeof dlg_text, "Keep the USB system key connected. Quit active apps and transfers, then try again. This kernel may need an update.");
                open_dlg(DLG_INFO);
            }
        }
        break;
    case DLG_MIGRATE_PLAN:
        if (clicked == 1 && migration.state == PIN_MIGRATION_READY) { close_dlg(); open_dlg(DLG_MIGRATE_CONFIRM); }
        else { if (pin_shell_migration_plan) pin_shell_migration_plan(PIN_MIGRATION_CANCEL, &migration); close_dlg(); }
        break;
    case DLG_MIGRATE_CONFIRM:
        if (clicked == 1 && pin_shell_migration_start && !pin_shell_migration_start(migration.confirm_token, migration.selected_flags)) {
            close_dlg(); open_dlg(DLG_MIGRATE_RUN);
        } else {
            close_dlg();
            if (pin_shell_migration_plan) pin_shell_migration_plan(PIN_MIGRATION_CANCEL, &migration);
            if (clicked == 1) toast(TO_WARN, UI_ICON_ALERT, "Migration could not start", "Review the card and backups again");
        }
        break;
    case DLG_MIGRATE_RUN:
        close_dlg();
        break;
    case DLG_FOREIGN:
        if (clicked == 10) {
            if (pin_shell_card_adopt() == 0) { my_job = 2; snprintf(dlg_title, sizeof dlg_title, "Setting up the card\xE2\x80\xA6"); close_dlg(); open_dlg(DLG_PROGRESS); }
            else close_dlg();
        } else if (clicked == 11) { close_dlg(); open_dlg(DLG_FORMAT1); }
        else close_dlg();
        break;
    case DLG_UNREADABLE:
        if (clicked == 1) { close_dlg(); open_dlg(DLG_FORMAT1); } else close_dlg();
        break;
    case DLG_FORMAT1:
        if (clicked == 1) { close_dlg(); open_dlg(DLG_FORMAT2); } else close_dlg();
        break;
    case DLG_FORMAT2:
        if (clicked == 1) {
            close_dlg();
            if (pin_shell_card_format() == 0) { my_job = 1; snprintf(dlg_title, sizeof dlg_title, "Formatting the card\xE2\x80\xA6"); open_dlg(DLG_PROGRESS); }
            else {
                snprintf(dlg_title, sizeof dlg_title, "The card wasn\xE2\x80\x99t formatted");
                snprintf(dlg_text, sizeof dlg_text, "%s", sinfo.error[0] ? sinfo.error : "It\xE2\x80\x99s busy or was removed. Nothing was erased.");
                open_dlg(DLG_INFO);
            }
        } else close_dlg();
        break;
    case DLG_DUO:
        close_dlg();
        if (clicked == 1 || clicked == 2) launch_mode(game_index(duo_id), clicked);
        break;
    case DLG_DEVMODE:
        if (clicked == 1) {
            if (pin_shell_remote_set_enabled(dev_want) != 0) toast(TO_WARN, UI_ICON_ALERT, "Developer mode isn\xE2\x80\x99t available on this console yet", 0);
            else {
                toast(dev_want ? TO_WARN : TO_INFO, UI_ICON_CODE, dev_want ? "Developer mode is on" : "Developer mode is off",
                      dev_want ? "Dev builds now show in the store" : "Paired PCs can\xE2\x80\x99t connect");
                store_apply_filter();                             // dev builds come and go at once
            }
        }
        open_dlg(DLG_REMOTE);                                     // back to the page under it
        break;
    case DLG_PSET:
        close_dlg();
        if (clicked == 1) pps_confirmed();
        break;
    case DLG_SIGNOUT:
        if (clicked == 1) { pin_shell_sign_out(); toast(TO_INFO, UI_ICON_USER, "Signed out", "Your games still work offline"); }
        close_dlg();
        break;
    case DLG_STORE: {
        int i = dlg_store;
        if (i < 0 || i >= nstores) { close_dlg(); break; }
        char m[96];
        if (clicked == 100) { signin_store = i; close_dlg(); push_page(PG_SIGNIN, 0); }
        else if (clicked == 101) {
            pin_shell_store_sign_out(i);
            stores_gen_seen = 0xFFFFFFFFu;
            snprintf(m, sizeof m, "Signed out of %s", stores[i].name);
            toast(TO_INFO, UI_ICON_USER, m, "Its games still work offline");
        } else if (clicked == 102) {
            int on = !stores[i].enabled;
            pin_shell_store_set_enabled(i, on);
            stores_gen_seen = 0xFFFFFFFFu;
            store_apply_filter();
            snprintf(m, sizeof m, "%s is %s", stores[i].name, on ? "on" : "off");
            toast(TO_INFO, UI_ICON_GLOBE, m, on ? "Its games show in the Store" : "Its games stay installed and playable");
        } else if (clicked == 103) {
            rename_on = 1;
            snprintf(rename_buf, sizeof rename_buf, "%s", stores[i].name);
            text_active = 1; txt_buf = rename_buf; txt_cap = sizeof rename_buf;
            focus = ID_BTN(30);
        } else if (clicked == 104) { close_dlg(); dlg_store = i; open_dlg(DLG_STORE_REMOVE); }
        else if (clicked == 105) {                      // a bridge: its entry goes when its package is uninstalled (Storage)
            const char *bp = bridge_pkg(i);
            int k = -1;
            for (int a = 0; bp && a < ninst; a++) if (!strcmp(inst[a].id, bp)) k = a;
            close_dlg();
            if (k >= 0) open_app_dlg(k);
            else toast(TO_INFO, UI_ICON_ALERT, "It can\xE2\x80\x99t be uninstalled right now", "Put its game card in and try again");
        }
        else if (clicked == 21) {
            if (rename_buf[0] && strcmp(rename_buf, stores[i].name)) {
                pin_shell_store_rename(i, rename_buf); stores_gen_seen = 0xFFFFFFFFu;
                toast(TO_OK, UI_ICON_CHECK, "Store renamed", rename_buf);
            }
            rename_on = 0;
            focus = 0;
        } else if (clicked == 0) { if (rename_on) { rename_on = 0; text_active = 0; focus = 0; } else close_dlg(); }
        break;
    }
    case DLG_VERSIONS:
        if (clicked == 200 || clicked == 201) {
            if (pin_shell_version_set_follow_latest(clicked == 201) != 0) toast(TO_WARN, UI_ICON_ALERT, "This console can\xE2\x80\x99t change dashboard versions yet", 0);
            else toast(TO_INFO, UI_ICON_REFRESH, clicked == 201 ? "Always using the latest dashboard" : "Dashboard updates are up to you", 0);
        } else if (clicked >= 300) {
            struct pin_shell_version v;
            if (pin_shell_version_get(clicked - 300, &v) == 0 && !v.pinned) {
                char m[80];
                if (pin_shell_version_pin(v.version) == 0) {
                    snprintf(m, sizeof m, "Dashboard %s is pinned", v.version);
                    toast(TO_OK, UI_ICON_CHECK, m, v.running ? "It keeps starting, even when there\xE2\x80\x99s a newer one" :
                          v.installed ? "It starts next time" : "It starts next time, once it\xE2\x80\x99s downloaded");
                } else toast(TO_WARN, UI_ICON_ALERT, "That version can\xE2\x80\x99t be used", 0);
            }
        } else if (clicked == 1) { close_dlg(); pin_shell_restart_shell(); }
        else if (clicked == 0) close_dlg();
        break;
    case DLG_APP:
        if (clicked >= 500 && clicked < 520) {
            int a = clicked - 500;
            close_dlg();
            if (a == 7) { sto_run(7); break; }
            if (a == 8) { open_details(sto_id); break; }
            ui_app_usage_t u;
            int ur = sto_usage(sto_id, &u);
            int has_susp = (ur == 0 && u.suspend_bytes) || (susp.present && !strcmp(susp.id, sto_id));
            sto_pending = (a == 1 || a == 2) && has_susp ? a + 4 : a;     // 5/6: the suspended game goes first
            switch (sto_pending) {
            case 1: snprintf(dlg_title, sizeof dlg_title, "Uninstall %s?", sto_title);
                    snprintf(dlg_text, sizeof dlg_text, "Its saves stay on this console, so you can pick up again if you install it again."); break;
            case 2: snprintf(dlg_title, sizeof dlg_title, "Uninstall %s and delete its saves?", sto_title);
                    snprintf(dlg_text, sizeof dlg_text, "Its saves on this console are deleted too. Saves in the cloud stay."); break;
            case 3: snprintf(dlg_title, sizeof dlg_title, "Clear the saves of %s?", sto_title);
                    snprintf(dlg_text, sizeof dlg_text, "It starts fresh next time. Saves in the cloud aren\xE2\x80\x99t touched."); break;
            case 4: snprintf(dlg_title, sizeof dlg_title, "Delete the suspended %s?", sto_title);
                    snprintf(dlg_text, sizeof dlg_text, "Any progress since its last save is lost."); break;
            default: snprintf(dlg_title, sizeof dlg_title, "%s is suspended", sto_title);
                    snprintf(dlg_text, sizeof dlg_text, "Delete the suspended game first? Any progress since its last save is lost. Then it\xE2\x80\x99s uninstalled%s.",
                             sto_pending == 6 ? " with its saves" : ""); break;
            }
            open_dlg(DLG_APP_CONFIRM);
        } else close_dlg();
        break;
    case DLG_SAVES: {
        close_dlg();
        char id[65], title[64];
        snprintf(id, sizeof id, "%s", sw_id);
        snprintf(title, sizeof title, "%s", sw_title);
        if (clicked == 2) { snprintf(saves_ok_id, sizeof saves_ok_id, "%s", id); resume_id(id, title); }
        else if (clicked == 1) {                 // the snapshot goes (a game in RAM is closed without its save window), then a fresh start
            int r = ui_susp_calls && ui_susp_calls->del ? ui_susp_calls->del(id) : -1;
            susl_refresh(1);
            games_gen_seen = 0xFFFFFFFFu;
            int gi = game_index(id);
            if (r != 0 || susp_of(id)) toast(TO_WARN, UI_ICON_ALERT, "The suspend wasn\xE2\x80\x99t discarded", "Try again in a moment.");
            else if (gi >= 0) launch_game(gi);
        }
        break;
    }
    case DLG_CLOUD:
        close_dlg();
        if ((clicked == 1 || clicked == 2) && ui_cloud && ui_cloud->resolve) {
            int keep = clicked == 1 ? UI_CLOUD_KEEP_HERE : UI_CLOUD_KEEP_CLOUD;
            if (ui_cloud->resolve(cf_cur.id, keep) == 0) {
                snprintf(cl_wait, sizeof cl_wait, "%s", cf_cur.id);
                cl_keep = keep;
                toast(TO_INFO, UI_ICON_CLOUD_SYNC, cf_cur.title[0] ? cf_cur.title : cf_cur.id,
                      keep == UI_CLOUD_KEEP_HERE ? "Sending this console\xE2\x80\x99s to the cloud" : "Getting the other one");
            } else toast(TO_WARN, UI_ICON_ALERT, "The cloud is busy", "Try again in a moment.");
        }
        break;
    case DLG_SWITCH:
        close_dlg();
        if (clicked == 1 && sw_resume) {         // quit the game in RAM (its save window), then continue sw_id
            int q = pin_shell_quit_suspended();
            susl_refresh(1);
            if (q != 0 || susp_ram()) {
                snd(PIN_SHELL_SOUND_ERROR);
                snprintf(dlg_title, sizeof dlg_title, "%s didn\xE2\x80\x99t continue", sw_title);
                snprintf(dlg_text, sizeof dlg_text, "The other game didn\xE2\x80\x99t quit. Try again in a moment.");
                open_dlg(DLG_LAUNCH_ERR);
                break;
            }
            resume_id(sw_id, sw_title);
        } else if (clicked == 1) {
            if (!ui_launch_quit_ok) {
                snprintf(dlg_title, sizeof dlg_title, "%s didn\xE2\x80\x99t start", sw_title);
                snprintf(dlg_text, sizeof dlg_text, "Quit the other game from Home first, then try again.");
                open_dlg(DLG_LAUNCH_ERR);
                break;
            }
            snd(PIN_SHELL_SOUND_LAUNCH);
            hand_over();
            int r = handed_back(ui_launch_quit_ok(sw_id));    // returns if it failed (or, resident, when the game is done)
            if (r >= 0) { games_gen_seen = 0xFFFFFFFFu; break; }
            games_gen_seen = 0xFFFFFFFFu;
            snd(PIN_SHELL_SOUND_ERROR);
            snprintf(dlg_title, sizeof dlg_title, "%s didn\xE2\x80\x99t start", sw_title);
            snprintf(dlg_text, sizeof dlg_text, r == UI_E_NOSUSPEND ? "The other game didn\xE2\x80\x99t quit. Try again in a moment." : "%s", pin_shell_launch_error());
            open_dlg(DLG_LAUNCH_ERR);
        }
        break;
    case DLG_APP_CONFIRM:
        close_dlg();
        if (clicked == 1) sto_run(sto_pending);
        break;
    case DLG_PHONE: {
        ui_upload_t u;
        memset(&u, 0, sizeof u);
        if (ui_phone_upload) ui_phone_upload->poll(&u);
        int retry = u.state == UI_UP_EXPIRED || u.state == UI_UP_FAILED;
        if (clicked == 700) {                // the picture arrived: use it
            phone_active = 0;
            close_dlg();
            snprintf(bg_name, sizeof bg_name, "%s", dlg_text);
            bg_kind = BG_PICTURE;
            bg_shader[0] = 0;
            nbg_thumb = -1;                  // list the pictures again
            theme_save();
            toast(TO_OK, UI_ICON_CHECK, "Picture added", "It\xE2\x80\x99s your background now");
        } else if (clicked == 0 && retry) ui_phone_upload->start();
        else { phone_cancel(); close_dlg(); }
        break;
    }
    case DLG_APP_JOB:
        if (clicked == 602) {
            if (strncmp(dlg_title, "Moving", 6)) saver_removed(sto_id);
            close_dlg();
            games_gen_seen = 0xFFFFFFFFu;
            char m[96];
            snprintf(m, sizeof m, "%s %s", !strncmp(dlg_title, "Moving", 6) ? "Moved" : "Uninstalled", sto_title);
            toast(TO_OK, UI_ICON_CHECK, m, 0);
        } else if (clicked == 603) {
            ui_job_t j;
            memset(&j, 0, sizeof j);
            if (ui_storage && ui_storage->job) ui_storage->job(&j);
            close_dlg();
            games_gen_seen = 0xFFFFFFFFu;
            snprintf(dlg_title, sizeof dlg_title, "That didn\xE2\x80\x99t finish");
            snprintf(dlg_text, sizeof dlg_text, "%s", j.error[0] ? j.error : "Something went wrong. Nothing else was changed.");
            open_dlg(DLG_INFO);
        }
        break;
    case DLG_REMOTE:
        if (clicked == 200 || clicked == 201) {                   // the toggle: ask first
            if (pin_shell_devmode_forced() == 1) toast(TO_INFO, UI_ICON_CODE, "Developer mode stays on", "Forced on by system/devmode on the key");
            else { dev_want = clicked == 201; open_dlg(DLG_DEVMODE); }
        } else if (clicked >= 300) {
            struct pin_remote_pc pc;
            if (pin_shell_remote_pc(clicked - 300, &pc) == 0 && pin_shell_remote_revoke(pc.id) == 0) {
                char m[96];
                snprintf(m, sizeof m, "%s can\xE2\x80\x99t connect any more", pc.name[0] ? pc.name : "That PC");
                toast(TO_INFO, UI_ICON_TRASH, "Revoked", m);
            }
        } else if (clicked == 0) close_dlg();
        break;
#ifdef PIN_SHELL_HAS_DASHBOARDS
    case DLG_DASHBOARD:
        close_dlg();
        if (clicked == 1) {
            if (!pin_shell_dashboard_select(chosen_dash.id)) pin_shell_restart_shell();
            else toast(TO_WARN, UI_ICON_ALERT, "Could not switch dashboards", "Check the system drive and wait for downloads to finish");
        }
        break;
#endif
    case DLG_STORE_REMOVE:
        if (clicked == 1 && dlg_store > 0 && dlg_store < nstores) {
            char m[96];
            snprintf(m, sizeof m, "Removed %s", stores[dlg_store].name);
            pin_shell_store_remove(dlg_store);
            stores_gen_seen = 0xFFFFFFFFu;
            store_apply_filter();
            toast(TO_INFO, UI_ICON_TRASH, m, "Its games stay on your game card");
        }
        close_dlg();
        break;
    case DLG_ADD_STORE:
        if (clicked == 1 && pst == 2) adding = 1;
        else if (clicked == 1 && !adding) {
            if (add_url[0]) { text_active = 0; probing = 1; pin_shell_store_identity(add_url, &pid); focus = ID_BTN(1); }
            else { text_active = 1; txt_buf = add_url; txt_cap = sizeof add_url; focus = ID_BTN(30); }
        } else if (clicked == 0) { text_active = 0; probing = adding = 0; close_dlg(); }
        break;
    default:
        close_dlg();
        break;
    }
}

// DLG_VERSIONS / DLG_REMOTE content: returns its height; with draw, also
// draws it at x,y and reports picks through *clicked (>= 200).
static float sys_dlg_body(int draw, float x, float y, float cw, int *clicked)
{
    float y0 = y;
    char a[96], b[200];
    if (dlg == DLG_VERSIONS) {
        int latest = pin_shell_version_follow_latest();
        y += 32;
        if (draw) {
            if (!focus) focus = ID_BTN(40);
            if (toggle_row(ID_BTN(40), x, y, cw, 88, "Always use the latest",
                           "New versions start as soon as they\xE2\x80\x99re downloaded", &latest)) *clicked = 200 + latest;
        }
        y += 88 + 10;
        int nv = pin_shell_version_count(), pr = pin_shell_version_progress();
        int maxv = pin_shell_version_remove && nv > 1 ? 3 : 4;     // with Keep / Remove below: three, so the dialog keeps its margins
        for (int i = 0; i < nv && i < maxv; i++) {
            struct pin_shell_version v;
            if (pin_shell_version_get(i, &v)) continue;
            if (draw) {
                char when[48] = "", sz[24];
                if (v.released) fmt_when(when, sizeof when, v.released);
                fmt_size(sz, sizeof sz, v.size_bytes);
                // its own number (the build name, e.g. a date, can be the same for several)
                if (v.number > 0) snprintf(a, sizeof a, "Version %ld%s", v.number, v.running ? " \xC2\xB7 running now" : "");
                else snprintf(a, sizeof a, "%s%s", v.version, v.running ? " \xC2\xB7 running now" : "");
                if (v.active && !v.running && pr >= 0) snprintf(b, sizeof b, "Downloading\xE2\x80\xA6 %d%%", pr / 10);
                else snprintf(b, sizeof b, "%s%s%s%s%s%s%s", v.number > 0 && v.name[0] ? v.name : "", v.number > 0 && v.name[0] ? " \xC2\xB7 " : "",
                              v.installed ? "Installed" : "In the store \xC2\xB7 ", v.installed ? "" : sz,
                              when[0] ? " \xC2\xB7 " : "", when, v.notes[0] ? " \xC2\xB7 " : "");
                if (v.notes[0] && !(v.active && !v.running && pr >= 0)) strncat(b, v.notes, sizeof b - strlen(b) - 1);
                const char *val = v.pinned ? "Pinned" : v.active && !v.running ? "Next start" : v.active ? "Active" : 0;
                if (row(ID_BTN(41 + i), x, y, cw, 80, v.installed ? UI_ICON_CHECK : UI_ICON_DOWNLOAD, v.installed ? TK_SUCCESS : MUTED,
                        a, INK, b, val) == 2) *clicked = 300 + i;
            }
            y += 80 + 10;
        }
        if (nv > maxv) {
            if (draw) {
                snprintf(b, sizeof b, "and %d older", nv - maxv);
                ugfx_text(UI_FONT_META, x + 4, y, MUTED, b);
            }
            y += 30;
        }
        if (pin_shell_version_remove && nv > 1) {
            static const char *keepv[] = { "All", "Previous only", "None" };
            uint64_t fb = 0;
            int nr = prune_versions(2, 0, &fb);
            if (draw) {
                int k = keep_vers;
                if (choice_row_ex(ID_BTN(48), x, y, cw, 88, "Keep older versions",
                                  k == 0 ? "Every version stays on the system key" : k == 1 ? "The one before this, to go back to" : "Only the one running",
                                  keepv, 3, &k, 1)) { keep_vers = k; prefs_save(); versions_policy(); }
            }
            y += 88 + 10;
            if (nr) {
                static long armed;                      // press twice: removing can't be undone
                if (draw) {
                    char sz[24];
                    fmt_size(sz, sizeof sz, fb);
                    int on = now_ms < armed;
                    if (on) snprintf(b, sizeof b, "Press again to remove %d version%s", nr, nr == 1 ? "" : "s");
                    else if (fb) snprintf(b, sizeof b, "Remove older versions (frees %s)", sz);
                    else snprintf(b, sizeof b, "Remove %d older version%s", nr, nr == 1 ? "" : "s");   // size unknown (libpinshell says 0)
                    if (button(ID_BTN(49), x, y, b, UI_ICON_TRASH, on ? BTN_DANGER : BTN_GLASS) == 2) {
                        if (!on) armed = now_ms + 4000;
                        else {
                            armed = 0;
                            int n = prune_versions(2, 1, 0);
                            if (fb) snprintf(b, sizeof b, "%d removed \xC2\xB7 %s freed", n, sz);
                            else snprintf(b, sizeof b, "%d removed", n);
                            toast(TO_OK, UI_ICON_CHECK, "Older versions removed", b);
                        }
                    }
                }
                y += 72;
            }
        }
        if (!nv) {
            if (draw) row(0, x, y, cw, 80, UI_ICON_INFO, MUTED, "No other versions yet", MUTED,
                          pin_shell_versions_state() == PIN_STORE_LOADING ? "Asking the store\xE2\x80\xA6" : "The store has no other versions of this dashboard", 0);
            y += 80 + 10;
        }
        y -= 10;
    } else if (dlg == DLG_REMOTE) {
        struct pin_remote_info ri;
        pin_shell_remote(&ri);
        int on = ri.enabled;
        y += 32;
        if (draw) {
            if (!focus) focus = ID_BTN(40);
            int forced = pin_shell_devmode_forced() == 1;
            if (forced) on = 1;
            if (toggle_row(ID_BTN(40), x, y, cw, 88, "Developer mode",
                           forced ? "On \xC2\xB7 forced on by system/devmode on the key" : ri.enabled ? (ri.listening ? "On" : "Starting\xE2\x80\xA6") : "Off", &on))
                *clicked = 200 + on;
            if (forced) ugfx_rrect(x + cw - 28 - 88, y + 20, 88, 48, 24, ucol_a(TK_CARBON, 0.5f));   // the switch looks disabled
        }
        y += 88;
        // the warning: always shown (README: say what it allows, plainly)
        y += 16;
        if (draw) {
            ugfx_rrect(x, y, cw, 68, TK_RADIUS_MD, ucol_a(TK_WARNING, 0.12f));
            ugfx_icon(UI_ICON_ALERT, x + 22, y + 22, 24, TK_WARNING);
            ugfx_text_fit(UI_FONT_BODY, x + 60, vc(UI_FONT_BODY, y, 68), INK,
                          "Paired PCs can control this console. Dev builds may be unreviewed.", cw - 82);
        }
        y += 68;
        if (ri.enabled) {                       // only with developer mode on
            y += 24;
            if (draw) {
                devb_load();
                int keep = devb.keep;
                if (toggle_row(ID_BTN(45), x, y, cw, 88, "Keep developer builds",
                               "Don\xE2\x80\x99t auto-update a PC-installed OS or dashboard from the store", &keep)) {
                    if (devb_set_keep(keep) != 0) toast(TO_WARN, UI_ICON_ALERT, "Couldn\xE2\x80\x99t change it", "Saving the setting failed");
                }
            }
            y += 88;
        }
        if (ri.enabled) {
            y += 24;
            if (draw) {
                ugfx_rrect(x, y, cw, 176, TK_RADIUS_LG, TK_GRAPHITE);
                ugfx_text(UI_FONT_META, x + 32, y + 24, MUTED, "Pairing code");
                {   // the 128px code face overflowed this 176px card on hardware: the 48px dialog face, digits spaced out
                    char sp[16];
                    const char *pc = ri.pairing_code[0] ? ri.pairing_code : "-";
                    int k = 0;
                    for (int i = 0; pc[i] && k < (int)sizeof sp - 2; i++) { if (i) sp[k++] = ' '; sp[k++] = pc[i]; }
                    sp[k] = 0;
                    ugfx_tnum(1);
                    ugfx_text(UI_FONT_DIALOG, x + 32, y + 24 + 44, INK, sp);
                    ugfx_tnum(0);
                }
                snprintf(b, sizeof b, "On your PC: pinctl pair %s%s%d", ri.ip[0] ? ri.ip : "", ri.ip[0] ? ":" : "port ", ri.port ? ri.port : 7800);
                text_r(UI_FONT_BODY, x + cw - 32, y + 24, MUTED, b);
                if (ri.code_expires_s > 0) {
                    snprintf(a, sizeof a, "New code in %d:%02d", ri.code_expires_s / 60, ri.code_expires_s % 60);
                    ugfx_tnum(1);
                    text_r(UI_FONT_META, x + cw - 32, y + 24 + 40, MUTED, a);
                    ugfx_tnum(0);
                }
            }
            y += 176;
            for (int i = 0; i < ri.n_paired && i < 4; i++) {
                struct pin_remote_pc pc;
                if (pin_shell_remote_pc(i, &pc)) continue;
                y += 10;
                if (draw) {
                    char when[48] = "";
                    if (pc.last_seen) fmt_when(when, sizeof when, pc.last_seen);
                    snprintf(b, sizeof b, "Paired%s%s", when[0] ? " \xC2\xB7 last used " : "", when);
                    if (row(ID_BTN(41 + i), x, y, cw, 80, UI_ICON_TV, INK, pc.name[0] ? pc.name : pc.id, INK, b, "Revoke") == 2) *clicked = 300 + i;
                }
                y += 80;
            }
        }
    }
    if (dlg == DLG_APP) {
        ui_app_usage_t u;
        int ur = sto_usage(sto_id, &u);
        int has_susp = (ur == 0 && u.suspend_bytes) || (susp.present && !strcmp(susp.id, sto_id));
        const ui_storage_t *s = ui_storage;
        struct { const char *m, *sm; int icon, act, ok; ucol col; } r[6];
        int n = 0;
        r[n++] = (typeof(r[0])){ "Uninstall", "Keeps its saves, so you can pick up again later", UI_ICON_TRASH, 1, s && s->uninstall, INK };
        r[n++] = (typeof(r[0])){ "Uninstall and delete its saves", "Removes everything it stored on this console", UI_ICON_TRASH, 2, s && s->uninstall, TK_ERROR };
        if (ur != 0 || u.save_bytes) r[n++] = (typeof(r[0])){ "Clear saves", "Starts it fresh. Cloud saves aren\xE2\x80\x99t touched", UI_ICON_REFRESH, 3, s && s->clear_saves, INK };
        if (has_susp) r[n++] = (typeof(r[0])){ "Delete the suspended game", "Frees the space its frozen state takes", UI_ICON_PAUSE, 4, s && s->clear_suspend, INK };
        if (sto_move_to >= 0) r[n++] = (typeof(r[0])){ "Move", sto_move_label, UI_ICON_DOWNLOAD, 7, s && s->move, INK };
        if (sto_dlg_details) r[n++] = (typeof(r[0])){ "Details", "Its page: what it is, version, licence and links", UI_ICON_INFO, 8, 1, INK };
        y += 32;
        if (draw && !focus) focus = ID_BTN(60);
        for (int i = 0; i < n; i++) {
            if (draw && row(ID_BTN(60 + i), x, y, cw, 80, r[i].icon, r[i].ok ? r[i].col : MUTED, r[i].m, r[i].ok ? r[i].col : MUTED,
                            r[i].ok ? r[i].sm : "Coming soon", 0) == 2 && r[i].ok)
                *clicked = 500 + r[i].act;
            y += 80 + 10;
        }
        y -= 10;
    }
    if (dlg == DLG_QR) {                 // a web link: the code, what to do, the address in text
        float qs = 440, tx = x + qs + 48, tw = cw - qs - 48;
        y += 24;
        if (draw) {
            draw_qr(qr_url, x, y, qs);
            ugfx_text(UI_FONT_TITLE_3, tx, y + 8, INK, "Scan to open on your phone");
            float ty = y + 8 + 56;
            ty += ugfx_text_wrap(UI_FONT_BODY, tx, ty, MUTED, "Point your phone\xE2\x80\x99s camera at the code. "
                                 "This console has no web browser yet, so links open on another device.", tw, 4) * ugfx_line(UI_FONT_BODY) + 28;
            ugfx_text(UI_FONT_META, tx, ty, MUTED, "Or type the address");
            url_lines(1, UI_FONT_META_BOLD, tx, ty + 34, INK, qr_url, tw, 7);
        }
        y += qs;
    }
    if (dlg == DLG_PHONE) {
        ui_upload_t u;
        memset(&u, 0, sizeof u);
        if (ui_phone_upload) ui_phone_upload->poll(&u);
        float qs = 300, tx = x + qs + 40, tw = cw - qs - 40;
        y += 24;
        if (draw) {
            if (u.state == UI_UP_WAITING && u.url[0]) draw_qr(u.url, x, y, qs);
            else {
                ugfx_rrect(x, y, qs, qs, TK_RADIUS_MD, TK_GRAPHITE);
                int ico = u.state == UI_UP_DONE ? UI_ICON_CHECK : u.state == UI_UP_FAILED || u.state == UI_UP_EXPIRED ? UI_ICON_ALERT : UI_ICON_CLOUD_SYNC;
                ugfx_icon(ico, x + qs / 2 - 32, y + qs / 2 - 32, 64, u.state == UI_UP_FAILED ? TK_WARNING : MUTED);
            }
            float ty = y;
            if (u.state == UI_UP_WAITING) {
                static const char *steps[3] = { "Point your phone\xE2\x80\x99s camera at the code.",
                                                "Sign in with the account this console uses.",
                                                "Choose a photo and tap Upload. It appears here." };
                for (int i = 0; i < 3; i++) {
                    char n[4];
                    snprintf(n, sizeof n, "%d", i + 1);
                    ugfx_circle(tx + 18, ty + 18, 18, TK_RASPBERRY_SOFT);
                    text_c(UI_FONT_META_BOLD, tx + 18, vc(UI_FONT_META_BOLD, ty, 36), INK, n);
                    ty += 36 + 6 + 24 * (ugfx_text_wrap(UI_FONT_BODY, tx + 52, ty + 2, INK, steps[i], tw - 52, 2) - 1) + 18;
                }
                ty += 10;
                ugfx_text_fit(UI_FONT_META, tx, ty, MUTED, u.url, tw);
                snprintf(b, sizeof b, "The code works for %d:%02d more", u.expires_s / 60, u.expires_s % 60);
                ugfx_tnum(1);
                ugfx_text(UI_FONT_META_BOLD, tx, ty + 34, u.expires_s < 60 ? TK_WARNING : INK, b);
                ugfx_tnum(0);
            } else {
                const char *t1 = u.state == UI_UP_RECEIVING ? "Receiving your picture\xE2\x80\xA6" :
                                 u.state == UI_UP_EXPIRED ? "That code ran out" :
                                 u.state == UI_UP_FAILED ? "That didn\xE2\x80\x99t work" :
                                 u.state == UI_UP_DONE ? "Got it" : "Getting a code\xE2\x80\xA6";
                const char *t2 = u.state == UI_UP_RECEIVING ? "It\xE2\x80\x99s on its way from the store." :
                                 u.state == UI_UP_EXPIRED ? "Codes last 10 minutes. Get a new one to try again." :
                                 u.state == UI_UP_FAILED ? (u.error[0] ? u.error : "Check the network and try again.") :
                                 u.state == UI_UP_DONE ? "" : "This takes a moment.";
                ugfx_text(UI_FONT_TITLE_3, tx, ty, INK, t1);
                ugfx_text_wrap(UI_FONT_BODY, tx, ty + 48, MUTED, t2, tw, 3);
                if (u.state == UI_UP_RECEIVING) bar(tx, ty + 120, tw, 14, u.progress < 0 ? 0 : u.progress, BAR_BRAND);
            }
            if (u.state == UI_UP_DONE) {
                *clicked = 700;
                snprintf(b, sizeof b, "%s", u.name);
                snprintf(dlg_text, sizeof dlg_text, "%s", u.name);
            }
        }
        y += qs;
    }
    if (dlg == DLG_APP_JOB) {
        ui_job_t j;
        memset(&j, 0, sizeof j);
        if (ui_storage && ui_storage->job) ui_storage->job(&j);
        y += 32;
        if (draw) {
            int pr = j.progress < 0 ? 0 : j.progress;
            bar(x, y, cw - 100, 22, pr, BAR_BRAND);
            snprintf(a, sizeof a, "%d%%", pr / 10);
            ugfx_tnum(1);
            text_r(UI_FONT_TILE, x + cw, y - 6, INK, a);
            ugfx_tnum(0);
            if (j.state == 2 || j.state == 3) {
                *clicked = 600 + j.state;
                snprintf(b, sizeof b, "%s", j.error);
            }
        }
        y += 22;
    }
    return y - y0;
}

// Cloud suspends: conflicts (every 2 s, and when the background upload
// stops on one), each prompted once per session on Home; our resolve's end.
static void cloud_frame(void)
{
    if (!ui_cloud) return;
    ui_cloud_info_t ci;
    memset(&ci, 0, sizeof ci);
    if (ui_cloud->info) ui_cloud->info(&ci);
    static int last_state, last_op;
    static char last_id[72];
    int fresh = ci.state == UI_CLOUD_CONFLICT && last_state != UI_CLOUD_CONFLICT;
    // the cloud did something (a list, an upload, a download: also the automatic ones): both lists may differ
    if (ci.state != last_state || ci.op != last_op || strcmp(ci.id, last_id)) scan_due |= 3;
    last_state = ci.state; last_op = ci.op;
    snprintf(last_id, sizeof last_id, "%s", ci.id);
    // (a lazy shell reads the card on a worker: asked for here, taken from memory when in)
    static unsigned cfl_gen = ~0u;
    static int cfl_lazy;
    if (ui_cloud->conflicts && scan_now(cfl_t, 2, fresh || cfl_t < 0)) {
        scan_due &= ~2;
        cfl_t = now_ms;
        cfl_lazy = ui_cloud->rescan && ui_cloud->scan_gen && ui_cloud->rescan();
        if (!cfl_lazy) {
            int n = ui_cloud->conflicts(cfl, 8);
            ncfl = n < 0 ? 0 : n > 8 ? 8 : n;
        }
    }
    if (cfl_lazy && ui_cloud->scan_gen() != cfl_gen) {
        cfl_gen = ui_cloud->scan_gen();
        int n = ui_cloud->conflicts(cfl, 8);
        ncfl = n < 0 ? 0 : n > 8 ? 8 : n;
    }
    // (again after what may have made a new suspend: the library then looks at
    // the card at once instead of at its next half minute. Not after the
    // cloud's own changes: a failed automatic upload must wait its minute.)
    if (ui_cloud->set_auto && (!cloud_auto_sent || (scan_due & 4))) { ui_cloud->set_auto(cloud_auto); cloud_auto_sent = 1; }
    scan_due &= ~4;
    // the list: from memory every 2 s; from the network at the start and every 5 min on Home
    if (ui_cloud->list && now_ms - ccl_t >= 2000) {
        ccl_t = now_ms;
        int n = ui_cloud->list(ccl, 16);
        nccl = n < 0 ? 0 : n > 16 ? 16 : n;
        if (n < 0 && ccl_net_t > 0 && now_ms - ccl_net_t > 30000) ccl_net_t = -1000000;   // never got one: ask again
    }
    if (ui_cloud->refresh && ci.state != UI_CLOUD_BUSY && !cc_phase && (screen == SCR_HOME || ccl_net_t < 0) && now_ms - ccl_net_t >= 300000) {
        ccl_net_t = now_ms;
        ui_cloud->refresh();
    }
    if (cc_phase == 1 && ci.state != UI_CLOUD_BUSY) cc_phase = 2;
    else if (cc_phase == 2) {
        if (ui_cloud->download(cc_id) == 0) cc_phase = 3;                   // (saves first, in slices: info.saves)
        else {
            int gi = game_index(cc_id);
            snd(PIN_SHELL_SOUND_ERROR);
            toast(TO_WARN, UI_ICON_CLOUD_OFF, gi >= 0 ? games[gi].title : cc_id, "The cloud can\xE2\x80\x99t be reached. Try again later");
            cc_phase = 0; cc_id[0] = 0;
        }
    } else if (cc_phase == 3 && !strcmp(ci.id, cc_id) && ci.op == UI_CLOUD_OP_DOWNLOAD && (ci.state == UI_CLOUD_DONE || ci.state == UI_CLOUD_FAILED)) {
        if (ci.state == UI_CLOUD_DONE) cc_phase = 4;
        else {
            int gi = game_index(cc_id);
            snd(PIN_SHELL_SOUND_ERROR);
            snprintf(dlg_title, sizeof dlg_title, "%s didn\xE2\x80\x99t come down", gi >= 0 ? games[gi].title : cc_id);
            snprintf(dlg_text, sizeof dlg_text, "%s", ci.error[0] ? ci.error : "The cloud couldn\xE2\x80\x99t be reached. Try again later.");
            if (dlg == DLG_NONE) open_dlg(DLG_INFO);
            cc_phase = 0; cc_id[0] = 0;
        }
        ccl_t = -100000;                                                   // read the list again
    }
    if (cc_phase == 4 && dlg == DLG_NONE && !text_active) {                // it's on the card: resume it
        char id[72], t[64];
        int gi = game_index(cc_id);
        snprintf(id, sizeof id, "%s", cc_id);
        snprintf(t, sizeof t, "%s", gi >= 0 ? games[gi].title : cc_id);
        cc_phase = 0; cc_id[0] = 0;
        susl_refresh(1);
        snprintf(home_sel, sizeof home_sel, "%s", id);
        resume_id(id, t);
    }
    if (cl_wait[0] && !strcmp(ci.id, cl_wait) && (ci.state == UI_CLOUD_DONE || ci.state == UI_CLOUD_FAILED)) {
        int gi = game_index(cl_wait);
        const char *t = gi >= 0 ? games[gi].title : cl_wait;
        if (ci.state == UI_CLOUD_DONE)
            toast(TO_OK, UI_ICON_CLOUD_CHECK, t, cl_keep == UI_CLOUD_KEEP_HERE ? "This console\xE2\x80\x99s suspend is in the cloud" : "The other console\xE2\x80\x99s suspend is on this card");
        else {
            snd(PIN_SHELL_SOUND_ERROR);
            snprintf(dlg_title, sizeof dlg_title, "%s wasn\xE2\x80\x99t settled", t);
            snprintf(dlg_text, sizeof dlg_text, "%s", ci.error[0] ? ci.error : "The cloud couldn\xE2\x80\x99t be reached. Try again later.");
            if (dlg == DLG_NONE) open_dlg(DLG_INFO);
        }
        cl_wait[0] = 0;
        cfl_t = -100000;                             // read the conflicts again
        susl_refresh(1);
        games_gen_seen = 0xFFFFFFFFu;
    }
    // one prompt per conflict per session, on Home with nothing else open
    if (dlg != DLG_NONE || text_active || screen != SCR_HOME || top_page() || cl_wait[0] || cc_phase) return;
    for (int i = 0; i < ncfl; i++) {
        int asked = 0;
        for (int k = 0; k < ncfl_asked; k++) asked |= !strcmp(cfl_asked[k], cfl[i].id);
        if (asked) continue;
        if (ncfl_asked < 8) snprintf(cfl_asked[ncfl_asked++], sizeof cfl_asked[0], "%s", cfl[i].id);
        cf_cur = cfl[i];
        open_dlg(DLG_CLOUD);
        return;
    }
}

// Card state changes -> toasts / dialogs.
static void card_events(void)
{
    uint32_t g = pin_shell_card_generation();
    pin_shell_card_info(&sinfo);
    {   // what can change the suspended games (and with them the conflicts) while we run
        static struct pin_suspended was;
        static uint32_t apps_seen = 0xFFFFFFFFu;
        uint32_t ag = pin_shell_apps_generation();
        pin_shell_suspended(&susp);
        if (g != st_gen_seen || ag != apps_seen || susp.present != was.present || strcmp(susp.id, was.id)) scan_due |= 7;
        apps_seen = ag;
        was = susp;
    }
    susl_refresh(0);
    cloud_frame();
    if (g == st_gen_seen) return;
    st_gen_seen = g;
    int s = sinfo.state, p = st_prev;
    st_prev = s;
    // Small packages install inside one poll: no frame saw the card busy, so
    // the state went ready -> ready and only the generation moved. That is
    // still the end of the job we started (the dialog stayed up until a restart).
    int inbox_done = my_job == 3 && dlg == DLG_PROGRESS && s == PIN_CARD_READY;
    if (s == p && !inbox_done) return;
    if (s == PIN_CARD_NONE) {
        if (p >= 0 && p != PIN_CARD_NONE) toast(TO_WARN, UI_ICON_CARD_MISSING, "Game card removed", "Your progress up to the last save is safe");
        if (dlg == DLG_FOREIGN || dlg == DLG_UNREADABLE || dlg == DLG_FORMAT1 || dlg == DLG_FORMAT2 ||
            dlg == DLG_NEWER || dlg == DLG_CARD_ERROR || dlg == DLG_PROGRESS) close_dlg();
        my_job = 0;
        return;
    }
    if (s == PIN_CARD_BUSY) return;
    if (my_job && dlg == DLG_PROGRESS) {
        close_dlg();
        if (s == PIN_CARD_READY)
            toast(TO_OK, UI_ICON_CHECK, my_job == 3 ? "Games installed" : "Game card ready", card_name());
        else if (s == PIN_CARD_ERROR || s == PIN_CARD_UNREADABLE) {
            snprintf(dlg_title, sizeof dlg_title, "%s", my_job == 1 ? "Formatting didn\xE2\x80\x99t finish" : my_job == 2 ? "The card wasn\xE2\x80\x99t set up" : "Installing didn\xE2\x80\x99t finish");
            snprintf(dlg_text, sizeof dlg_text, "%s", sinfo.error[0] ? sinfo.error : "The game card reported an error.");
            open_dlg(DLG_INFO);
        }
        my_job = 0;
        return;
    }
    if (s == PIN_CARD_READY && p == PIN_CARD_NONE) {
        char b[80];
        int n = pin_shell_app_count();
        snprintf(b, sizeof b, "%s \xC2\xB7 %d game%s", card_name(), n, n == 1 ? "" : "s");
        toast(TO_OK, UI_ICON_CARD, "Game card inserted", b);
    }
    if (dlg != DLG_NONE && dlg != DLG_FOREIGN && dlg != DLG_UNREADABLE && dlg != DLG_NEWER && dlg != DLG_CARD_ERROR) return;
    if (dlg != DLG_NONE) close_dlg();
    if (s == PIN_CARD_FOREIGN) open_dlg(DLG_FOREIGN);
    else if (s == PIN_CARD_UNREADABLE) open_dlg(DLG_UNREADABLE);
    else if (s == PIN_CARD_NEWER) open_dlg(DLG_NEWER);
    else if (s == PIN_CARD_ERROR) open_dlg(DLG_CARD_ERROR);
}

// ------------------------------------------------------------------ toasts
// .ps-toast: 520 wide, glass, radius-lg, shadow-panel, top right (right 96, top 150).
static void draw_toasts(void)
{
    float y = 150;
    long in_ms = TK_MOTION_TOAST_IN, hold = TK_MOTION_TOAST_HOLD;
    for (int i = 0; i < ntoasts; i++) {
        toast_t *t = &toasts[i];
        long age = now_ms - t->t0;
        if (age > in_ms + hold + in_ms) {
            for (int j = i; j + 1 < ntoasts; j++) toasts[j] = toasts[j + 1];
            ntoasts--; i--;
            continue;
        }
        float k = fminf(bez(age / (float)in_ms), 1 - bez((age - in_ms - hold) / (float)in_ms));
        float tw = 520, th = 92;
        float x = W - SX - tw + (1 - k) * 80;
        ugfx_set_alpha(k);
        ugfx_glow(x, y + TK_SHADOW_PANEL_Y, tw, th, TK_RADIUS_LG, TK_SHADOW_PANEL_BLUR / 2.0f, TK_SHADOW_PANEL_COLOR);
        ugfx_surface(x, y, tw, th, TK_RADIUS_LG, USURF_TOAST, GLASS);
        if (!ugfx_glass()) ugfx_rrect_line(x, y, tw, th, TK_RADIUS_LG, 1, 0x14FFFFFFu);
        ucol bg = t->kind == TO_OK ? TK_SUCCESS : t->kind == TO_WARN ? TK_ERROR : TK_SLATE;
        ucol fg = t->kind == TO_INFO ? INK : TK_ON_STATUS;
        icon_box(x + 24, y + 18, 56, TK_RADIUS_MD, bg, t->icon, 28, fg);
        float tx = x + 24 + 56 + 18, mw = tw - (tx - x) - 24;
        if (t->sub[0]) {
            ugfx_text_fit(UI_FONT_LABEL, tx, y + 18 + 1, INK, t->title, mw);
            ugfx_text_fit(UI_FONT_META, tx, y + 18 + 30, MUTED, t->sub, mw);
        } else ugfx_text_fit(UI_FONT_LABEL, tx, vc(UI_FONT_LABEL, y, th), INK, t->title, mw);
        ugfx_set_alpha(1);
        y += (th + 16) * k;
    }
}

// ------------------------------------------------------------------ perf line
static void draw_perf(const ui_input_t *in)
{
    char b[256];
    snprintf(b, sizeof b, "ui cpu %.2f ms  frame %.2f ms (%.1f fps)  items %d  %s", perf_cpu_ms, perf_frame_ms,
             perf_frame_ms > 0 ? 1000.0 / perf_frame_ms : 0.0, nit, in && in->perf_extra ? in->perf_extra : "");
    ugfx_tnum(1);
    float w = ugfx_text_w(UI_FONT_CAPTION, b);
    ugfx_rect(W - w - 28, 126, w + 20, 28, 0xC0000000u);      // right, under the top bar (the log is bottom left)
    ugfx_text(UI_FONT_CAPTION, W - w - 18, 128, 0xFF7CFC9Au, b);
    ugfx_tnum(0);
}

// ------------------------------------------------------------------ mouse
// The item under the pointer: in a dialog only its own (zone 2); else tabs
// first, then content between the top bar and the hints; the smallest wins.
static int hit_item(float x, float y)
{
    int best = 0, modal = dlg != DLG_NONE;
    float ba = 1e30f;
    for (int i = 0; i < npit; i++) {
        const item_t *o = &pit[i];
        if (!o->id || (modal ? o->zone != 2 : o->zone == 2)) continue;
        if (x < o->x || y < o->y || x >= o->x + o->w || y >= o->y + o->h) continue;
        if (!modal && o->zone == 1 && (y < CONTENT_TOP || y >= HINT_Y)) continue;
        if (o->clipped && (x < o->clip[0] || y < o->clip[1] ||
            x >= o->clip[0] + o->clip[2] || y >= o->clip[1] + o->clip[3])) continue;
        float a = o->w * o->h + (o->zone == 0 ? 0 : 1e8f);
        if (a < ba) { ba = a; best = o->id; }
    }
    return best;
}
static int zone_of(int id) { const item_t *o = find_item(pit, npit, id); return o ? o->zone : -1; }
// The pointer and an air mouse (a hand-held gyro pointer never holds still):
// - hovering never moves the focus: the item under the pointer gets a light
//   outline of its own (ptr_hover), the focus stays where keys put it;
// - a key or D-pad press puts the pointer to sleep (hidden, no outline). A
//   click wakes it, or a deliberate sweep: more than PTR_WAKE_PX within
//   PTR_WAKE_MS. Hand tremor does neither;
// - no real move (PTR_STILL_PX from where it last rested) for 5 s: asleep too.
#define PTR_WAKE_PX  80.0f
#define PTR_WAKE_MS  300
#define PTR_STILL_PX 12.0f
static int ptr_hover;                    // item under the awake pointer (0 = none)
static int ptr_asleep = 1;
static float wake_x, wake_y, rest_x, rest_y;
static long wake_t = -100000;
static void ptr_sleep(void) { ptr_asleep = 1; ptr_hover = 0; wake_x = ptr_x; wake_y = ptr_y; wake_t = now_ms; }
static void ptr_wake(void) { ptr_asleep = 0; rest_x = ptr_x; rest_y = ptr_y; ptr_t = now_ms; }
static float ptr_dist2(float x, float y) { return (ptr_x - x) * (ptr_x - x) + (ptr_y - y) * (ptr_y - y); }
// Mouse input -> pointer, hover and the actions it stands for (UIK_* bits).
// Returns -1 when it handled the frame itself (a click on a tab).
static int mouse_input(const ui_input_t *in, unsigned keys)
{
    static int wheel_acc, pan_acc;
    static long wheel_t, wheel_last;
    ptr_click = 0;
    if (!in) return 0;
    ptr_held = in->mouse_held;
    if (keys) { scroll_hold = 0; ptr_sleep(); }       // a key or button: the focus is the keyboard's, the pointer goes
    int moved = in->mouse_dx || in->mouse_dy;
    ptr_os = in->pointer_os;
    if (ptr_os) {                                     // the kernel's pointer: position and visibility are its
        moved = in->pointer_visible && (((float)in->pointer_x * W / output_w) != ptr_x || ((float)in->pointer_y * H / output_h) != ptr_y || !ptr_on);
        ptr_x = ((float)in->pointer_x * W / output_w);
        ptr_y = ((float)in->pointer_y * H / output_h);
        ptr_on = in->pointer_visible;
    } else if (moved) {
        // a little acceleration: slow moves stay precise, flicks cross the screen
        float d = sqrtf((float)(in->mouse_dx * in->mouse_dx + in->mouse_dy * in->mouse_dy));
        float g = 1.0f + clampf((d - 4) / 12.0f, 0, 1.5f);
        ptr_x = clampf(ptr_x + in->mouse_dx * g * W / output_w, 0, (float)W - 1);
        ptr_y = clampf(ptr_y + in->mouse_dy * g * H / output_h, 0, (float)H - 1);
    }
    (void)moved;
    if (in->mouse_down) ptr_wake();                   // a click: the mouse is in use
    else if (ptr_asleep && !keys) {                   // a sweep wakes it, tremor does not
        if (now_ms - wake_t > PTR_WAKE_MS) { wake_x = ptr_x; wake_y = ptr_y; wake_t = now_ms; }
        else if (ptr_dist2(wake_x, wake_y) > PTR_WAKE_PX * PTR_WAKE_PX) ptr_wake();
    } else if (!ptr_asleep) {
        if (ptr_dist2(rest_x, rest_y) > PTR_STILL_PX * PTR_STILL_PX) { rest_x = ptr_x; rest_y = ptr_y; ptr_t = now_ms; }
        else if (now_ms - ptr_t > 5000) ptr_sleep();  // no real move for 5 s
    }
    if (!ptr_os) ptr_on = !ptr_asleep;                // (the kernel's pointer shows and hides by itself)
    ptr_hover = !ptr_asleep && !text_active ? hit_item(ptr_x, ptr_y) : 0;
    unsigned out = 0;
    if (in->mouse_down & 1) {
        int h = hit_item(ptr_x, ptr_y);
        if (text_active) { text_active = 0; search_dirty = 1; }
        scroll_hold = 0;
        if (h && dlg == DLG_NONE && zone_of(h) == 0) {           // a tab: that screen (its pages close)
            int s = h - ID_TAB(0);
            if (s != screen) go_screen(s);
            else while (npages) pop_page();
            focus = h;
            return -1;
        }
        if (h) { focus = h; ptr_click = 1; out |= UIK_OK; }
        else if (dlg == DLG_NONE && top_page() && top_page()->type == PG_SHOT) out |= UIK_OK;
    }
    if (in->mouse_down & 2) out |= UIK_BACK;
    // The wheel: one step per click, at most one every 70 ms, so a trackpad
    // (the K400 sends a burst of clicks) still moves one row at a time; what
    // is left over goes when the wheel stops.
    if (in->mouse_wheel || in->mouse_pan) wheel_last = now_ms;
    wheel_acc = (int)clampf((float)(wheel_acc + in->mouse_wheel), -3, 3);
    pan_acc = (int)clampf((float)(pan_acc + in->mouse_pan), -3, 3);
    if (now_ms - wheel_last > 250 || text_active) wheel_acc = pan_acc = 0;
    if ((wheel_acc || pan_acc) && now_ms - wheel_t >= 70) {
        if (wheel_acc) {                              // over a text box: it scrolls, the focus stays
            if (ptr_asleep || !utb_wheel(ptr_hover, wheel_acc > 0 ? 1 : -1)) out |= wheel_acc > 0 ? UIK_UP : UIK_DOWN;
            wheel_acc -= wheel_acc > 0 ? 1 : -1;
        }
        else { out |= pan_acc > 0 ? UIK_RIGHT : UIK_LEFT; pan_acc -= pan_acc > 0 ? 1 : -1; }
        wheel_t = now_ms;
        scroll_hold = 0;
    }
    return (int)out;
}
// The pointer: a white arrow with a dark rim, baked once at its drawn size (32 px).
static utex ptr_tex;
static int ptr_tex_ok;
static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float vx = bx - ax, vy = by - ay, t = clampf(((px - ax) * vx + (py - ay) * vy) / (vx * vx + vy * vy), 0, 1);
    float dx = px - ax - t * vx, dy = py - ay - t * vy;
    return sqrtf(dx * dx + dy * dy);
}
static void make_pointer_tex(void)
{
    static const float P[7][2] = { { 0, 0 }, { 0, 23 }, { 5.5f, 18 }, { 9.6f, 26.6f }, { 13.3f, 25 }, { 9.4f, 16.6f }, { 16.6f, 16.6f } };
    static uint32_t px[32 * 32];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            float fill = 0, rim = 0;
            for (int s = 0; s < 16; s++) {                   // 4x4 samples per pixel, tip at (2, 2)
                float sx = x + 0.125f + 0.25f * (s & 3) - 2, sy = y + 0.125f + 0.25f * (s >> 2) - 2;
                int in = 0;
                float d = 1e9f;
                for (int i = 0, j = 6; i < 7; j = i++) {
                    if ((P[i][1] > sy) != (P[j][1] > sy) && sx < (P[j][0] - P[i][0]) * (sy - P[i][1]) / (P[j][1] - P[i][1]) + P[i][0]) in = !in;
                    d = fminf(d, seg_dist(sx, sy, P[i][0], P[i][1], P[j][0], P[j][1]));
                }
                if (in && d > 1.25f) fill += 1 / 16.0f;
                else if (in || d <= 1.25f) rim += 1 / 16.0f;
            }
            float a = fill + rim;
            int v = a > 0 ? (int)(255 * fill / a) : 0;          // white inside, dark ink rim
            int r = 0x17 + (v * (255 - 0x17)) / 255, g = 0x14 + (v * (255 - 0x14)) / 255, b = 0x1C + (v * (255 - 0x1C)) / 255;
            px[y * 32 + x] = (uint32_t)(a * 255) << 24 | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
        }
    ptr_tex_ok = ugfx_tex_argb(&ptr_tex, px, 32, 32, 32, 0, 32) == 0 ? 1 : -1;
}
static void draw_pointer(void)
{
    static float a;
    float want = ptr_on ? 1 : 0;
    a = reduce_motion || want >= a ? want : fmaxf(0, a - dt * 5);     // shows at once, fades out in 0.2 s
    // the hover outline: light, thinner than the focus ring, never on the focused item
    const item_t *ho = ptr_hover && ptr_hover != focus ? find_item(pit, npit, ptr_hover) : 0;
    if (ho) ugfx_rrect_line(ho->x - 3, ho->y - 3, ho->w + 6, ho->h + 6, ho->r + 3, 2, ucol_a(TK_FOCUS_RING_COLOR, 0.45f));
    if (ptr_os || a <= 0) return;
    if (!ptr_tex_ok) make_pointer_tex();
    if (ptr_tex_ok < 0) return;
    float sa = ugfx_alpha();
    ugfx_set_alpha(a);
    ugfx_image(&ptr_tex, ptr_x - 2 + 1, ptr_y - 2 + 2, 32, 32, 0x66000000u);   // shadow
    ugfx_image(&ptr_tex, ptr_x - 2, ptr_y - 2, 32, 32, 0xFFFFFFFFu);
    ugfx_set_alpha(sa);
}
int ui_test_pointer(float *x, float *y) { *x = ptr_x; *y = ptr_y; return ptr_on; }
void ui_test_pointer_warp(float x, float y)
{
    ptr_x = x; ptr_y = y; ptr_on = 1;
    ptr_wake();                                       // a warp is a deliberate move: awake, hover outline, no focus
    ptr_hover = hit_item(x, y);
}
int ui_test_pointer_hover(void) { return ptr_asleep ? 0 : ptr_hover; }

// ------------------------------------------------------------------ frame
static void handle_input_(const ui_input_t *in, unsigned *pressed_out);
// UI sounds from what the input did (not what was pressed): a move that
// moved, a Back that closed something, an OK that activated something.
static void handle_input(const ui_input_t *in, unsigned *pressed_out)
{
    int f0 = focus, s0 = screen, p0 = npages, d0 = dlg;
    handle_input_(in, pressed_out);
    unsigned p = *pressed_out;
    if (!p) return;
    if ((p & UIK_BACK) && (screen != s0 || npages != p0 || dlg != d0 || focus != f0)) snd(PIN_SHELL_SOUND_BACK);
    else if (screen != s0) snd(PIN_SHELL_SOUND_TAB);
    else if ((p & UIK_OK) && (act || npages != p0 || dlg != d0 || focus != f0)) snd(PIN_SHELL_SOUND_SELECT);
    else if ((p & (UIK_UP | UIK_DOWN | UIK_LEFT | UIK_RIGHT | UIK_PAGE_UP | UIK_PAGE_DOWN | UIK_TAB)) && (focus != f0 || adj))
        snd(PIN_SHELL_SOUND_MOVE);
}
// Match the Play hint to the actual tile, even on scrolled cart shelves.
static int tile_game(const item_t *item, const page_t *pg)
{
    if (!item || (pg && pg->type != PG_SYSTEM)) return -1;
    if (!pg && screen == SCR_HOME) return shelf_id_index(item->id);
    if (pg || screen == SCR_GAMES || screen == SCR_SYSTEMS) return game_id_index(item->id);
    return -1;
}

static void handle_input_(const ui_input_t *in, unsigned *pressed_out)
{
    act = 0;
    adj = 0;
    key_info = key_alt = 0;
    key_home = key_end = 0;
    unsigned pressed = edges(in);
    if (in) { hint_pad = in->pad_last; hint_style = in->pad_style; hint_swap = in->pad_swapped; }
    if (pressed & UIK_INFO) key_info = 1;
    if (pressed & UIK_ALT) key_alt = 1;
    if (pressed) focus_into_until = 0;   // any other key: the user took over
    unsigned char nk[6];
    int nn = hid_new(in ? in->hid : 0, nk, 6);
    int shift = in && in->hid && (in->hid[0] & 0x22);

    if (ui_stub_cycle_card) for (int i = 0; i < nn; i++) {
        if (nk[i] == 0x3F) ui_stub_cycle_card();                                  // F6
        if (nk[i] == 0x40 && !(npages && pages[npages - 1].type == PG_TOOLKIT)) push_page(PG_TOOLKIT, 0);   // F7
    }

    osk_sync();
    if (text_active) {
        pressed = 0;
        int n = (int)strlen(txt_buf);
        // Firmware supplies translated characters. A USB keyboard supplies
        // HID usages instead. Feed both through the same editing rules.
        const char *p = in ? in->text : NULL;
        for (int i = 0; text_active && (p ? *p != 0 : i < nn); i++) {
            unsigned u = p ? 0 : nk[i];
            unsigned char c = p ? (unsigned char)*p++ :
                              u == 0x2A ? '\b' : u == 0x29 ? 27 :
                              u == 0x28 || u == 0x58 ? '\r' :
                              u == 0x51 ? '\n' : u == 0x2B ? '\t' : hid_char(u, shift);
            if (c == '\b') { if (n) txt_buf[--n] = 0; }
            else if (c == '\r' || c == '\t' || c == 27 || c == '\n') {
                text_active = 0; search_dirty = 1;
                txt_esc = c == 27;
                if (c == '\n') pressed |= UIK_DOWN;
            } else if (c >= 32 && c < 127 && n < txt_cap - 1) {
                txt_buf[n++] = c; txt_buf[n] = 0;
            }
        }
        if (!text_active) prev_held = in ? in->held : 0;
    } else if (in && in->hid) {
        for (int i = 0; i < nn; i++) {
            if (nk[i] == 0x0C) key_info = 1;                                       // I: details
            if (nk[i] == 0x4A) key_home = 1;                                       // Home / End: the ends of a list
            if (nk[i] == 0x4D) key_end = 1;
            if (nk[i] == 0x15) key_alt = 1;                                   // R: secondary action
        }
    }
    if (in && in->hid) memcpy(prev_hid, in->hid, 8);
    int mp = mouse_input(in, pressed);
    if (mp < 0) { *pressed_out = UIK_OK; return; }
    pressed |= (unsigned)mp;
    *pressed_out = pressed;

    page_t *pg = top_page();
    int dirs = pressed & (UIK_UP | UIK_DOWN | UIK_LEFT | UIK_RIGHT);
    int dir = dirs & UIK_UP ? UIK_UP : dirs & UIK_DOWN ? UIK_DOWN : dirs & UIK_LEFT ? UIK_LEFT : dirs & UIK_RIGHT ? UIK_RIGHT : 0;

    // The list itself owns row navigation, including inside a picker.
    // Focus changes, e.g. clicking a different control, release it.
    if (ulist_active && !ulist_focused(ulist_active)) ulist_active = 0;
    if (ulist_active) {
        if (pressed & UIK_BACK) {
            ulist_active = 0;
            key_home = key_end = key_info = key_alt = 0;
            return;
        }
        if (pressed & (UIK_PAGE_UP | UIK_PAGE_DOWN)) return;
        if (dir) {
            int row = focus - ulist_active->id0;
            if ((dir == UIK_UP && row > 0) ||
                (dir == UIK_DOWN && row + 1 < ulist_active->count)) return;
            // The same key now goes through normal spatial focus below.
            ulist_active = 0;
        }
    }
    if (dlg != DLG_NONE) {
        const item_t *df = find_item(pit, npit, focus);
        if (df && df->lr && (dir == UIK_LEFT || dir == UIK_RIGHT)) { adj = dir == UIK_LEFT ? -1 : 1; dir = 0; }   // Left/Right rows
        if (dir) { int n = nav_pick(dir, 2); if (n) focus = n; }
        if (pressed & UIK_OK) act = focus;
        if (pressed & UIK_BACK) {
            if (dlg == DLG_FORMAT1 || dlg == DLG_FORMAT2 || dlg == DLG_SIGNOUT || dlg == DLG_PSET || dlg == DLG_MIGRATE_PLAN || dlg == DLG_MIGRATE_CONFIRM || dlg == DLG_MIGRATE_STOP || dlg == DLG_ADOPT_UPDATE) act = focus = ID_BTN(0);   // = Cancel
            else if (dlg != DLG_PROGRESS && !(dlg == DLG_MIGRATE_RUN && migration.state != PIN_MIGRATION_DONE && migration.state != PIN_MIGRATION_ERROR)) close_dlg();
        }
        return;
    }
    if (pg && pg->type == PG_SHOT) {
        if (pressed & (UIK_BACK | UIK_OK)) pop_page();
        return;
    }
    if (pg && pg->type == PG_SIGNIN && (pressed & UIK_BACK)) { pin_shell_sign_in_cancel(); pop_page(); return; }
    if (utb_keys(pressed, in ? in->held : 0, dir)) return;     // an active text box (ui_textbox.h) has the keys
    const item_t *fi = find_item(pit, npit, focus);
    int in_tabs = fi && fi->zone == 0;
    if (key_alt && !text_active) {
        int gi = tile_game(fi, pg);
        if (can_play_duo(gi)) {
            key_info = 0;
            choose_duo(gi);
            return;
        }
    }
    if (pressed & UIK_TAB) { focus = ID_TAB(screen); return; }
    // Bumpers / Ctrl+(Shift+)Tab: previous / next tab from anywhere (pages
    // close, as with Left/Right on the tab bar). Triggers / PgUp / PgDn: a
    // page of rows up / down in the content (several nav steps).
    if ((pressed & (UIK_TAB_PREV | UIK_TAB_NEXT)) && (pressed & (UIK_TAB_PREV | UIK_TAB_NEXT)) != (UIK_TAB_PREV | UIK_TAB_NEXT)) {
        // round the ends, as in the mini-dash: LB on Home is Settings, RB on Settings is Home
        int to = adjacent_tab(screen, pressed & UIK_TAB_NEXT ? 1 : -1, 1);
        // the user's choice: focus goes straight into the new screen's content
        // (its remembered item, else its first), once that screen is drawn
        if (to != screen && scr_shown(to)) { go_screen(to); focus = ID_TAB(screen); focus_into_until = now_ms + 1500; }
        return;
    }
    if (!in_tabs && (pressed & (UIK_PAGE_UP | UIK_PAGE_DOWN)) && (pressed & (UIK_PAGE_UP | UIK_PAGE_DOWN)) != (UIK_PAGE_UP | UIK_PAGE_DOWN)) {
        int pd = (pressed & UIK_PAGE_DOWN) ? UIK_DOWN : UIK_UP;
        if (focus >= ULIST_ID_MIN) return;           // in a list (ui_list.h): it moves by a page of its own rows
        for (int step = 0; step < 5; step++) { int n = nav_pick(pd, 1); if (!n) break; focus = n; }
        return;
    }
    if (pressed & UIK_BACK) {
        if (npages) pop_page();
        else if (!in_tabs) focus = ID_TAB(screen);
        else if (screen != SCR_HOME) { go_screen(SCR_HOME); focus = ID_TAB(SCR_HOME); }
        return;
    }
    if (in_tabs) {
        if (dir == UIK_LEFT || dir == UIK_RIGHT) {
            int to = adjacent_tab(screen, dir == UIK_LEFT ? -1 : 1, 0);
            if (to != screen) { go_screen(to); focus = ID_TAB(screen); }
        }
        else if (dir == UIK_DOWN && npages) {         // back into the open page (it stays open)
            int f = first_in_zone(1);
            if (f) focus = f;
        } else if (dir == UIK_DOWN || (pressed & UIK_OK)) {   // OK on a tab: that screen, pages closed
            if (npages) pop_page();
            int f = scr_focus[screen] && find_item(pit, npit, scr_focus[screen]) ? scr_focus[screen] : first_in_zone(1);
            if (f) focus = f;
        }
        return;
    }
    if (fi && fi->lr && (dir == UIK_LEFT || dir == UIK_RIGHT)) { adj = dir == UIK_LEFT ? -1 : 1; dir = 0; }
    if (dir) {
        int n = nav_pick(dir, 1);
        if (n) focus = n;
        else if (dir == UIK_UP && !npages) focus = ID_TAB(screen);
    }
    if (pressed & UIK_OK) act = focus;
}

// Hints for what is on screen now (README: always show the hint bar).
static void frame_hints(void)
{
    hint_t h[5];
    int n = 0;
    page_t *pg = top_page();
    const item_t *fi = find_item(it, nit, focus);
    if (fi && focus >= ULIST_ID_MIN && fi->zone == (dlg == DLG_NONE ? 1 : 2)) {
        h[n++] = (hint_t){ "Enter", ulist_active ? "Select" : "Browse list" };
        h[n++] = (hint_t){ "Esc", ulist_active ? "Leave list" : "Back" };
    } else if (dlg != DLG_NONE) {
        if (dlg == DLG_PROGRESS) return;
        h[n++] = (hint_t){ "Enter", "Select" };
        if (dlg == DLG_FOREIGN) h[n++] = (hint_t){ "\xE2\x86\x90\xE2\x86\x92", "Choose" };
        h[n++] = (hint_t){ "Esc", dlg == DLG_FOREIGN || dlg == DLG_UNREADABLE ? "Not now" :
                                   dlg == DLG_FORMAT1 || dlg == DLG_FORMAT2 || dlg == DLG_SIGNOUT ? "Cancel" : "Close" };
    } else if (text_active && txt_buf == cname_buf) {
        h[n++] = (hint_t){ "Enter", "Save" };
        h[n++] = (hint_t){ "Esc", "Cancel" };
    } else if (text_active) {
        h[n++] = (hint_t){ "Enter", "Search" };
        h[n++] = (hint_t){ "Esc", "Done" };
    } else if (pg && pg->type == PG_SIGNIN) {
        h[n++] = (hint_t){ "Esc", "Cancel" };
        h[n++] = (hint_t){ "R", "New code" };
    } else if (pg && pg->type == PG_SHOT) {
        h[n++] = (hint_t){ "\xE2\x86\x90\xE2\x86\x92", "Browse" };
        h[n++] = (hint_t){ "Esc", "Back" };
    } else if (utb_active && focus == utb_active) {    // reading a text box
        h[n++] = (hint_t){ "\xE2\x86\x91\xE2\x86\x93", "Scroll" };
        h[n++] = (hint_t){ "Esc", "Done" };
    } else if (utb_get(focus)) {
        h[n++] = (hint_t){ "Enter", "Read" };
        h[n++] = (hint_t){ "Tab", "Tabs" };
        h[n++] = (hint_t){ "Esc", "Back" };
    } else {
        int gi = tile_game(fi, pg);
        int game_tile = gi >= 0;
        int on_atab = fi && !pg && atab_of_screen(screen) >= 0 && atab_item(fi->id);   // an app tab's app: Open
        int app_tile = fi && !pg && screen == SCR_APPS &&
                       ((fi->id >= 4200 && fi->id < 4232) || fi->id >= 300000000);
        int detail_tile = fi && !pg && screen == SCR_APPS &&
                          ((fi->id >= DASH_CARD_FIRST && fi->id < DASH_DEFAULT_BUTTON) || (fi->id >= 4300 && fi->id < 4364));
        if (!(fi && fi->id == inert_focus)) h[n++] = (hint_t){ "Enter", game_tile ? "Play" : on_atab || app_tile ? "Open" : "Select" };
        if (can_play_duo(gi)) h[n++] = (hint_t){ "R", "Play Duo" };
        if (on_atab && fi->id < ATAB_CHIP0 + ATAB_APPS && atabs[atab_of_screen(screen)].n > 1) h[n++] = (hint_t){ "\xE2\x86\x90\xE2\x86\x92", "Switch" };
        int det_row = fi && !pg && screen == SCR_SETTINGS &&          // Storage rows of installed things, Engines rows
                      ((set_section == SET_ENGINES && fi->id >= 640 && fi->id < 659) ||
                       (set_section == SET_CARD && fi->id >= STO_LIST_ID && fi->id < STO_LIST_ID + sto_napps));
        if (game_tile || det_row || on_atab || app_tile || detail_tile) h[n++] = (hint_t){ "I", "Details" };
        h[n++] = (hint_t){ "Tab", "Tabs" };
        h[n++] = (hint_t){ "Esc", "Back" };
    }
    float free_right = draw_hints(h, n);
    if (dlg == DLG_NONE) draw_auto_games_status(free_right);
}

#include "ui_shelf.h"

static void draw_frame(const ui_input_t *in, unsigned pressed)
{
    layout_size();
    frame_pressed = pressed;
    ulist_seen = 0;
    atab_mem_flush(0);
    inert_focus = 0;
    ntest_art = 0;
    struct pin_remote_info pri;
    if (frame_no % 120 == 0 && ui_store_read && (pin_shell_remote(&pri), pri.enabled)) {
        char pm[8] = "";
        int n = pf_store_read("perfmode", pm, 7);
        perf_mode = n > 0 ? atoi(pm) : 0;
    }
    utb_test_drawn = 0;
    test_card_panels = test_cart_badges = 0;
    uploads_left = host.uploads_per_frame ? (int)host.uploads_per_frame : 2;
    prefetch_idx=-1; prefetch_dist=0;
    nit = 0;
    nclip = 0;
    nfx = 0;
    {
        int h = input_holder();
        if (h != held_by) {
            if (held_by == 1) {                          // the screen lets go: keep its focus as it is
                under_focus = h == 2 ? dlg_return_focus : focus;
                under_place = npages * 64 + screen;
            }
            held_prev = held_by; held_by = h; held_t0 = now_ms;
            if (h == 1) { seen_focus = focus; prev_focus = 0; focus_t0 = -100000; }   // back as it was, no zoom again
        }
    }
    if (focus != seen_focus) { prev_focus = seen_focus; seen_focus = focus; focus_t0 = now_ms; }
    look_apply();
    if (!fx_trial && !fx_proven && fx_wanted() && fx_idle < FX_IDLE_FRAMES) fx_trial_arm();
    fx_trial_frame();
    ugfx_clear_color(TK_VOID);
    ugfx_begin();
    // a dialog all the way in: its opaque frost covers everything drawn before it
    if (!lrun.on && dlg != DLG_NONE && now_ms - dlg_t0 >= TK_MOTION_DIALOG) ugfx_hide_until_frost();
    else if (!lrun.on && held_by == 2 && ugfx_glass() == UGLASS_BLUR) ugfx_freeze_begin();   // fading in over a screen that holds still
    draw_background();

    float tk = reduce_motion ? 1 : bez((now_ms - trans_t0) / 220.0f);
    direct_card = dlg == DLG_NONE && !top_page() && tk >= 1 && ntoasts == 0;
    ugfx_set_alpha(tk);
    cur_zone = 1;
    page_t *pg = top_page(), *drawn_pg = pg;
    int drawn_screen = screen;
    int hero = 0;
    if (pg) {
        switch (pg->type) {
        case PG_GAME:       draw_game_page(pg); hero = 1; break;
        case PG_STORE_GAME: draw_store_game_page(pg); hero = 1; break;
        case PG_CREATOR:    draw_creator_page(pg); break;
        case PG_SIGNIN:     draw_signin_page(pg); break;
        case PG_SHOT:       draw_shot_page(pg, pressed); break;
        case PG_TOOLKIT:    draw_toolkit_page(pg); break;
        case PG_SYSTEM:     draw_system_page(pg); hero = 1; break;
        case PG_LIBRARY:    draw_library(); break;
        case PG_ITEM:       draw_item_page(pg); hero = 1; break;
#ifdef PIN_SHELL_HAS_DASHBOARDS
        case PG_DASHBOARD:  draw_dashboard_page(pg); hero = 1; break;
#endif
#ifdef PIN_SHELL_HAS_LICENCE
        case PG_LICENCE:    draw_licence_page(pg); break;
        case PG_LICTEXT:    draw_lictext_page(pg, pressed); break;
#endif
        }
        pg = top_page();
        if (pg && pg == drawn_pg) {
            float *target = pg->type == PG_LIBRARY ? &scr_scroll_t[SCR_LIBRARY] : &pg->scroll_t;
            restore_panel_top(target, 0);
        }
        if (pg && held_by == 1) pg->scroll = approach(pg->scroll, pg->scroll_t, 12);   // (held by a dialog: stays put)
    } else {
        if (draw_library_shelf()) hero = 1;
        else {
            switch (screen) {
            case SCR_HOME:     draw_home(); hero = 1; break;
            case SCR_GAMES:    draw_games(); break;
            case SCR_STORE:    draw_store(); break;
            case SCR_SYSTEMS:  draw_systems(); break;
            case SCR_APPS:     draw_apps(); break;
            case SCR_SETTINGS: draw_settings(); break;
            default:           if (atab_of_screen(screen) >= 0) draw_apptab(atab_of_screen(screen)); break;
            }
        }
        if (!top_page() && screen == drawn_screen)
            restore_panel_top(&scr_scroll_t[screen], screen == SCR_SETTINGS ? 504 : 0);
    }
    if (held_by == 1)                                 // the screen under a dialog stays where it was (its focus is frozen)
        for (int s = 0; s < SCR_ALL; s++) scr_scroll[s] = approach(scr_scroll[s], scr_scroll_t[s], 12);
    ugfx_set_alpha(1);

    if (!(pg && pg->type == PG_SHOT)) {
        float scrolled = pg ? pg->scroll : scr_scroll[screen];
        // Home scrolls to its store row. 2: not scrolled, but a list on this screen may be (its own
        // scroll): blurred glass lets lists run on under the bar, so the band above it is shaded.
        draw_top_bar((!hero || (!pg && screen == SCR_HOME)) && scrolled > 1 ? 1 : !hero ? 2 : 0);
    }
    ugfx_bar_strip(0);
    ugfx_set_alpha(1);
    draw_toasts();
    ugfx_freeze_end();                                // (the frozen screen ends here at the latest)
    under_ring();                                     // the screen's cursor fading out, under the dialog
    if (dlg != DLG_NONE) draw_dialog();
    if (!ulist_seen || (ulist_active && !ulist_focused(ulist_active))) ulist_active = 0;
    frame_hints();

    focus_place = (dlg != DLG_NONE ? 4096 : 0) + npages * 64 + screen;
    focus_overlay();
    // a running game's card is a window, on a plain settled screen only
    lrun_draw(dlg == DLG_NONE && !top_page() && tk >= 1 && ntoasts == 0);
    morph_draw();
    if (in && in->show_perf) draw_perf(in);
    if (!morph.on) draw_pointer();
    ugfx_end();
    if (shader_drawn && shader_trial) {
        if (shader_trial == 1) shader_disarm();
        else --shader_trial;
    }
    if (in && dlg==DLG_NONE) prefetch_run();

    if (item_capacity(&pit, &pit_cap, nit)) {
        if (nit) memcpy(pit, it, sizeof(item_t) * (size_t)nit);
        npit = nit;
    } else npit = 0;
    {   // a code to read or a job to watch: no screen saver over it
        static int inhibited;
        page_t *tp = top_page();
        int want = dlg == DLG_PHONE || dlg == DLG_QR || dlg == DLG_PROGRESS || dlg == DLG_APP_JOB || (tp && tp->type == PG_SIGNIN);
        if (want != inhibited && ui_saver_inhibit) ui_saver_inhibit(want);
        inhibited = want;
    }
    if (focus_into_until) {
        const item_t *r = scr_focus[screen] ? find_item(it, nit, scr_focus[screen]) : 0;
        int f = r && r->zone == 1 ? scr_focus[screen] : first_in_zone(1);
        if (!(r && r->zone == 1) && screen == SCR_GAMES)            // Games: its first game, not the view chips
            for (int i = 0; i < nit; i++) if (game_id_index(it[i].id) >= 0) { f = it[i].id; break; }
        if (dlg != DLG_NONE || npages || now_ms > focus_into_until) focus_into_until = 0;   // (nothing focusable: its tab)
        else if (f) { focus = f; focus_into_until = 0; }
    }
    // An item can vanish for a few frames and come back (an install rescans the
    // library and rebuilds Home's hero and shelves; the focus then landed on
    // the Cards button and stayed there). Remember what was lost: if it comes
    // back within 30 s, before the player presses anything, it gets the focus
    // back.
    static int lost_id, lost_alt, lost_place;
    static long lost_until;
    if (lost_id) {
        if (pressed || ptr_click || focus != lost_alt || focus_place != lost_place || now_ms > lost_until) lost_id = 0;
        else if (find_item(it, nit, lost_id)) { focus = lost_id; lost_id = 0; }
    }
    if (!find_item(it, nit, focus)) {
        int z = dlg != DLG_NONE ? 2 : 1;
        int alt = 0, lost = lost_id ? lost_id : focus;
        // The focused item went away under the player (a list changed: an
        // install reorders a shelf, a card gave way to another): the item
        // now nearest where it was, in the same zone, not the screen's first
        // control (it used to land on the Cards button).
        const item_t *was = find_item(pit, npit, focus);
        if (was && was->zone == z && !(was->clipped)) {
            float wx = was->x + was->w / 2, wy = was->y + was->h / 2, bd = 1e30f;
            for (int i = 0; i < nit; i++) {
                if (it[i].zone != z) continue;
                float dx = it[i].x + it[i].w / 2 - wx, dy = (it[i].y + it[i].h / 2 - wy) * 2;   // rows count double
                float d = dx * dx + dy * dy;
                if (d < bd) { bd = d; alt = it[i].id; }
            }
        }
        if (!alt) alt = first_in_zone(z);
        if (alt) focus = alt;
        else if (dlg == DLG_NONE && !npages) focus = ID_TAB(screen);
        // else a page or dialog with nothing focusable yet (still loading): the
        // focus stays pending and its first control takes it when it appears.
        // (It used to fall to the tab bar, where Down closed the page.)
        if (focus != lost && focus) { lost_id = lost; lost_alt = focus; lost_place = focus_place; lost_until = now_ms + 30000; }
    }
}

// ---------------------------------------------------------------- test hooks
#if UI_STUB_DATA
void ui_test_collection_page(const char *kind) {
    npages = 0;
    if (!strcmp(kind, "library")) push_page(PG_LIBRARY, 0);
    else if (!strcmp(kind, "system") && nsys) push_page(PG_SYSTEM, systems[0].format);
    else if (!strcmp(kind, "creator")) push_page(PG_CREATOR, "id-software");
}
// "All stores" selected (the store agent's fault on v29: nothing visible happened with more than one store on)
void ui_test_sideload_update_all(void){stores_refresh();store_pick=-1;store_apply_filter();struct pin_store_detail detail;if(!pin_shell_store_detail("com.orbit.starminer",&detail))request_store_update(&detail.s);}
int ui_test_adopt_store(void){return dlg==DLG_ADOPT_UPDATE?adopt_update.store:-1;}
void ui_test_sideload_update(void){stores_refresh();store_pick=0;struct pin_store_detail detail;if(!pin_shell_store_detail("com.orbit.starminer",&detail))request_store_update(&detail.s);}
#endif
int ui_test_apps_tab_has(const char *id)
{
    for (int i = 0; i < ntest_apps_drawn; i++) if (!strcmp(test_apps_drawn[i], id)) return 1;
    return 0;
}
int ui_test_tabs(char *names, int cap, float bar[3])
{
    refresh_games();
    int n = 0;
    if (names && cap > 0) names[0] = 0;
    for (int k = 0; k < natabs && names && n < cap; k++) n += snprintf(names + n, (size_t)(cap - n), "%s%s", k ? "|" : "", atabs[k].title);
    if (bar) memcpy(bar, test_tabbar, sizeof test_tabbar);
    return natabs;
}
void ui_test_info(ui_test_info_t *o)
{
    const item_t *f = find_item(pit, npit, focus);
    o->focus = focus;
    o->focus_zone = f ? f->zone : -1;
    o->npages = npages;
    o->page_type = npages ? pages[npages - 1].type : 0;
    o->screen = screen;
    o->dlg = dlg;
    o->nitems = npit;
}
int ui_test_item(int i, int *id, int *zone, int *lr)
{
    if (i < 0 || i >= npit) return -1;
    *id = pit[i].id; *zone = pit[i].zone; *lr = pit[i].lr;
    return 0;
}
int ui_test_game_app(int id)
{
    int i = game_id_index(id);
    return i >= 0 && i < ngames ? gapp[i] : -1;
}
void ui_test_set_focus(int id) { focus = sto_test_id(id); }
void ui_test_list_state(int s) { test_list_state = s; }
int ui_test_open_app_dlg(const char *id) { int k = inst_index(id); if (k < 0) return -1; open_app_dlg(k); return 0; }   // the action dialog
// The Storage list last frame: rows it has, rows laid out, get() calls, focused row (-1: focus elsewhere), scroll.
void ui_test_list(int *count, int *rows, int *gets, int *cur, float *scroll)
{
    *count = sto_list.count; *rows = sto_list.stat_rows; *gets = sto_list.stat_get;
    *cur = ulist_focused(&sto_list) ? focus - sto_list.id0 : -1;
    *scroll = sto_list.scroll;
}
void ui_test_set_look(int glass, int smoke, int quality)   // test/pi_bench: the look, not saved
{
    look_glass = glass == 2 ? UGLASS_BLUR : glass == 1 ? UGLASS_SIMPLE : UGLASS_OFF;
    hl_set(smoke ? HL_SMOKE : HL_OUTLINE);
    look_quality = quality ? UQUALITY_HIGH : UQUALITY_BALANCED;
}
int ui_test_blur_pct(void) { return look_blur; }
void ui_test_set_glass_blur(int pct)   // tests: Glass blur 0..100 (not saved; re-bakes the card glass)
{
    look_blur = pct;
    if (look_glass != UGLASS_OFF) look_glass = pct ? UGLASS_BLUR : UGLASS_SIMPLE;
    bg_dirty = 1;
}
void ui_test_hide_focus(int on) { test_hide_focus = on; }
int ui_test_bridge_art(void) { return test_bridge_art; }
int ui_test_toasts(void) { return ntoasts; }
void ui_test_store_page(const char *id) { push_page(PG_STORE_GAME, id); }
int ui_test_set_highlight(int smoke) { int was = look_ring == URING_SMOKE; hl_set(smoke ? HL_SMOKE : HL_OUTLINE); return was; }
void ui_test_set_highlight_style(int s) { if (s >= 0 && s < HL_N) hl_set(s); }   // tests: any style (not saved)
float ui_test_panel_scroll(void) {
    page_t *p = top_page();
    return p ? (p->type == PG_LIBRARY ? scr_scroll[SCR_LIBRARY] : p->scroll) : scr_scroll[screen];
}
// A card's art rect last frame (-1: not laid out). A new id is noted from the next frame on: draw one, ask again.
int ui_test_card_art(int id, float r[4])
{
    if (id != test_art_id) { test_art_id = id; ntest_art = 0; return -1; }
    if (!ntest_art) return -1;
    memcpy(r, test_art, sizeof test_art);
    return 0;
}
int ui_test_item_rect(int id, float r[4])
{
    const item_t *t = find_item(pit, npit, id);
    if (!t) return -1;
    r[0] = t->x; r[1] = t->y; r[2] = t->w; r[3] = t->h;
    return 0;
}
int ui_test_nav(int from, int dir, int zone)
{
    int save = focus;
    focus = from;
    int n = nav_pick(dir, zone);
    focus = save;
    return n;
}

static uint64_t clock_us(void) { return ui_clock_us ? ui_clock_us() : 0; }

// The frame's parts, logged when it was slow; boot milestones once.
static void pf_frame_end(uint64_t t0, uint64_t t1)
{
    static long last_log;
    static int logged, boot_first, boot_home;
    char b[400];
    if (!boot_first && ui_log_hook) {
        boot_first = 1;
        snprintf(b, sizeof b, "dashboard: lazy: first frame at %ld ms", now_ms);
        ui_log_hook(b);
    }
    if (!boot_home && ui_log_hook && screen == SCR_HOME && ngames > 0) {
        boot_home = 1;
        snprintf(b, sizeof b, "dashboard: lazy: Home with %d games at %ld ms", ngames, now_ms);
        ui_log_hook(b);
    }
    long ms = t0 && t1 ? (long)((t1 - t0) / 1000) : 0;
    if (ms >= PROF_SLOW_MS && ui_log_hook) {
        if (now_ms - last_log > 1000) logged = 0;
        if (logged < 4) {
            int n = snprintf(b, sizeof b, "dashboard: slow frame %ld ms (screen %d, page %d):", ms, screen, npages ? pages[npages - 1].type : -1);
            for (int k = 0; k < PF_N && n < (int)sizeof b - 32; k++)
                if (pf_us[k] >= 1000) n += snprintf(b + n, sizeof b - (size_t)n, " %s %.1f%s", pf_name[k], pf_us[k] / 1000.0, pf_calls[k] > 1 && k >= PF_STORE_IO ? "" : "");
            for (int k = PF_STORE_IO; k < PF_N && n < (int)sizeof b - 16; k++)
                if (pf_calls[k] > 1 && pf_us[k] >= 1000) n += snprintf(b + n, sizeof b - (size_t)n, " (%s x%d)", pf_name[k], pf_calls[k]);
            ui_log_hook(b);
            logged++;
            last_log = now_ms;
        }
    }
    memset(pf_us, 0, sizeof pf_us);
    memset(pf_calls, 0, sizeof pf_calls);
}

void ui_frame(long ms, const ui_input_t *in)
{
    if (!up) return;
    uint64_t t0 = clock_us();
    now_ms = ms;
    if (ui_osk_frame && ui_osk_frame(ms, in ? in->held : 0)) return;
    if (host.poll_updates && !ui_wifi_active() && !text_active) host.poll_updates();
    if (ui_wifi_active()) { wifi_frame(in); return; }
    dt = last_ms < 0 ? 1.0f / 60 : clampf((ms - last_ms) / 1000.0f, 0.001f, 0.1f);
    static uint64_t last_t0;
    if (last_t0 && t0) perf_frame_ms = perf_frame_ms * 0.9f + (float)(t0 - last_t0) / 1000.0f * 0.1f;
    last_t0 = t0;
    if (last_ms >= 0 && ms - last_ms > 250) scan_due |= 7;   // we were away (a game, the screensaver, a long job)
    last_ms = ms;
    frame_no++;
    /* libpinsys downloads/updates must not open new files while this page
     * owns the drives. Kernel storage polling continues independently. */
    if (migration.state != PIN_MIGRATION_SCANNING && migration.state != PIN_MIGRATION_READY &&
        !(migration.state >= PIN_MIGRATION_BACKUP && migration.state <= PIN_MIGRATION_PUBLISH)) { uint64_t t = pf_now(); pin_shell_poll(); pf_add(PF_POLL, t); }
    if (pin_shell_migration_status) { migration.size = sizeof migration; pin_shell_migration_status(&migration); }
    uint64_t pt = pf_now(); auto_games_poll(); pf_add(PF_AUTO, pt);
    pt = pf_now(); card_events(); pf_add(PF_CARD, pt);
    pt = pf_now(); refresh_games(); pf_add(PF_GAMES, pt);
    pt = pf_now(); web_commands(); versions_policy(); pf_add(PF_WEB, pt);
    unsigned pressed;
    ui_input_t quiet;
    if (morph.on && in) {                // a morph runs: nothing is pressed
        quiet = *in;
        quiet.held = 0; quiet.hid = 0;
        quiet.mouse_dx = quiet.mouse_dy = quiet.mouse_wheel = quiet.mouse_pan = 0;
        quiet.mouse_down = quiet.mouse_held = 0;
        in = &quiet;
    }
    int old_focus = focus;
    pt = pf_now(); handle_input(in, &pressed); pf_add(PF_INPUT, pt);
    ulist_down_target = 0;
    if ((pressed & UIK_DOWN) && focus != old_focus && focus >= ULIST_ID_MIN &&
        !nav_pick(UIK_DOWN, dlg == DLG_NONE ? 1 : 2)) ulist_down_target = focus;
    if (pressed || (in && (in->held || in->mouse_down || in->mouse_held || in->mouse_wheel || in->mouse_pan))) press_ms = now_ms;
    if (!up) return;                     // a hook took the GPU (Quake)
    pt = pf_now(); draw_frame(in, pressed); pf_add(PF_DRAW, pt);
    morph_finish();
    if (!up) return;
    uint64_t t1 = clock_us();
    pf_frame_end(t0, t1);
    if (t0 && t1) perf_cpu_ms = perf_cpu_ms * 0.9f + (float)(t1 - t0) / 1000.0f * 0.1f;
    if (morph.on && t0 && t1) {
        float c = (float)(t1 - t0) / 1000.0f;
        morph.cpu_sum += c; morph.cpu_n++;
        if (c > morph.cpu_max) morph.cpu_max = c;
    }
}

static int in_busy;
void ui_busy_frame(long ms)
{
    if (!up || in_busy) return;
    in_busy = 1;
    now_ms = ms;
    frame_no++;
    pin_shell_card_info(&sinfo);
    auto_games_poll();
    draw_frame(0, 0);
    in_busy = 0;
}

// Shared UI implementation for the privileged debug broker. No key/input
// synthesis: these are the same navigation/launch helpers as normal controls.
static int debug_valid_id(const char *id)
{
    if(!id||!id[0])return 0;
    unsigned n=0;
    for(;id[n];n++){
        unsigned c=(unsigned char)id[n];
        if(n>=64||!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'))return 0;
    }
    return 1;
}
static void debug_screen_top(int next)
{
    go_screen(next);
    npages=0;scr_scroll[next]=scr_scroll_t[next]=0;scr_focus[next]=0;
    ulist_active = 0;
    focus=prev_focus=seen_focus=0;want_tabs=0;scroll_hold=0;ptr_drag=0;
    text_active=0;act=0;trans_t0=now_ms;focus_into_until=now_ms+500;
}
int ui_debug_navigate(const char *target,const char *id)
{
    static const char *screens[]={"dashboard.home","dashboard.games","dashboard.emulated","dashboard.apps","dashboard.store","dashboard.settings"};
    static const char *sections[]={"storage","account","stores","network","engines","system","theme","screensaver","performance"};
    if(!target||!target[0])return -2;
    int next=-1,section=-1,details=!strcmp(target,"dashboard.details"),launch=!strcmp(target,"app");
    for(int i=0;i<SCR_BUILTIN_N;i++)if(!strcmp(target,screens[i]))next=i;
    if(!strncmp(target,"dashboard.tab.",14)){refresh_games();for(int k=0;k<natabs;k++)if(!strcmp(target+14,atabs[k].id))next=SCR_ATAB0+k;if(next<0)return -4;}
    if(!strncmp(target,"dashboard.settings.",19))for(int i=0;i<SET_N;i++)if(!strcmp(target+19,sections[i])){next=SCR_SETTINGS;section=i;}
    if(next<0&&!details&&!launch)return -2;
    if(details||launch){if(!debug_valid_id(id))return -2;}
    else if(id&&id[0])return -2;
    if(!up)return -38;
    if(in_busy||dlg!=DLG_NONE||text_active||(top_page()&&top_page()->type==PG_SIGNIN)||my_job||cc_phase||card_state()==PIN_CARD_BUSY||pin_shell_job_progress()>=0)return -11;
    if(ui_storage&&ui_storage->job){ui_job_t job;memset(&job,0,sizeof job);if(ui_storage->job(&job)||job.state==1)return -11;}
    if(pin_shell_migration_status){struct pin_storage_migration m;memset(&m,0,sizeof m);m.size=sizeof m;
        if(pin_shell_migration_status(&m)|| (m.state!=PIN_MIGRATION_IDLE&&m.state!=PIN_MIGRATION_DONE&&m.state!=PIN_MIGRATION_ERROR))return -11;
    }
    if(next>=0){debug_screen_top(next);if(next==SCR_SETTINGS){set_section=section>=0?section:SET_CARD;focus=600+set_section;focus_into_until=0;}return 0;}
    refresh_games();susl_refresh(1);
    struct pin_app_info app;int found=0,count=pin_shell_app_count();
    if(count<0)return -11;
    for(int i=0;i<count;i++)if(!pin_shell_app_get(i,&app)&&!strcmp(app.id,id)){found=1;break;}
    if(!found)return -4;
    if(!strcmp(app.type,"shell"))return -38;
    int gi=game_index(id);
    if(details){
        if(gi>=0){debug_screen_top(app.format[0]?SCR_SYSTEMS:SCR_GAMES);push_page(PG_GAME,id);focus_into_until=0;return 0;}
        // Engines, apps, screen savers, bridges and games missing an engine have a page of their own (PG_ITEM).
        if(inst_index(id)>=0){
            if(!strcmp(app.type,"app")){int tk=-1;for(int k=0;k<natabs;k++)for(int j=0;j<atabs[k].n;j++)if(!strcmp(apps[atabs[k].app[j]].id,id))tk=k;
                debug_screen_top(tk>=0&&app_hidden(id)?SCR_ATAB0+tk:SCR_APPS);}
            else{debug_screen_top(SCR_SETTINGS);set_section=!strcmp(app.type,"engine")?SET_ENGINES:SET_CARD;}
            push_page(PG_ITEM,id);focus_into_until=0;return 0;
        }
        return -38;
    }
    if(!strcmp(app.type,"app")){launch_app(app.id,app.title);return 0;}
    if(strcmp(app.type,"game"))return -38;
    if(gi<0||!app.playable)return -2;
    launch_game(gi);return 0;
}
#if UI_STUB_DATA
void ui_test_debug_state(int *section,char id[65])
{
    *section=set_section;id[0]=0;
    if(npages)snprintf(id,65,"%s",pages[npages-1].id);
    else if(dlg==DLG_APP)snprintf(id,65,"%s",sto_id);
}
#endif

static void busy_hook(void) { ui_busy_frame(now_ms + 30); }

static int gfx_up(void)
{
    if (ugfx_init(output_w, output_h)) return -1;
    layout_size();
    size_t screen_bytes=(size_t)W*H*4;
    tc_bytes_limit=screen_bytes*8;
    if (tc_bytes_limit<32u*1024u*1024u) tc_bytes_limit=32u*1024u*1024u;
    if (tc_bytes_limit>TC_BYTES) tc_bytes_limit=TC_BYTES;
    thumb_bytes_limit=THUMB_BYTES;
#if defined(PINSTANT) || defined(PINSTANT_KERNEL_FALLBACK)
    // PGL keeps a CPU-side copy too. Leave most of the application/kernel
    // heap for the registry, decoded input, fonts, networking and scratch.
    size_t heap=libc_heap_size();
    if (heap) {
        if (tc_bytes_limit>heap/4) tc_bytes_limit=heap/4;
        if (thumb_bytes_limit>heap/5) thumb_bytes_limit=heap/5;
    }
#endif
    memset(tc, 0, sizeof tc);
    memset(&bg_tex, 0, sizeof bg_tex);           // GPU objects went with ui_suspend: bake again
    memset(bg_thumb, 0, sizeof bg_thumb);
    nbg_thumb = -1;
    bg_dirty = 1;
    ptr_tex_ok = 0;
    return 0;
}

int ui_init(int w, int h)
{
    output_w = W = w; output_h = H = h;
    if (gfx_up()) return -1;
    pin_shell_set_busy_hook(busy_hook);
    prefs_load();
    theme_load();
    char trial[2];
    if (ui_store_read && pf_store_read("wallpaper_trial", trial, sizeof trial) > 0 && trial[0] == '1') {
        if (bg_shader[0]) shader_revert();
        if (ui_store_write) ui_store_write("wallpaper_trial", "0", 1);
    }
    fx_trial_check();
    if (fx_tripped) {
        theme_save();
        toast(TO_WARN, UI_ICON_INFO, "Effects turned off", "The console restarted while they were on");
    }
    saver_load();
    focus = 0;
    // No splash of our own (user): the kernel's boot logo stays on screen
    // until this first frame, which is the dashboard itself, fully drawn.
    trans_t0 = -100000;
    up = 1;
    return 0;
}

void ui_suspend(void)
{
    if (!up) return;
    if ((osk_on || ui_wifi_active()) && ui_osk_close) ui_osk_close();
    osk_on = osk_seen = NULL;
    if (ui_wifi_active()) wifi_close(0);
    if (fx_trial) fx_trial_write(0);                 // a game takes the screen: not a fault
    shader_stop();
    stream_drop();
    ugfx_shutdown();
    memset(tc, 0, sizeof tc);
    free(still_px); still_px = 0; still_px_key[0] = 0;   // the still read last (live view)
    up = 0;
}

int ui_resume(void)
{
    if (up) return 0;
    if (gfx_up()) return -1;
    fx_trial_arm();
    up = 1;
    last_ms = -1;
    scan_due |= 7;                       // a game ran meanwhile
    trans_t0 = now_ms;
    return 0;
}
