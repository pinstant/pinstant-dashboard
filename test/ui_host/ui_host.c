// ui_host.c - host (Linux/WSL) preview of the dashboard UI: the real
// src/ui code + pgl with the software reference rasteriser, mock shell data
// (UI_STUB_DATA), a scripted key sequence; dumps PPM screenshots.
//
//   bash test/ui_host/build.sh && /tmp/uih/ui_host /tmp/uih/out
//
// Script steps (argv[2] optional file, else the built-in tour):
//   K:<KEY>   press + release a logical key (UP DOWN LEFT RIGHT OK BACK TAB)
//   H:<hex>   press + release a raw HID usage (e.g. H:3F = F6)
//   T:<text>  type text (HID letters)
//   W:<ms>    let time pass
//   D:<name>  dump <outdir>/<name>.ppm
//   S:<name>  print the focus state;  N:<name>  focus/navigation check
//   F:<id>    put the focus on item <id> (to reach a page directly)
//   I:<name>  list the focusable items;  P:<n>  assert n pages are open
// test/ui_host/nav_tour.txt runs N: on every screen, page and dialog.
// SPDX-License-Identifier: MIT

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "../../src/ui/ui.h"
#include "../../src/ui/ui_shell_contract.h"

int ugfx_w(void), ugfx_h(void);
int pgl_width(void);
int pgl_height(void);
static const uint32_t *last_rgba;
static int last_w, last_h;
void pgl_soft_present(const uint32_t *rgba, int w, int h) { last_rgba = rgba; last_w = w; last_h = h; }

static long now;                      // simulated ms
static const char *outdir;

static uint64_t host_us(void)
{
    struct timespec ts;
#ifdef _WIN32
    timespec_get(&ts, TIME_UTC);
#else
    clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
    return (uint64_t)ts.tv_sec * 1000000 + (uint64_t)ts.tv_nsec / 1000;
}

void ui_mock_storage_install(void);
static int cur_pad, cur_style, cur_swap; // J: the input used last (and whether its face buttons are swapped)
static int m_dx, m_dy, m_wheel, m_pan;    // mouse input for the next frame
static unsigned m_down, m_held;
void ui_mock_live_tick(void);
static void frame(unsigned held, const unsigned char *hid, int step_ms)
{
    ui_mock_live_tick();                                    // a game running under the dashboard draws on
    ui_input_t in = { held, hid, 0, 0, cur_pad, cur_style, m_dx, m_dy, m_down, m_held, m_wheel, m_pan };
    in.pad_swapped = cur_swap;
    m_dx = m_dy = m_wheel = m_pan = 0;
    m_down = 0;
    now += step_ms;
    ui_frame(now, &in);
}

static unsigned char hid_rep[8];
static void settle(int ms)
{
    while (ms > 0) { frame(0, hid_rep, ms > 100 ? 100 : ms); ms -= 100; }
}

// Live view (Z:live): what the screen shows is the dashboard's plane over
// the frozen game's frame, as the display hardware would mix them: where the
// plane is presented with per-pixel alpha, the game's 1920x1080 frame scaled
// into the placed rectangle (black elsewhere) shows through.
void ui_mock_live(int mode);
void ui_mock_stay(int on);
void ui_mock_live_tick(void);
void ui_mock_live_end(void);
int ui_mock_live_rest(int wh[2]);
int ui_test_live_run(int r[4], int *frames);
static int live_running;
void ui_mock_live_frame(const char *id, uint32_t *xrgb, int w, int h);
int ui_mock_live_under(int rect[4], const char **id);
int ui_test_morph(float r[4], float *k, int *view);
void ui_test_reduce_motion(int on);
static uint32_t *game_frame;          // 1920x1080 XRGB
static uint32_t under_px(int x, int y, const int r[4])
{
    if (!r[2] || x < r[0] || y < r[1] || x >= r[0] + r[2] || y >= r[1] + r[3]) return 0;
    // box filter over the source pixels this destination pixel covers (a downscale), else nearest
    int sx0 = (int)((long)(x - r[0]) * 1920 / r[2]), sx1 = (int)((long)(x - r[0] + 1) * 1920 / r[2]);
    int sy0 = (int)((long)(y - r[1]) * 1080 / r[3]), sy1 = (int)((long)(y - r[1] + 1) * 1080 / r[3]);
    if (sx1 <= sx0) sx1 = sx0 + 1;
    if (sy1 <= sy0) sy1 = sy0 + 1;
    unsigned rr = 0, gg = 0, bb = 0, n = 0;
    for (int sy = sy0; sy < sy1 && sy < 1080; sy++)
        for (int sx = sx0; sx < sx1 && sx < 1920; sx++) {
            uint32_t c = game_frame[sy * 1920 + sx];
            rr += (c >> 16) & 255; gg += (c >> 8) & 255; bb += c & 255; n++;
        }
    if (!n) return 0;
    return (rr / n) << 16 | (gg / n) << 8 | (bb / n);
}
// Fill accounting of the last frame (pgl_soft.c): pixels shaded per category and what they
// would cost on a Pi 400 at the measured rates. A prediction, printed for each dump when
// UI_HOST_STATS is set.
enum { ST_CATS = 10 };
extern double pgl_soft_last_px[ST_CATS][3], pgl_soft_last_ms[ST_CATS][3];
extern int pgl_soft_last_copies;
extern double pgl_soft_last_hidden_px, pgl_soft_last_hidden_ms;
extern double pgl_soft_last_hidden_cat[ST_CATS];
static void stats(const char *name)
{
    static const char *cn[ST_CATS] = { "other", "hero_art", "tile_art", "scrims", "fills", "shadows", "text_icons", "glass", "ring", "copies" };
    double px = 0, ms = 1.6, bar_px = 0, bar_ms = 0, hint_px = 0, hint_ms = 0;      // 1.6 ms: an empty frame
    printf("STATS %s:", name);
    for (int c = 0; c < ST_CATS; c++) {
        printf(" %s=%.3fMpx/%.2fms", cn[c], pgl_soft_last_px[c][0] * 1e-6, pgl_soft_last_ms[c][0]);
        for (int z = 0; z < 3; z++) { px += pgl_soft_last_px[c][z]; ms += pgl_soft_last_ms[c][z]; }
        bar_px += pgl_soft_last_px[c][1]; bar_ms += pgl_soft_last_ms[c][1];
        hint_px += pgl_soft_last_px[c][2]; hint_ms += pgl_soft_last_ms[c][2];
    }
    printf(" bar=%.3fMpx/%.2fms hints=%.3fMpx/%.2fms copies_n=%d hidden=%.3fMpx/%.2fms total=%.3fMpx overdraw=%.2f predicted_gpu_ms=%.2f\n",
           bar_px * 1e-6, bar_ms, hint_px * 1e-6, hint_ms, pgl_soft_last_copies, pgl_soft_last_hidden_px * 1e-6, pgl_soft_last_hidden_ms, px * 1e-6, px / ((double)last_w * last_h), ms);
    { extern double pgl_soft_hidden_grid[ST_CATS][18][8]; for (int c = 0; c < ST_CATS; c++) { double t = 0; for (int y = 0; y < 18; y++) for (int x = 0; x < 8; x++) t += pgl_soft_hidden_grid[c][y][x]; if (t < 1e5) continue; printf("  grid %s (rows of 60px, cols of 240px, kpx):\n", cn[c]); for (int y = 0; y < 18; y++) { printf("   y%4d", y * 60); for (int x = 0; x < 8; x++) printf(" %4.0f", pgl_soft_hidden_grid[c][y][x] / 1000); printf("\n"); } } memset(pgl_soft_hidden_grid, 0, sizeof pgl_soft_hidden_grid); }
    printf("  hidden by drawer:"); for (int c = 0; c < ST_CATS; c++) if (pgl_soft_last_hidden_cat[c] > 0.05) printf(" %s=%.2fms", cn[c], pgl_soft_last_hidden_cat[c]); printf("\n");
}
static void dump(const char *name)
{
    if (getenv("UI_HOST_STATS")) stats(name);
    char p[512];
    snprintf(p, sizeof p, "%s/%s.ppm", outdir, name);
    FILE *f = fopen(p, "wb");
    if (!f || !last_rgba) { printf("cannot dump %s\n", p); if (f) fclose(f); return; }
    int rect[4];
    const char *gid = 0;
    int under = ui_mock_live_under(rect, &gid);
    if (under && (!game_frame || live_running)) {           // a running game: its newest frame each time
        if (!game_frame) game_frame = malloc(1920 * 1080 * 4);
        ui_mock_live_frame(gid, game_frame, 1920, 1080);
    }
    if (under == 2) rect[2] = rect[3] = 0;                  // alpha plane, nothing placed: black shows through
    fprintf(f, "P6\n%d %d\n255\n", last_w, last_h);
    for (int i = 0; i < last_w * last_h; i++) {
        uint32_t v = last_rgba[i];
        unsigned r = v & 255, g = (v >> 8) & 255, b = (v >> 16) & 255, a = v >> 24;
        if (under && a < 255) {
            uint32_t u = under_px(i % last_w, i / last_w, rect);
            r = (r * a + ((u >> 16) & 255) * (255 - a) + 127) / 255;
            g = (g * a + ((u >> 8) & 255) * (255 - a) + 127) / 255;
            b = (b * a + (u & 255) * (255 - a) + 127) / 255;
        }
        fputc((int)r, f); fputc((int)g, f); fputc((int)b, f);
    }
    fclose(f);
    printf("  wrote %s\n", p);
}
// How much of the last frame is not opaque (the window through the plane).
static long clear_pixels(void)
{
    long n = 0;
    for (int i = 0; last_rgba && i < last_w * last_h; i++) if ((last_rgba[i] >> 24) < 128) n++;
    return n;
}

static const char *tour[] = {
    "W:1700", "D:home",
    "K:RIGHT", "W:300", "D:home_focus_quit",
    "K:DOWN", "W:300", "K:RIGHT", "W:500", "D:home_shelf",
    "K:RIGHT", "W:600", "D:home_shelf2",
    "K:TAB", "K:RIGHT", "W:400", "D:games",
    "K:DOWN", "K:LEFT", "W:300", "D:games_chip", "K:OK", "W:400", "D:games_filtered",
    "K:DOWN", "W:400", "D:games_grid", "H:0C", "W:500", "D:game_detail",
    "K:BACK", "W:300",
    "K:TAB", "K:RIGHT", "W:600", "D:systems", "K:DOWN", "W:300", "D:systems_focus",
    "K:OK", "W:700", "D:system_page", "K:BACK", "W:300",
    "K:TAB", "K:RIGHT", "W:1200", "D:store",
    "K:DOWN", "W:300", "D:store_featured", "K:DOWN", "K:OK", "T:drift", "W:200", "D:store_search_typing", "H:28", "W:700", "D:store_search",
    "K:DOWN", "K:OK", "W:500", "D:store_detail",
    "K:BACK", "W:300",
    "K:TAB", "K:RIGHT", "W:400", "D:library_signed_out",
    "K:DOWN", "K:OK", "W:1200", "D:signin",
    "W:9000", "D:library",
    "K:DOWN", "K:DOWN", "K:RIGHT", "K:RIGHT", "K:RIGHT", "W:400", "D:library_row2", "K:OK", "W:900", "D:store_detail_needs_engine",
    "K:BACK", "W:300",
    "K:TAB", "K:RIGHT", "W:400", "D:settings_card",
    "K:DOWN", "K:DOWN", "W:300", "D:settings_account",
    "K:DOWN", "W:300", "D:settings_stores", "K:RIGHT", "K:DOWN", "K:OK", "W:400", "K:OK", "T:retro", "W:200", "D:add_store_typing",
    "H:28", "W:1200", "D:add_store_identity", "K:OK", "W:500", "D:settings_stores2",
    "K:UP", "K:OK", "W:400", "D:dlg_store", "K:BACK", "W:300", "K:LEFT",
    "K:DOWN", "W:300", "D:settings_network",
    "K:DOWN", "W:300", "D:settings_engines",
    "K:RIGHT", "W:300", "D:settings_engines_focus", "K:OK", "W:400", "D:settings_engines_changed",
    "K:LEFT", "K:DOWN", "W:300", "D:settings_about",
    "K:RIGHT", "K:UP", "W:300", "K:OK", "W:400", "D:dlg_versions", "K:DOWN", "K:DOWN", "K:DOWN", "K:OK", "W:400", "D:dlg_versions_pinned", "K:BACK", "W:300",
    "K:DOWN", "K:OK", "W:400", "K:OK", "W:400", "D:dlg_remote_on", "K:BACK", "W:300",
    "K:TAB", "K:LEFT", "K:LEFT", "W:1200", "D:store_multi", "K:TAB", "K:LEFT", "K:LEFT", "W:400", "D:games_sideloaded",
    "H:40", "W:400", "D:toolkit", "K:DOWN", "K:DOWN", "K:RIGHT", "W:300", "D:toolkit_choice", "K:BACK", "W:300",
    "K:TAB", "K:LEFT", "K:LEFT", "K:LEFT", "K:LEFT", "W:300",
    "H:3F", "W:500", "D:home_nocard",
    "H:3F", "W:500", "D:dlg_foreign",
    "K:RIGHT", "K:OK", "W:400", "D:dlg_format1",
    "K:RIGHT", "K:OK", "W:400", "D:dlg_format2",
    "K:RIGHT", "K:OK", "W:1500", "D:dlg_progress",
    "W:3000", "D:home_after_format",
    "H:3F", "W:500", "D:dlg_unreadable", "K:BACK", "W:300",
    "H:3F", "W:500", "D:dlg_newer", "K:OK", "W:300",
    "H:3F", "W:500", "D:dlg_error", "K:OK", "W:300",
    0
};

static unsigned key_bit(const char *k)
{
    if (!strcmp(k, "UP")) return UIK_UP;
    if (!strcmp(k, "DOWN")) return UIK_DOWN;
    if (!strcmp(k, "LEFT")) return UIK_LEFT;
    if (!strcmp(k, "RIGHT")) return UIK_RIGHT;
    if (!strcmp(k, "OK")) return UIK_OK;
    if (!strcmp(k, "BACK")) return UIK_BACK;
    if (!strcmp(k, "TAB")) return UIK_TAB;
    if (!strcmp(k, "TPREV")) return UIK_TAB_PREV;   // LB / Ctrl+Shift+Tab
    if (!strcmp(k, "TNEXT")) return UIK_TAB_NEXT;   // RB / Ctrl+Tab
    if (!strcmp(k, "PGUP")) return UIK_PAGE_UP;     // LT / PgUp
    if (!strcmp(k, "PGDN")) return UIK_PAGE_DOWN;   // RT / PgDn
    if (!strcmp(k, "RSUP")) return UIK_SCROLL_UP;   // right stick (one frame of it)
    if (!strcmp(k, "RSDN")) return UIK_SCROLL_DOWN;
    return 0;
}

static void press_hid(unsigned u)
{
    memset(hid_rep, 0, 8);
    hid_rep[2] = (unsigned char)u;
    frame(0, hid_rep, 16);
    memset(hid_rep, 0, 8);
    frame(0, hid_rep, 16);
}

// ---- focus checks ---------------------------------------------------------
// S:<name>  print the focus state
// N:<name>  navigation check of the current page / screen / dialog:
//   1. static: every focusable item of the focused item's zone is reachable
//      from the focus by Up/Down/Left/Right (Left/Right not taken by
//      adjustable rows), over the last frame's layout;
//   2. walk: Down until focus stops moving, then Up until it stops (screens:
//      until the tab bar); every step must keep the same page, screen,
//      dialog and zone (never fall out to a parent).
static int failures;
// Optional game-updater fixture; normal tours retain their original hooks.
static int auto_host_enabled = -1, auto_host_set_calls, auto_host_mark;
static int auto_host_mode, auto_host_write_fail;
static char auto_host_saved[512];
static void auto_host_set(int on) { auto_host_enabled = on; auto_host_set_calls++; }
static int auto_host_status(char *text, int cap, int *progress)
{
    if (!auto_host_set_calls) { failures++; printf("AUTO FAIL: status before preference applied\n"); }
    if (!auto_host_enabled || !auto_host_mode) return 0;
    *progress = auto_host_mode == 1 ? 640 : -1;
    snprintf(text, (size_t)cap, "%s", auto_host_mode == 1 ? "Updating Kid Chameleon" :
        "Preparing a game update with a very long title that must stay inside its quiet footer chip");
    return 1;
}
static int auto_host_read(const char *name, char *buf, int cap)
{
    if (strcmp(name, "dashboard.json")) return -1;
    const char *js = auto_host_saved[0] ? auto_host_saved : getenv("UI_HOST_AUTO_GAMES_PREFS");
    if (!js) return -1;
    int n = (int)strlen(js); if (n > cap) n = cap; memcpy(buf, js, (size_t)n); return n;
}
static int auto_host_write(const char *name, const char *buf, int n)
{
    if (strcmp(name, "dashboard.json")) return 0;
    if (auto_host_write_fail) return -1;
    if (n < 0 || n >= (int)sizeof auto_host_saved) return -1;
    memcpy(auto_host_saved, buf, (size_t)n); auto_host_saved[n] = 0; return 0;
}
static const struct ui_auto_games_api auto_host_api = { auto_host_set, auto_host_status };

static void state(const char *name)
{
    ui_test_info_t t;
    ui_test_info(&t);
    printf("STATE %s: focus %d zone %d pages %d (type %d) screen %d dlg %d items %d\n",
           name, t.focus, t.focus_zone, t.npages, t.page_type, t.screen, t.dlg, t.nitems);
}
static void key(unsigned k) { frame(k, hid_rep, 16); frame(0, hid_rep, 16); settle(250); }
static int same_place(const ui_test_info_t *a, const ui_test_info_t *b)
{
    return a->npages == b->npages && a->page_type == b->page_type && a->screen == b->screen && a->dlg == b->dlg;
}
// The focused item must be on screen once scrolling settles (focus that
// moves off-screen looks like navigation is stuck: Home "From the store", v3).
static int focus_visible(const char *name, const char *step, int n)
{
    ui_test_info_t t;
    settle(400);
    ui_test_info(&t);
    float r[4];
    if (!t.focus || ui_test_item_rect(t.focus, r)) return 1;
    if (r[0] >= -1 && r[1] >= -1 && r[0] + r[2] <= 1920 + 1 && r[1] + r[3] <= 1080 + 1) return 1;
    printf("NAV %s FAIL: %s #%d: focus %d is off-screen (%.0f,%.0f %.0fx%.0f)\n", name, step, n, t.focus, r[0], r[1], r[2], r[3]);
    return 0;
}
// The focus highlight of the focused item, measured: the frame with it against the same frame
// without it (ui_test_hide_focus). It must be there on every side that is on screen, centred
// on the item (it grows about its centre), and the same on two frames running (Balanced
// redraws the ring's half-size layer every second frame). One line per item; FAIL counts.
static int ring_checked, ring_failed;
static int ring_cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
// edge[k]: where the highlight is strongest across side k (left, right, top, bottom), the median along its middle half
static int ring_measure(const uint32_t *with, const uint32_t *without, const float *r, int bb[4], float cov[4], int core, float edge[4])
{
    int n = 0;
    bb[0] = last_w; bb[1] = last_h; bb[2] = -1; bb[3] = -1;
    int x0 = (int)r[0] - 140, y0 = (int)r[1] - 140, x1 = (int)(r[0] + r[2]) + 140, y1 = (int)(r[1] + r[3]) + 140;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > last_w) x1 = last_w; if (y1 > last_h) y1 = last_h;
    // (the box is taken from the strong differences: the smoke's bright core, not its wisps)
    #define RSUM(x, y) (abs((int)(with[(y) * last_w + (x)] & 255) - (int)(without[(y) * last_w + (x)] & 255)) + \
                         abs((int)(with[(y) * last_w + (x)] >> 8 & 255) - (int)(without[(y) * last_w + (x)] >> 8 & 255)) + \
                         abs((int)(with[(y) * last_w + (x)] >> 16 & 255) - (int)(without[(y) * last_w + (x)] >> 16 & 255)))
    #define RDIFF(x, y) (RSUM(x, y) > 24)
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (RDIFF(x, y)) {
        n++;
        if (RSUM(x, y) <= core) continue;
        if (x < bb[0]) bb[0] = x; if (y < bb[1]) bb[1] = y; if (x > bb[2]) bb[2] = x; if (y > bb[3]) bb[3] = y;
    }
    // each side: how much of the middle half of that edge has the highlight within 28 px of it (-1: off screen)
    for (int k = 0; k < 4; k++) {
        int horiz = k >= 2, hit = 0, tot = 0;
        float e = k == 0 ? r[0] : k == 1 ? r[0] + r[2] : k == 2 ? r[1] : r[1] + r[3];
        float a = horiz ? r[0] + r[2] * 0.25f : r[1] + r[3] * 0.25f, b = horiz ? r[0] + r[2] * 0.75f : r[1] + r[3] * 0.75f;
        int lim = horiz ? last_h : last_w, lim2 = horiz ? last_w : last_h;
        if (e - 28 < 0 || e + 28 >= lim) { cov[k] = -1; continue; }
        static int best[4096];
        int nb = 0;
        edge[k] = e;
        for (int t = (int)a; t < (int)b; t++) {
            if (t < 0 || t >= lim2) continue;
            int any = 0, top = 0, at = 0;
            for (int d = -28; d <= 28; d++) {
                int v = horiz ? RSUM(t, (int)e + d) : RSUM((int)e + d, t);
                if (v > 24) any = 1;
                if (v > top) { top = v; at = d; }
            }
            hit += any; tot++;
            if (any && nb < 4096) best[nb++] = at;
        }
        cov[k] = tot ? (float)hit / (float)tot : -1;
        if (nb) { qsort(best, (size_t)nb, sizeof best[0], ring_cmp_int); edge[k] = (float)((int)e + best[nb / 2]); }
    }
    #undef RDIFF
    #undef RSUM
    return n;
}
static void ring_audit(const char *label)
{
    ui_test_info_t t;
    float r[4];
    settle(900);                                       // the ring has arrived and the list stopped
    ui_test_info(&t);
    if (!t.focus || ui_test_item_rect(t.focus, r)) { printf("RING %s: no focused item drawn (focus %d)\n", label, t.focus); return; }
    size_t bytes = (size_t)last_w * (size_t)last_h * 4;
    uint32_t *with[2] = { malloc(bytes), malloc(bytes) }, *without = malloc(bytes);
    frame(0, hid_rep, 16); memcpy(with[0], last_rgba, bytes);
    frame(0, hid_rep, 16); memcpy(with[1], last_rgba, bytes);
    ui_test_hide_focus(1);
    frame(0, hid_rep, 16); memcpy(without, last_rgba, bytes);
    ui_test_hide_focus(0);
    frame(0, hid_rep, 16);
    ui_test_item_rect(t.focus, r);
    int ok = 1, bb[2][4], n[2];
    float cov[2][4];
    char why[160] = "";
    int smoke = ui_test_set_highlight(1); ui_test_set_highlight(smoke);
    float edge[2][4];
    for (int i = 0; i < 2; i++) n[i] = ring_measure(with[i], without, r, bb[i], cov[i], smoke ? 200 : 24, edge[i]);
    float cx = r[0] + r[2] / 2, cy = r[1] + r[3] / 2;
    float tol = 2.0f;
    for (int i = 0; i < 2; i++) {
        if (n[i] < 200) { ok = 0; snprintf(why, sizeof why, "missing (frame %d: %d px)", i, n[i]); break; }
        for (int k = 0; k < 4; k++)
            if (cov[i][k] >= 0 && cov[i][k] < 0.9f) { ok = 0; snprintf(why, sizeof why, "%s side %.0f%% (frame %d)", k == 0 ? "left" : k == 1 ? "right" : k == 2 ? "top" : "bottom", cov[i][k] * 100, i); }
        // centred, where no screen edge cuts it
        // centred on the item, and hugging it (the item grows a little when focused: and the highlight sits round it: up to 26 px out, never inside)
        if (cov[i][0] >= 0.9f && cov[i][1] >= 0.9f && fabsf((edge[i][0] + edge[i][1]) * 0.5f + 0.5f - cx) > tol) { ok = 0; snprintf(why, sizeof why, "off centre x %+.1f (frame %d)", (edge[i][0] + edge[i][1]) * 0.5f + 0.5f - cx, i); }
        if (cov[i][2] >= 0.9f && cov[i][3] >= 0.9f && fabsf((edge[i][2] + edge[i][3]) * 0.5f + 0.5f - cy) > tol) { ok = 0; snprintf(why, sizeof why, "off centre y %+.1f (frame %d)", (edge[i][2] + edge[i][3]) * 0.5f + 0.5f - cy, i); }
        for (int k = 0; k < 4; k++) {
            float out = (k & 1) ? edge[i][k] - (k == 1 ? r[0] + r[2] : r[1] + r[3]) : (k == 0 ? r[0] : r[1]) - edge[i][k];
            if (cov[i][k] >= 0.9f && (out < -3 || out > 26)) { ok = 0; snprintf(why, sizeof why, "side %d is %+.0f px from the edge (frame %d)", k, out, i); }
        }
    }
    for (int k = 0; k < 4 && ok; k++) if (fabsf(edge[0][k] - edge[1][k]) > 2) { ok = 0; snprintf(why, sizeof why, "side %d moves %.0f px between two frames", k, edge[1][k] - edge[0][k]); }
    printf("RING %s id %d scr %d pg %d dlg %d rect %.0f,%.0f %.0fx%.0f box %d,%d-%d,%d sides %.2f %.2f %.2f %.2f -> %s %s\n", label, t.focus, t.screen, t.npages, t.dlg,
           r[0], r[1], r[2], r[3], bb[0][0], bb[0][1], bb[0][2], bb[0][3], cov[0][0], cov[0][1], cov[0][2], cov[0][3], ok ? "PASS" : "FAIL", why);
    ring_checked++;
    if (!ok) { ring_failed++; failures++; char nm[96]; snprintf(nm, sizeof nm, "ringfail_%s_%d", label, t.focus); dump(nm); }
    free(with[0]); free(with[1]); free(without);
}

static void navcheck(const char *name)
{
    ui_test_info_t t0, t;
    ui_test_info(&t0);
    int ok = 1;
    int zone = t0.focus_zone;
    if (zone < 0) { printf("NAV %s FAIL: no focus\n", name); failures++; return; }
    // 1. static reachability
    enum { MAXI = 256 };
    int ids[MAXI], lrs[MAXI], n = 0, id, z, lr;
    for (int i = 0; n < MAXI && ui_test_item(i, &id, &z, &lr) == 0; i++)
        if (z == zone && id) { ids[n] = id; lrs[n] = lr; n++; }
    int seen[MAXI] = { 0 }, queue[MAXI], qh = 0, qt = 0;
    for (int i = 0; i < n; i++) if (ids[i] == t0.focus) { seen[i] = 1; queue[qt++] = i; }
    while (qh < qt) {
        int c = queue[qh++];
        static const int dirs[4] = { UIK_UP, UIK_DOWN, UIK_LEFT, UIK_RIGHT };
        for (int d = 0; d < 4; d++) {
            if (lrs[c] && d >= 2) continue;
            int to = ui_test_nav(ids[c], dirs[d], zone);
            for (int i = 0; i < n; i++) if (ids[i] == to && !seen[i]) { seen[i] = 1; queue[qt++] = i; }
        }
    }
    for (int i = 0; i < n; i++)
        if (!seen[i]) { printf("NAV %s FAIL: item %d unreachable from %d\n", name, ids[i], t0.focus); ok = 0; }
    // 2. Down walk, then Up walk
    int np = 0, last = t0.focus;
    for (int s = 0; s < 40; s++) {
        key(UIK_DOWN);
        ui_test_info(&t);
        if (!same_place(&t, &t0) || t.focus_zone != zone) {
            printf("NAV %s FAIL: Down #%d left the page (focus %d zone %d pages %d screen %d dlg %d)\n",
                   name, s + 1, t.focus, t.focus_zone, t.npages, t.screen, t.dlg);
            ok = 0; break;
        }
        if (t.focus == last) break;
        if (!focus_visible(name, "Down", s + 1)) { ok = 0; break; }
        np++;
        last = t.focus;
    }
    for (int s = 0; ok && s < 60; s++) {
        key(UIK_UP);
        ui_test_info(&t);
        if (!same_place(&t, &t0)) {
            printf("NAV %s FAIL: Up #%d left the page (pages %d screen %d dlg %d)\n", name, s + 1, t.npages, t.screen, t.dlg);
            ok = 0; break;
        }
        if (t.focus_zone == 0 && !t0.npages && !t0.dlg) { key(UIK_DOWN); break; }   // screens: top -> tab bar, Down comes back
        if (t.focus_zone != zone) { printf("NAV %s FAIL: Up #%d left zone %d (focus %d zone %d)\n", name, s + 1, zone, t.focus, t.focus_zone); ok = 0; break; }
        if (t.focus == last) break;
        if (!focus_visible(name, "Up", s + 1)) { ok = 0; break; }
        last = t.focus;
    }
    if (ok) { ui_test_set_focus(t0.focus); settle(200); }   // leave the focus where the check found it
    printf("NAV %s %s: %d items, Down walk %d steps\n", name, ok ? "PASS" : "FAIL", n, np);
    if (!ok) failures++;
}


/* Direct debug commands exercise production navigation, with zero synthetic input. */
static void debug_check(int ok,const char *name){printf("DEBUG %s %s\n",ok?"PASS":"FAIL",name);if(!ok)failures++;}
static int duo_calls, duo_choice;
static char duo_game[65];
static int mock_duo(const char *id, int alternate)
{
    duo_calls++;
    duo_choice = alternate;
    snprintf(duo_game, sizeof duo_game, "%s", id);
    return 0;
}
static void debug_suite(const char *mode)
{
    extern void ui_test_debug_state(int *,char[65]);
    extern void ui_mock_debug_calls(int*,int*,int*,char[65]);
    int section,launch,resume,quit;char id[65];ui_test_info_t t;
    if(!strcmp(mode,"routes")){
        static const char*targets[]={"dashboard.home","dashboard.games","dashboard.emulated","dashboard.apps","dashboard.store","dashboard.settings"};
        for(int i=0;i<6;i++){int rc=ui_debug_navigate(targets[i],0);settle(200);ui_test_info(&t);debug_check(rc==0&&t.screen==i&&!t.npages&&!t.dlg,targets[i]);}
        static const char*names[]={"storage","account","stores","network","engines","system","theme","screensaver"};
        for(int i=0;i<8;i++){char target[80];snprintf(target,sizeof target,"dashboard.settings.%s",names[i]);int rc=ui_debug_navigate(target,0);settle(200);ui_test_info(&t);ui_test_debug_state(&section,id);debug_check(rc==0&&t.screen==5&&section==i&&t.focus==600+i&&!t.npages&&!t.dlg,target);}
        debug_check(ui_debug_navigate("dashboard.home",0)==0,"repeat route clears settings");
        debug_check(ui_debug_navigate(0,0)==-2&&ui_debug_navigate("unknown",0)==-2&&ui_debug_navigate("dashboard.settings.nope",0)==-2&&ui_debug_navigate("dashboard.home","bad")==-2,"invalid route/id misuse");
        debug_check(ui_debug_navigate("app",0)==-2&&ui_debug_navigate("app","../bad")==-2&&ui_debug_navigate("app","not.installed")==-4,"invalid/missing launch id");
        debug_check(ui_debug_navigate("app","dev.retro.nesbox")==-38,"engine launch unsupported");
    }else if(!strcmp(mode,"installed")){
        struct pin_dashboard_info d;
        float rect[4];
        cur_pad = 1;
        unsigned x = ui_pad_xy(1,0,0);
        debug_check(x == UIK_INFO && ui_pad_xy(0,1,0) == UIK_ALT && ui_pad_xy(1,0,1) == UIK_ALT, "pad shortcuts and keyboard overlay");
        for (int cart = 0; cart <= 1; cart++) {
            ui_debug_navigate(cart ? "dashboard.emulated" : "dashboard.games",0); settle(500);
            ui_test_set_focus(cart ? 1205 : 1200); settle(300);
            key(x); settle(300); ui_test_info(&t);
            debug_check(t.npages == 1 && t.page_type == 1, cart ? "X opens cart details" : "X opens game details");
            key(UIK_BACK); settle(300);
        }
        ui_debug_navigate("dashboard.apps",0); settle(500);
        int app = 4200;
        while (app < 4232 && ui_test_item_rect(app,rect)) app++;
        debug_check(app < 4232, "installed app visible");
        ui_test_set_focus(app); settle(300); key(x); settle(300); ui_test_info(&t);
        debug_check(t.npages == 1 && t.page_type == 11, "X opens app details");
        key(UIK_BACK); settle(300);
        int current = !pin_shell_dashboard_get(0,&d) && d.running ? 0 : 1;
        int other = 1 - current;
        ui_test_set_focus(18400 + current); settle(700); dump("installed_dashboards");
        key(UIK_OK); settle(300); ui_test_info(&t);
        debug_check(t.npages == 1 && t.focus == 18450, "A opens current dashboard details");
        key(UIK_OK); settle(300); ui_test_info(&t);
        debug_check(!t.npages && !t.dlg && t.focus == 18400 + current, "current dashboard returns to Apps");
        ui_test_set_focus(18400 + other); settle(400); key(x); settle(400);
        ui_test_info(&t); ui_test_debug_state(&section,id); dump("dashboard_details");
        debug_check(!pin_shell_dashboard_get(other,&d) && !strcmp(d.id,id) && t.npages == 1 && t.focus == 18451, "X opens correct dashboard");
        extern int ui_mock_once_calls;
        key(UIK_OK); settle(200);
        debug_check(ui_mock_once_calls==1 && !pin_shell_dashboard_get(current,&d) && d.running,
                    "Open once targets the selected dashboard without changing the default");
        key(UIK_RIGHT); settle(200); ui_test_info(&t);
        debug_check(t.focus==18450, "Make default remains a separate action");
        key(UIK_OK); settle(300); ui_test_info(&t);
        debug_check(t.dlg && t.focus == 900, "switch defaults to Cancel");
        key(UIK_BACK); settle(300);
        debug_check(!pin_shell_dashboard_get(other,&d) && !d.running, "cancel keeps dashboard");
        key(UIK_OK); settle(300); ui_test_set_focus(901); key(UIK_OK); settle(300);
        debug_check(!pin_shell_dashboard_get(other,&d) && d.running, "confirm selects dashboard");
        ui_mock_debug_calls(&launch,&resume,&quit,id);
        debug_check(!launch && !resume && !quit, "details did not launch an app");
    }else if(!strcmp(mode,"duo")){
        const char *game = "com.idsoftware.quake";
        ui_duo_launch = mock_duo;
        float rect[4];
        extern void ui_test_store_page(const char *);
        ui_debug_navigate("dashboard.home", 0); settle(400);
        ui_test_set_focus(1001); settle(300);
        debug_check(ui_test_item_rect(15, rect) < 0, "solo game has no Duo button");
        key(UIK_ALT); ui_test_info(&t);
        debug_check(!t.dlg, "solo tile ignores Duo shortcut");
        ui_test_set_focus(1000); settle(500);
        debug_check(!ui_test_item_rect(15, rect), "Home shows Play Duo for the selected game");
        dump("duo_home");
        key(UIK_ALT); ui_test_info(&t);
        debug_check(t.dlg && !duo_calls, "shelf Y opens picker");
        key(UIK_BACK);
        ui_test_set_focus(10); settle(200); key(UIK_RIGHT); ui_test_info(&t);
        debug_check(t.focus == 15, "Home places Play Duo before Details");
        key(UIK_OK); ui_test_info(&t);
        debug_check(t.dlg && !duo_calls, "Home button opens picker");
        key(UIK_BACK);
        ui_debug_navigate("dashboard.games", 0); settle(400);
        ui_test_set_focus(1200); settle(300);
        dump("duo_games");
        press_hid(0x15); settle(200); ui_test_info(&t);
        debug_check(t.dlg && !duo_calls, "Games R opens picker");
        key(UIK_BACK);
        ui_debug_navigate("dashboard.emulated", 0); settle(500);
        ui_test_set_focus(1205); settle(300);
        key(UIK_ALT); ui_test_info(&t);
        debug_check(t.dlg && !duo_calls, "cart Y opens picker for an engine-run game");
        key(UIK_BACK);
        ui_debug_navigate("dashboard.store", 0); settle(500);
        ui_test_store_page(game);
        for (int wait = 0; wait < 20 && ui_test_item_rect(729, rect); wait++) settle(100);
        settle(200);
        debug_check(!ui_test_item_rect(729, rect), "Store shows Play Duo for installed game");
        dump("duo_store");
        ui_test_set_focus(729); settle(200); key(UIK_OK); ui_test_info(&t);
        debug_check(t.dlg && !duo_calls, "Store button opens picker");
        key(UIK_BACK);
        for (int i = 0; i < 3; i++) {
            debug_check(ui_debug_navigate("dashboard.details", game) == 0, "open Duo-capable title");
            settle(300);
            key(UIK_RIGHT);
            ui_test_info(&t);
            debug_check(t.focus == 719, "Play Duo next to Play");
            key(UIK_OK);
            ui_test_info(&t);
            debug_check(t.dlg && duo_calls == (i == 2), "mode picker opens before launch");
            for (int j = 0; j < i; j++) key(UIK_RIGHT);
            key(UIK_OK);
            ui_test_info(&t);
            debug_check(!t.dlg && duo_calls == i && (!i || (duo_choice == i - 1 && !strcmp(duo_game, game))),
                        i == 0 ? "cancel" : i == 1 ? "co-op" : "deathmatch");
        }
        debug_check(ui_debug_navigate("app",game)==0, "normal launch");
        ui_mock_debug_calls(&launch,&resume,&quit,id);
        debug_check(duo_calls==2 && launch==1 && !strcmp(id,game), "ordinary Play stays solo");
    }else if(!strcmp(mode,"details")){
        debug_check(ui_debug_navigate("dashboard.details","com.idsoftware.quake")==0,"game details accepted");settle(200);ui_test_info(&t);ui_test_debug_state(&section,id);debug_check(t.screen==1&&t.page_type==1&&!strcmp(id,"com.idsoftware.quake"),"exact installed game page/id");
        // engines and apps have a page of their own (page type 11, PG_ITEM), not the Storage dialog
        debug_check(ui_debug_navigate("dashboard.details","dev.pinstant.calculator")==0,"app details accepted");settle(200);ui_test_info(&t);ui_test_debug_state(&section,id);debug_check(t.screen==3&&t.page_type==11&&!t.dlg&&!strcmp(id,"dev.pinstant.calculator"),"exact installed app page/id");
        debug_check(ui_debug_navigate("dashboard.details","dev.retro.nesbox")==0,"engine details accepted");settle(200);ui_test_info(&t);ui_test_debug_state(&section,id);debug_check(t.screen==5&&section==4&&t.page_type==11&&!t.dlg&&!strcmp(id,"dev.retro.nesbox"),"exact installed engine page/id");
        {extern int ui_test_open_app_dlg(const char *);debug_check(ui_test_open_app_dlg("dev.retro.nesbox")==0,"action dialog opened");settle(200);}
        debug_check(ui_debug_navigate("dashboard.home",0)==-11,"busy dialog preserved");
    }else if(!strcmp(mode,"app")){
        debug_check(ui_debug_navigate("app","dev.pinstant.calculator")==0,"normal modal launch accepted");ui_mock_debug_calls(&launch,&resume,&quit,id);debug_check(launch==1&&!resume&&!quit&&!strcmp(id,"dev.pinstant.calculator"),"normal shell launch exact id");
    }else if(!strcmp(mode,"resume")){
        // the kernel flags the game in memory as "saves changed" (against its older card copy): no question for that one
        {extern void ui_mock_ram_saves_changed(int);ui_mock_ram_saves_changed(1);settle(200);}
        debug_check(ui_debug_navigate("app","dev.lumen.neondrift")==0,"resume accepted");ui_test_info(&t);ui_mock_debug_calls(&launch,&resume,&quit,id);debug_check(!t.dlg&&!launch&&resume==1&&!quit&&!strcmp(id,"dev.lumen.neondrift"),"normal resume exact id, no saves question for the game in memory");
    }else if(!strcmp(mode,"confirm")){
        debug_check(ui_debug_navigate("app","dev.pinstant.blockdrop")==0,"normal suspend conflict handled");ui_test_info(&t);ui_mock_debug_calls(&launch,&resume,&quit,id);debug_check(t.dlg&&!launch&&!resume&&!quit,"confirmation shown without launch or quit");debug_check(ui_debug_navigate("dashboard.home",0)==-11,"confirm cannot be bypassed");
    }else if(!strcmp(mode,"job")){
        debug_check(ui_storage&&ui_storage->uninstall&&!ui_storage->uninstall("com.orbit.starminer",1),"mock real storage job started");debug_check(ui_debug_navigate("dashboard.home",0)==-11,"storage job busy");
    }else if(!strcmp(mode,"unavailable")){
        ui_suspend();debug_check(ui_debug_navigate("dashboard.home",0)==-38,"inactive UI unavailable");debug_check(!ui_resume(),"UI restored normally");
    }else debug_check(0,"unknown suite");
}

// UI_HOST_THEME='{"mode": "light", "glass": "simple", ...}': the console's
// theme.json for this run, read and written through the UI's own store hooks
// (what Settings > Theme saves on a console). Other files are kept in memory.
static struct { char name[32], data[9216]; int len; } host_files[8];
static int host_nfiles;
static int host_store_read(const char *name, char *buf, int cap)
{
    for (int i = 0; i < host_nfiles; i++)
        if (!strcmp(host_files[i].name, name)) {
            int n = host_files[i].len < cap ? host_files[i].len : cap;
            memcpy(buf, host_files[i].data, (size_t)n);
            return n;
        }
    return -1;
}
static int host_store_write(const char *name, const char *buf, int len)
{
    int i = 0;
    while (i < host_nfiles && strcmp(host_files[i].name, name)) i++;
    if (i == 8 || len < 0 || len > (int)sizeof host_files[0].data) return -1;
    if (i == host_nfiles) { snprintf(host_files[i].name, sizeof host_files[i].name, "%s", name); host_nfiles++; }
    memcpy(host_files[i].data, buf, (size_t)len);
    host_files[i].len = len;
    if (getenv("UI_HOST_STORE_LOG")) printf("STORE %s %.*s\n", name, len, buf);
    return len;
}

// Settings > Network: the mini-dash request (sys_open_page Wi-Fi) and the link
// net_info reports. x:wifi | x:wired | x:none  the link;  x:=<n>  assert the
// requests so far (the OS opens its page over us; here nothing pauses);
// x:offline | x:online  the mock shell's network state.
static int host_net_opens, host_net_mode = 1;
static int host_open_net(void) { host_net_opens++; printf("NETPAGE request %d\n", host_net_opens); return 0; }
static int host_net_link(ui_net_link_t *o)
{
    if (host_net_mode < 0) return -1;
    memset(o, 0, sizeof *o);
    o->wifi = host_net_mode == 1;
    if (o->wifi) { snprintf(o->ssid, sizeof o->ssid, "Johnston Home"); o->rssi_dbm = -58; o->channel = 36; }
    return 0;
}

#include "wifi_test.inc"

static int host_polls;
static void poll_update(void) { ++host_polls; }
static int host_services(void)
{
    struct pin_dash_services cfg = { .size=sizeof cfg, .default_scale=200,
        .delivery="Use the card exporter on a computer.", .poll_updates=poll_update };
    assert(ui_bind_services(NULL) < 0);
    cfg.size--;
    assert(ui_bind_services(&cfg) < 0);
    cfg.size++;
    cfg.capabilities = PIN_DASH_INSTALL;
    assert(ui_bind_services(&cfg) < 0);
    cfg.capabilities = PIN_DASH_BROWSE | PIN_DASH_INSTALL;
    assert(ui_bind_services(&cfg) < 0);
    cfg.capabilities = PIN_DASH_AUTO_UPDATE;
    assert(ui_bind_services(&cfg) < 0);
    cfg.capabilities = 0;
    return ui_bind_services(&cfg);
}
static int host_services_run(void)
{
    cur_pad = 1;
    settle(450);
    assert(host_polls && ugfx_w() == 960 && ugfx_h() == 540);
    const char *pages[] = { "dashboard.store", "dashboard.settings.stores",
        "dashboard.settings.network", "dashboard.settings.system" };
    for (int i = 0; i < 4; ++i) {
        assert(!ui_debug_navigate(pages[i], NULL));
        settle(500);
        dump(pages[i]);
    }
    puts("Dashboard services passed");
    return 0;
}

int main(int argc, char **argv)
{
    outdir = argc > 1 ? argv[1] : ".";
    ui_clock_us = host_us;
    ui_mock_storage_install();               // Settings > Storage against the mock
    ui_open_net_settings = host_open_net;
    ui_net_link = host_net_link;
    if (getenv("UI_HOST_AUTO_GAMES")) {
        ui_auto_games = &auto_host_api; ui_store_read = auto_host_read; ui_store_write = auto_host_write;
    }
    if (getenv("UI_HOST_THEME") || getenv("UI_HOST_STORE")) {
        const char *th = getenv("UI_HOST_THEME"), *cn = getenv("UI_HOST_FX_CANARY");
        ui_store_read = host_store_read; ui_store_write = host_store_write;
        if (th) host_store_write("theme.json", th, (int)strlen(th));
        if (cn) host_store_write("fx_trial", cn, (int)strlen(cn));
    }
    if (getenv("UI_HOST_NOCUTS")) { extern void ugfx_test_cuts(int); ugfx_test_cuts(0); }
#ifdef TEST_MINIMAL_DASH
    extern const struct pin_dash_layout minimal_layout;
    extern void pin_dashboard_set_layout(const struct pin_dash_layout *);
    pin_dashboard_set_layout(&minimal_layout);
#endif
    if (getenv("UI_HOST_SERVICES") && host_services()) return 1;
    if (ui_init(1920, 1080)) { printf("ui_init failed\n"); return 1; }
    { extern int ui_stay; if (getenv("UI_HOST_STAY")) ui_stay = 1; }   // resident: launches return without a suspend/resume
    if (getenv("UI_HOST_SERVICES")) return host_services_run();
    if (getenv("UI_HOST_WIFI")) return wifi_test_run();
    const char *steps_buf[512];
    const char **steps = tour;
    if (argc > 2) {
        FILE *f = fopen(argv[2], "r");
        static char lines[512][128];
        int n = 0;
        while (f && n < 511 && fgets(lines[n], sizeof lines[n], f)) {
            lines[n][strcspn(lines[n], "\r\n")] = 0;
            if (lines[n][0]) { steps_buf[n] = lines[n]; n++; }
        }
        steps_buf[n] = 0;
        steps = steps_buf;
        if (f) fclose(f);
    }
    uint64_t t0 = host_us();
    int frames = 0;
    for (int i = 0; steps[i]; i++) {
        const char *s = steps[i];
        if (s[0] == 'K') { frame(key_bit(s + 2), hid_rep, 16); frame(0, hid_rep, 16); frames += 2; }
        else if (s[0] == 'H') { press_hid((unsigned)strtol(s + 2, 0, 16)); frames += 2; }
        else if (s[0] == 'T') {
            for (const char *c = s + 2; *c; c++) {
                unsigned u = *c >= 'a' && *c <= 'z' ? 0x04 + (unsigned)(*c - 'a') : *c == ' ' ? 0x2C : 0;
                if (u) press_hid(u);
            }
        }
        else if (s[0] == 'W') { settle(atoi(s + 2)); }
        else if (s[0] == 'E') { // Open a collection through normal routes (or mock-only page setup).
            if (!strncmp(s + 2, "dashboard.", 10)) {
                char tg[120];                // "E:dashboard.details <id>": a route with an id
                snprintf(tg, sizeof tg, "%s", s + 2);
                char *sp = strchr(tg, ' ');
                if (sp) *sp++ = 0;
                if (ui_debug_navigate(tg, sp)) { puts("COLLECTION ROUTE FAIL"); failures++; }
            } else {
                if (!strcmp(s + 2, "library")) {
                    pin_shell_sign_in(); settle(9200); struct pin_account account; pin_shell_account(&account);
                }
                extern void ui_test_collection_page(const char *);
                ui_test_collection_page(s + 2);
            }
            settle(600);
        }
        else if (s[0] == 'a') { // a:<item id>,<cards|covers>: actual rendered geometry + shared control.
            // the card's art (its focusable is the whole glass card, art and text: 12-11)
            extern int ui_test_card_art(int id, float r[4]);
            float r[4] = {0}, control[4]; int id = atoi(s + 2);
            const char *mode = strchr(s + 2, ',');
            int covers = mode && !strcmp(mode + 1, "covers");
            float ratio = covers ? 1.5f : 9.0f / 16;
            ui_test_card_art(id, r); frame(0, hid_rep, 16); frames++;
            int ok = !ui_test_card_art(id, r) && !ui_test_item_rect(69, control) &&
                r[2] > 0 && r[3] / r[2] > ratio - 0.001f && r[3] / r[2] < ratio + 0.001f;
            printf("COLLECTION %s: %s (%.1f x %.1f)\n", s + 2, ok ? "PASS" : "FAIL", r[2], r[3]);
            if (!ok) failures++;
        }
        else if(s[0]=='B') {debug_suite(s+2);}
        else if(s[0]=='L') {
            extern void ui_test_sideload_update(void);
            extern void ui_mock_adopt_fault(int);
            extern int ui_mock_adopt_queued(void),ui_mock_adopt_linked(void);
            const char *v=s+2;
            if(!strcmp(v,"request"))ui_test_sideload_update();
            else if(!strcmp(v,"request-all")){extern void ui_test_sideload_update_all(void);ui_test_sideload_update_all();}   // with "All stores" selected
            else if(!strncmp(v,"adopt-store=",12)){extern int ui_test_adopt_store(void);     // the store the confirm dialog attaches it to (-1: no dialog)
                int got=ui_test_adopt_store(),ok=got==atoi(v+12);
                printf("SIDELOAD %s: %s (%d)\n",v,ok?"PASS":"FAIL",got);if(!ok)failures++;}
            else if(!strncmp(v,"inbox=",6)){extern void ui_mock_inbox(int);ui_mock_inbox(atoi(v+6));}
            else if(!strncmp(v,"engine-gone=",12)){extern void ui_mock_engine_gone(const char *);ui_mock_engine_gone(v+12);}
            else if(!strncmp(v,"engine-delay=",13)){extern void ui_mock_engine_delay(int);ui_mock_engine_delay(atoi(v+13));}
            else if(!strncmp(v,"bridge-art=",11)){extern void ui_mock_bridge_art(int);ui_mock_bridge_art(atoi(v+11));}
            else if(!strncmp(v,"bridge-tiles-with-art=",22)){extern int ui_test_bridge_art(void);
                int got=ui_test_bridge_art(),ok=got==atoi(v+22);
                printf("SIDELOAD %s: %s (%d)\n",v,ok?"PASS":"FAIL",got);if(!ok)failures++;}
            else if(!strncmp(v,"store-page=",11)){extern void ui_test_store_page(const char *);ui_test_store_page(v+11);settle(400);}
            else if(!strncmp(v,"pages=",6)||!strncmp(v,"toasts=",7)){   // pages=<n> open pages, toasts=<n> on screen
                extern int ui_test_toasts(void);
                ui_test_info_t ti;ui_test_info(&ti);
                int got=v[0]=='p'?ti.npages:ui_test_toasts(),ok=got==atoi(strchr(v,'=')+1);
                printf("SIDELOAD %s: %s (%d)\n",v,ok?"PASS":"FAIL",got);if(!ok)failures++;}
            else if(!strcmp(v,"scan-mark")||!strncmp(v,"scans<=",7)||!strncmp(v,"scans>=",7)||!strcmp(v,"on-worker")){   // card reads by the UI since the mark
                extern void ui_mock_scans(int *,int *);extern void ui_mock_worker_reads(int *);
                static int m0,m1,mw;int a0,a1,aw;ui_mock_scans(&a0,&a1);ui_mock_worker_reads(&aw);
                if(v[4]=='-'){m0=a0;m1=a1;mw=aw;}
                else if(v[0]=='o'){int ok=a0-m0==0&&a1-m1==0&&aw-mw>=2;   // both lists read again, by a worker, none in a frame
                    printf("SIDELOAD %s: %s (in a frame: suspended %d conflicts %d; on a worker %d)\n",v,ok?"PASS":"FAIL",a0-m0,a1-m1,aw-mw);if(!ok)failures++;}
                else{int lim=atoi(v+7),ok=v[5]=='<'?a0-m0<=lim&&a1-m1<=lim:a0-m0>=lim;   // >=: the suspended list was read again
                    printf("SIDELOAD %s: %s (suspended list %d, conflicts %d)\n",v,ok?"PASS":"FAIL",a0-m0,a1-m1);if(!ok)failures++;}
            }
            else if(!strcmp(v,"no-dialog")||!strcmp(v,"dialog")){
                ui_test_info_t ti;ui_test_info(&ti);
                int ok=(ti.dlg!=0)==!strcmp(v,"dialog");
                printf("SIDELOAD %s: %s (dlg %d)\n",v,ok?"PASS":"FAIL",ti.dlg);if(!ok)failures++;
            }
            else if(!strcmp(v,"install-fail"))ui_mock_adopt_fault(1);
            else if(!strcmp(v,"origin-fail"))ui_mock_adopt_fault(2);
            else {
                int ok=!strcmp(v,"not-queued")?ui_mock_adopt_queued()==0:
                       !strcmp(v,"queued")?ui_mock_adopt_queued()==1:
                       !strcmp(v,"linked")?ui_mock_adopt_linked()==1:
                       !strcmp(v,"unlinked")?ui_mock_adopt_linked()==0:0;
                printf("SIDELOAD %s: %s\n",v,ok?"PASS":"FAIL");if(!ok)failures++;
            }
        }
        else if (s[0] == 'U') { // game-updater fixture controls/assertions
            const char *v = s + 2;
            if (!strcmp(v, "busy")) auto_host_mode = 1;
            else if (!strcmp(v, "unknown")) auto_host_mode = 2;
            else if (!strcmp(v, "idle")) auto_host_mode = 0;
            else if (!strcmp(v, "fail_save")) auto_host_write_fail = 1;
            else if (!strcmp(v, "good_save")) auto_host_write_fail = 0;
            else if (!strcmp(v, "mark")) auto_host_mark = auto_host_set_calls;
            else {
                int ok = !strcmp(v, "expect_on") ? auto_host_enabled == 1 :
                    !strcmp(v, "expect_off") ? auto_host_enabled == 0 :
                    !strcmp(v, "unchanged") ? auto_host_mark == auto_host_set_calls :
                    !strcmp(v, "kept_on") ? strstr(auto_host_saved, "\"auto_update_games\": 1") != 0 :
                    !strcmp(v, "kept_off") ? strstr(auto_host_saved, "\"auto_update_games\": 0") != 0 : 0;
                printf("AUTO %s: %s\n", v, ok ? "PASS" : "FAIL"); if (!ok) failures++;
            }
        }
        else if (s[0] == 'v') {             // v:<name><=|>><n>  a value of the UI: store-items, tb-boxes, tb-active, tb-scroll,
            extern int ui_test_store_type(int), ui_test_textbox(int), ui_test_cart_section(int), ui_test_cart_check(int), ui_test_cards(int);   // cart-sections, cart-sorted, jump-dialog, jump-focus
            char nm[32]; int i = 0;
            const char *p = s + 2;
            while (*p && *p != '=' && *p != '>' && *p != '<' && i < 31) nm[i++] = *p++;
            nm[i] = 0;
            char op = *p ? *p++ : '=';
            int want = atoi(p), got = -999;
            if (!strcmp(nm, "store-items")) got = ui_test_store_type(-1);
            else if (!strcmp(nm, "tb-boxes")) got = ui_test_textbox(0);
            else if (!strcmp(nm, "tb-active")) got = ui_test_textbox(1) != 0;
            else if (!strcmp(nm, "tb-scroll")) got = ui_test_textbox(2);
            else if (!strcmp(nm, "art-blur")) { extern int ugfx_test_art_blur(void); got = ugfx_test_art_blur(); }
            else if (!strcmp(nm, "blur-pct")) { extern int ui_test_blur_pct(void); got = ui_test_blur_pct(); }
            else if (!strcmp(nm, "card-panels")) got = ui_test_cards(0);
            else if (!strcmp(nm, "cart-badges")) got = ui_test_cards(1);
            else if (!strcmp(nm, "cart-sections")) got = ui_test_cart_section(-1);
            else if (!strcmp(nm, "cart-sorted")) got = ui_test_cart_check(0);
            else if (!strcmp(nm, "jump-dialog")) got = ui_test_cart_check(1);
            else if (!strcmp(nm, "jump-focus")) got = ui_test_cart_check(2);
            else if (!strncmp(nm, "carts-", 6) || !strncmp(nm, "sys-", 4) || !strcmp(nm, "engine-dialog")) {   // the Carts rows and a system's page
                extern int ui_test_carts(int);
                static const char *cn[] = { "carts-rows", "carts-row", "sys-shown", "sys-all", "sys-sort", "sys-filter", "sys-first", "sys-sorted", "engine-dialog", "sys-engine", "sys-first-focused", "carts-on-cart", "carts-provider", 0 };
                for (int q = 0; cn[q]; q++) if (!strcmp(nm, cn[q])) got = ui_test_carts(q);
            }
            int ok = op == '>' ? got > want : op == '<' ? got < want : got == want;
            printf("VALUE %s: %s (%d)\n", s + 2, ok ? "PASS" : "FAIL", got);
            if (!ok) failures++;
        }
        else if (s[0] == 't') {             // t:<label>,<frames>[,cards-off]  time frames scrolling down then up (ms per frame)
            extern int ui_test_cards(int);
            int nf = strchr(s, ',') ? atoi(strchr(s, ',') + 1) : 120;
            if (strstr(s, ",cards-off")) ui_test_cards(3);
            uint64_t t0 = host_us();
            for (int k = 0; k < nf; k++) frame(k < nf / 2 ? UIK_DOWN : UIK_UP, hid_rep, 16);
            uint64_t t1 = host_us();
            ui_test_cards(2);
            printf("FRAME TIME %s: %.2f ms per frame (%d frames)\n", s + 2, (t1 - t0) / 1000.0 / nf, nf);
            frames += nf;
        }
        else if (s[0] == 'x') {             // x:wifi | x:wired | x:none  the link;  x:=<n>  mini-dash requests so far
            if (s[2] == '=') {
                int ok = host_net_opens == atoi(s + 3);
                printf("NETPAGE %s: %d request(s) (want %s)\n", ok ? "PASS" : "FAIL", host_net_opens, s + 3);
                if (!ok) failures++;
            } else if (!strcmp(s + 2, "offline") || !strcmp(s + 2, "online")) {
                extern int ui_mock_net_state;
                ui_mock_net_state = s[3] == 'f' ? PIN_NET_NO_LINK : PIN_NET_ONLINE;
            } else host_net_mode = !strcmp(s + 2, "wifi") ? 1 : !strcmp(s + 2, "wired") ? 0 : -1;
        }
        else if (!strncmp(s, "Z:scale,", 8)) {
            int scale = atoi(s + 8);
            debug_check(scale > 0 && ugfx_w() == 192000 / scale && ugfx_h() == 108000 / scale, s);
            if (strstr(s, ",saved")) {
                char js[640], field[40];
                int len = host_store_read("theme.json", js, sizeof js - 1);
                js[len < 0 ? 0 : len] = 0;
                snprintf(field, sizeof field, "\"ui_scale\": %d", scale);
                debug_check(strstr(js, field) != NULL, "saved UI scale");
            }
        }
        else if (s[0] == 'D') dump(s + 2);
        else if (s[0] == 'S') state(s + 2);
        else if (s[0] == 'N') navcheck(s + 2);
        else if (s[0] == 'V') {             // V:native | V:carts (V:emulated): classify every rendered game from backend metadata
            int want = !strcmp(s + 2, "emulated") || !strcmp(s + 2, "carts"), count = 0, ok = 1;
            char previous[33] = "", completed[32][33]; int ncompleted = 0;
            for (int j = 0, id, zone, lr; ui_test_item(j, &id, &zone, &lr) == 0; j++) {
                int app = ui_test_game_app(id);
                if (app < 0 || zone != 1) continue;
                struct pin_app_info game;
                if (pin_shell_app_get(app, &game)) { ok = 0; continue; }
                int emu = game.format[0] != 0;      // Carts: needs an engine, any format
                if (emu != want) { printf("GAME FILTER FAIL: %s in %s\n", game.id, s + 2); ok = 0; }
                if (want && strcmp(previous, game.format)) {
                    for (int k = 0; k < ncompleted; k++) if (!strcmp(completed[k], game.format)) ok = 0;
                    if (previous[0] && ncompleted < 32) snprintf(completed[ncompleted++], 33, "%s", previous);
                    snprintf(previous, sizeof previous, "%s", game.format);
                }
                count++;
            }
            if (!count) ok = 0;
            printf("GAME FILTER %s: %s (%d games)\n", s + 2, ok ? "PASS" : "FAIL", count);
            if (!ok) failures++;
        }
        else if (s[0] == 'X') { // X:<min registered game tiles>, includes offscreen navigation
            int id,z,lr,n=0;
            for (int k=0;ui_test_item(k,&id,&z,&lr)==0;k++)
                if (ui_test_game_app(id)>=0) n++;
            int ok=n>=atoi(s+2);
            printf("LARGE LIBRARY: %s (%d registered games)\n",ok?"PASS":"FAIL",n);
            if(!ok) failures++;
        }
        else if (s[0] == 'I') {             // I:<name> list last frame's focusable items
            int id, z, lr;
            printf("ITEMS %s:", s + 2);
            for (int k = 0; ui_test_item(k, &id, &z, &lr) == 0; k++) printf(" %d/%d%s", id, z, lr ? "lr" : "");
            printf("\n");
        }
        else if (s[0] == 'P') {             // P:<n> assert n pages are open (else a failure)
            ui_test_info_t t;
            ui_test_info(&t);
            if (t.npages != atoi(s + 2)) { printf("PAGES FAIL: %d open, want %s\n", t.npages, s + 2); failures++; }
        }
        else if (s[0] == 'F') { ui_test_set_focus(atoi(s + 2)); settle(200); }
        else if (s[0] == 'e') { ui_test_list_state(atoi(s + 2)); settle(300); }   // e:<0|1|2|3> the Storage list's loading, empty, error states
        else if (s[0] == 'u') {             // u:<label>,<min rows in the list>,<max rows laid out>[,<min focused row>[,<max focused row>]]
            // the Storage list (ui_list.h): it is virtualised (what a frame lays out does not grow with the list)
            // and the focus is where the keys should have put it; also times frames of the UI alone.
            int cnt, rows, gets, cur, a[4] = { 0, 1 << 30, -1, 1 << 30 }, k = 0;
            float sc;
            char lab[64];
            snprintf(lab, sizeof lab, "%s", s + 2);
            char *c = strchr(lab, ',');
            if (c) *c = 0;
            ui_test_list(&cnt, &rows, &gets, &cur, &sc);
            for (const char *p = strchr(s + 2, ','); p && k < 4; p = strchr(p + 1, ','))
                a[k++] = !strncmp(p + 1, "last", 4) ? cnt - 1 : atoi(p + 1);
            uint64_t t0 = host_us();
            for (int i = 0; i < 20; i++) frame(0, hid_rep, 16);
            double ms = (host_us() - t0) / 20000.0;
            frames += 20;
            int ok = cnt >= a[0] && rows <= a[1] && cur >= a[2] && cur <= a[3];
            printf("LIST %s %s: %d rows, %d laid out, %d get() calls, focus row %d, scroll %.0f, %.2f ms a frame (host, UI and software drawing)\n",
                   lab, ok ? "PASS" : "FAIL", cnt, rows, gets, cur, sc, ms);
            if (!ok) failures++;
        }
        else if (s[0] == 'f') ring_audit(s + 2);       // f:<label>  measure the focus highlight of the focused item
        else if (s[0] == 'w') {                         // w:<label>,<KEY>,<n>  press KEY up to n times, measuring after each (stops when the focus stays)
            char lab[48]; snprintf(lab, sizeof lab, "%s", s + 2);
            char *c1 = strchr(lab, ','), *c2 = c1 ? strchr(c1 + 1, ',') : 0;
            if (c1 && c2) {
                *c1 = 0; *c2 = 0;
                int n = atoi(c2 + 1);
                for (int i = 0; i < n; i++) {
                    ui_test_info_t a, b;
                    ui_test_info(&a);
                    frame(key_bit(c1 + 1), hid_rep, 16); frame(0, hid_rep, 16); frames += 2;
                    settle(300);
                    ui_test_info(&b);
                    if (a.focus == b.focus && same_place(&a, &b)) break;
                    char l2[64]; snprintf(l2, sizeof l2, "%s%d", lab, i + 1);
                    ring_audit(l2);
                }
            }
        }
        else if (s[0] == 'l') {                         // l:<glass 0|1|2>,<smoke 0|1>,<high 0|1>  the look (not saved)
            int g = atoi(s + 2), sm = 1, q = 0, bp = -1;     // [,<glass blur %>]
            sscanf(s + 2, "%d,%d,%d,%d", &g, &sm, &q, &bp);
            ui_test_set_look(g, sm, q);
            if (bp >= 0) ui_test_set_glass_blur(bp);
            settle(400);
        }
        else if (s[0] == 'Q') {             // Q:<name> print (and reset) the mock's UI sound counts
            extern int ui_mock_sounds[8];
            static const char *nm[8] = { "move", "select", "back", "tab", "error", "launch", "boot", "?" };
            printf("SOUNDS %s:", s + 2);
            for (int k = 0; k < 8; k++) if (ui_mock_sounds[k]) printf(" %s=%d", nm[k], ui_mock_sounds[k]);
            printf("\n");
            memset(ui_mock_sounds, 0, sizeof ui_mock_sounds);
        }
        else if (s[0] == 'J') {             // J:keys | J:pad | J:nintendo | J:nintendo-xbox | J:playstation | J:generic  (the input used last)
            cur_pad = strcmp(s + 2, "keys") != 0;
            cur_style = !strncmp(s + 2, "nintendo", 8) ? UI_PAD_NINTENDO : !strcmp(s + 2, "playstation") ? UI_PAD_PLAYSTATION
                      : !strcmp(s + 2, "generic") ? UI_PAD_GENERIC : UI_PAD_XBOX;
            cur_swap = !strcmp(s + 2, "nintendo");   // a Switch pad on its default Nintendo layout; nintendo-xbox: set to Xbox
        }
        else if (s[0] == 'R') {             // R:<id>,<tab> the focus glow is visible on all four sides of <id>,
            // also over neighbours drawn after it: 40 px outside each edge (inside a neighbour) gets pinker (R-G) than with <tab> focused
            int id = atoi(s + 2), oth = strchr(s, ',') ? atoi(strchr(s, ',') + 1) : 0;
            float r[4];
            int px[4], py[4], base[4], with[4], ok = 1;
            int was = ui_test_set_highlight(0);     // this measures the outline's glow; the smoke ring is checked by eye
            // <id> first (it may scroll its list), then <other> (a tab: no scrolling) for the base
            ui_test_set_focus(id); settle(700);
            if (ui_test_item_rect(id, r)) { printf("GLOW FAIL: item %d not drawn\n", id); failures++; ui_test_set_highlight(was); continue; }
            ui_test_set_focus(oth); settle(700);
            px[0] = (int)(r[0] + r[2] + 40); py[0] = (int)(r[1] + r[3] / 2);    // right
            px[1] = (int)(r[0] - 40);        py[1] = py[0];                       // left
            px[2] = (int)(r[0] + r[2] / 2);  py[2] = (int)(r[1] - 40);            // top
            px[3] = px[2];                   py[3] = (int)(r[1] + r[3] + 40);     // bottom
            for (int k = 0; k < 4; k++) { uint32_t v = last_rgba[py[k] * last_w + px[k]]; base[k] = (int)(v & 255) - (int)((v >> 8) & 255); }
            ui_test_set_focus(id); settle(700);
            for (int k = 0; k < 4; k++) { uint32_t v = last_rgba[py[k] * last_w + px[k]]; with[k] = (int)(v & 255) - (int)((v >> 8) & 255); }
            static const char *side[4] = { "right", "left", "top", "bottom" };
            printf("GLOW %d:", id);
            for (int k = 0; k < 4; k++) { int d = with[k] - base[k]; printf(" %s %+d", side[k], d); if (d < 12) ok = 0; }
            printf(" -> %s\n", ok ? "PASS" : "FAIL");
            if (!ok) failures++;
            ui_test_set_highlight(was);
        }
        // the mouse (sets J:keys, as the dashboard does on mouse input):
        // M:<dx>,<dy> one move (mouse counts)   A:<x>,<y> put the pointer there (hover)
        // C:L | C:R  click (press, then release)   Y:<n> n wheel clicks in one frame (+ = up)
        // O:<0|1>  assert the pointer is hidden / shown   G:<id> assert the focus   o:<id> assert the hover outline
        else if (s[0] == 'M' || s[0] == 'A' || s[0] == 'C' || s[0] == 'Y') {
            cur_pad = 0;
            if (s[0] == 'M') { m_dx = atoi(s + 2); m_dy = strchr(s, ',') ? atoi(strchr(s, ',') + 1) : 0; frame(0, hid_rep, 16); }
            else if (s[0] == 'A') { ui_test_pointer_warp((float)atoi(s + 2), strchr(s, ',') ? (float)atoi(strchr(s, ',') + 1) : 0); frame(0, hid_rep, 16); }
            else if (s[0] == 'C') { unsigned b = s[2] == 'R' ? 2 : 1; m_down = b; m_held = b; frame(0, hid_rep, 16); m_held = 0; frame(0, hid_rep, 16); }
            else { m_wheel = atoi(s + 2); frame(0, hid_rep, 16); }
            frames++;
        }
        else if (s[0] == 'X') {             // X:install,<id>[,<version>] | X:launch,<id>  a web store command
            extern void ui_mock_web_push(int action, const char *game, int version);
            char g[80] = "";
            const char *c1 = strchr(s, ',');
            if (c1) { snprintf(g, sizeof g, "%s", c1 + 1); char *c2 = strchr(g, ','); if (c2) *c2 = 0; }
            const char *v = c1 ? strchr(c1 + 1, ',') : 0;
            ui_mock_web_push(!strncmp(s + 2, "install", 7) ? UI_WEB_INSTALL : UI_WEB_LAUNCH, g, v ? atoi(v + 1) : 1);
        }
        else if (s[0] == 'Z' && !strncmp(s + 2, "stay,", 5)) ui_mock_stay(!strcmp(s + 7, "on"));   // Z:stay,on|off  the resident dashboard
        else if (s[0] == 'Z' && !strncmp(s + 2, "tabs,", 5)) {   // Z:tabs,on|off|many|rm,<id>  microapp tabs in the mock
            extern void ui_mock_tabs(const char *cmd);
            ui_mock_tabs(s + 7);
            settle(300);
        }
        else if (s[0] == 'Z' && !strncmp(s + 2, "tabs-want,", 10)) {   // Z:tabs-want,<Title|Title|...> (- = none): the app tabs, in order, and they fit the bar
            char names[256];
            float bar[3];
            settle(100);
            int n = ui_test_tabs(names, sizeof names, bar);
            const char *want = s + 12;
            int fits = bar[0] >= (ugfx_w() < 1400 ? 32 : 96) - 0.5f && bar[0] + bar[1] <= bar[2] + 0.5f;
            // One expanded tab, equal icon slots everywhere else, Settings last.
            ui_test_info_t state;
            ui_test_info(&state);
            float active = 0, inactive = 0, edge = bar[0];
            int slots = 1;
            for (int pos = 0; pos < 6 + n; pos++) {
                int screen = pos < 5 ? pos : pos == 5 + n ? 5 : pos + 1;
                float r[4];
                if (ui_test_item_rect(100 + screen, r) || r[0] < edge) { slots = 0; break; }
                if (state.screen == screen) active = r[2];
                else if (!inactive) inactive = r[2];
                else if (inactive != r[2]) slots = 0;
                edge = r[0] + r[2];
            }
            slots = slots && inactive >= 56 && active > inactive && edge <= bar[0] + bar[1];
            if (!slots) printf("TABS FAIL: unexpected icon or title slot geometry on screen %d\n", state.screen);
            int ok = !strcmp(names, !strcmp(want, "-") ? "" : want) && fits && slots;
            printf("TABS %s: %d app tab(s) \"%s\" (want \"%s\"), pill x %.0f w %.0f, status from %.0f%s\n", ok ? "PASS" : "FAIL",
                   n, names, want, bar[0], bar[1], bar[2], fits ? "" : " (OVERLAP)");
            if (!ok) failures++;
        }
        else if (s[0] == 'Z' && !strncmp(s + 2, "tabs-apps,", 10)) {   // Z:tabs-apps,<id>,<0|1>: the Apps tab drew (1) / didn't draw (0) the app last frame
            char id[80];
            snprintf(id, sizeof id, "%s", s + 12);
            char *c = strchr(id, ',');
            int want = c ? atoi(c + 1) : 1;
            if (c) *c = 0;
            int got = ui_test_apps_tab_has(id);
            printf("APPS %s: %s %s on the Apps tab (want %s)\n", got == want ? "PASS" : "FAIL", id, got ? "is" : "is not", want ? "on" : "off");
            if (got != want) failures++;
        }
        else if (s[0] == 'Z' && !strncmp(s + 2, "live,", 5)) {   // Z:live,off|still|view|refuse  the live-view mock
            const char *m = s + 7;                              // ... |run (the game runs on under the dashboard) |end (it ended there)
            if (!strcmp(m, "end")) { ui_mock_live_end(); live_running = 0; }
            else {
                ui_mock_live(!strcmp(m, "still") ? 1 : !strcmp(m, "view") ? 2 : !strcmp(m, "refuse") ? 3 : !strcmp(m, "run") ? 4 : 0);
                live_running = !strcmp(m, "run");
            }
            free(game_frame); game_frame = 0;
        }
        else if (s[0] == 'c') {             // c:off|still|window[,rest]  the card of a game running under the dashboard
            int r[4] = {0}, fr = 0, wh[2] = {0};
            int st = ui_test_live_run(r, &fr);
            char want[32];
            snprintf(want, sizeof want, "%s", s + 2);
            char *c = strchr(want, ',');
            int rest = c && !strcmp(c + 1, "rest");
            if (c) *c = 0;
            int w = !strcmp(want, "texture") ? 3 : !strcmp(want, "window") ? 2 : !strcmp(want, "still") ? 1 : 0;
            int ok = st == w;
            long clear = clear_pixels();
            if (w == 2) ok = ok && clear > 0 && r[0] >= 0 && r[1] >= 0 && r[0] + r[2] <= 1920 && r[1] + r[3] <= 1080;
            else ok = ok && clear == 0;                         // no window: the plane is opaque
            int rests = ui_mock_live_rest(wh);
            if (rest) ok = ok && rests > 0 && wh[0] == r[2] && wh[1] == r[3];
            printf("LIVE CARD %s: %s (want %s) rect %d,%d %dx%d clear %ld frames %d, told to rest %d times at %dx%d\n", ok ? "PASS" : "FAIL",
                   st == 3 ? "texture" : st == 2 ? "window" : st == 1 ? "still" : "off", want, r[0], r[1], r[2], r[3], clear, fr, rests, wh[0], wh[1]);
            if (!ok) failures++;
        }
        else if (s[0] == 'b') {             // b:<game id>  the shell came back from this game (hold Home)
            ui_live_returned(s + 2);
        }
        else if (s[0] == 'n') {             // n:<id>  assert item <id> was NOT drawn last frame
            float r[4];
            int gone = ui_test_item_rect(atoi(s + 2), r) != 0;
            printf("ITEM ABSENT %s: %s\n", gone ? "PASS" : "FAIL", s + 2);
            if (!gone) failures++;
        }
        else if (s[0] == 'r') {             // r:<0|1>  reduce motion
            ui_test_reduce_motion(atoi(s + 2));
        }
        else if (s[0] == 'm') {             // m:<0|1>  assert a morph is (not) running
            int ok = ui_live_morphing() == atoi(s + 2);
            printf("MORPH RUNNING %s: %d (want %s)\n", ok ? "PASS" : "FAIL", ui_live_morphing(), s + 2);
            if (!ok) failures++;
        }
        else if (s[0] == 'q') {             // q:<name>,<frames>,<ms>[,open|close]  dump a frame sequence of a morph and check it
            char nm[64];
            snprintf(nm, sizeof nm, "%s", s + 2);
            char *c1 = strchr(nm, ',');
            int n = 0, ms = 16;
            const char *want = 0;
            if (c1) { *c1 = 0; n = atoi(c1 + 1); char *c2 = strchr(c1 + 1, ','); if (c2) { ms = atoi(c2 + 1); char *c3 = strchr(c2 + 1, ','); if (c3) want = c3 + 1; } }
            float prev = -1, first = -1, last = -1;
            int mono = 1, seen = 0, inside = 1, viewed = 0, holes = 0, falling = 0;
            float peak = 0, turn_at = 0;
            for (int k = 0; k < n; k++) {
                frame(0, hid_rep, k ? ms : 0);
                frames++;
                float r[4], kk; int view;
                if (ui_test_morph(r, &kk, &view)) {
                    if (first < 0) first = kk;
                    if (prev >= 0 && want && ((!strcmp(want, "open") && kk < prev - 0.0001f) || (!strcmp(want, "close") && kk > prev + 0.0001f))) mono = 0;
                    // "cycle" (the resident dashboard): open to the whole screen, the game, and straight back, in one take
                    if (kk > peak) peak = kk;
                    if (prev >= 0 && kk < prev - 0.0001f && !falling) { falling = 1; turn_at = prev; }
                    if (prev >= 0 && kk > prev + 0.0001f && falling) mono = 0;
                    if (r[0] < 0 || r[1] < 0 || r[0] + r[2] > 1920 || r[1] + r[3] > 1080 || ((int)r[2] & 1) || ((int)r[3] & 1)) inside = 0;
                    prev = last = kk; seen++; viewed += view;
                    if (clear_pixels() > 0) holes++;
                    printf("  morph %s %02d: k %.3f rect %.0f,%.0f %.0fx%.0f %s clear %ld\n", nm, k, kk, r[0], r[1], r[2], r[3], view ? "view" : "still", clear_pixels());
                }
                char fn[96];
                snprintf(fn, sizeof fn, "%s_%02d", nm, k);
                dump(fn);
            }
            if (want) {
                int open = !strcmp(want, "open"), cycle = !strcmp(want, "cycle");
                int ok = seen >= 3 && mono && inside &&
                         (cycle ? first < 0.2f && peak > 0.99f && turn_at > 0.99f && last < 0.02f
                                : open ? first < 0.2f && last > 0.99f : first > 0.99f && last < 0.2f) &&
                         (viewed == 0 ? holes == 0 : holes == seen);
                printf("MORPH %s %s: %d frames, k %.3f -> %.3f, %s, %s, %s\n", nm, ok ? "PASS" : "FAIL", seen, first, last,
                       mono ? "one direction" : "NOT one direction", inside ? "on screen" : "OFF SCREEN",
                       viewed ? (holes == seen ? "a window every frame" : "WINDOW MISSING") : (holes ? "PLANE NOT OPAQUE" : "plane opaque"));
                if (!ok) failures++;
            }
        }
        else if (s[0] == 'Z' && !strncmp(s + 2, "bridges", 7)) {   // Z:bridges | Z:bridges-broken | Z:bridges-offer | Z:bridges-none
            extern void ui_mock_bridges(int mode);
            ui_mock_bridges(!strcmp(s + 2, "bridges") ? 1 : !strcmp(s + 2, "bridges-broken") ? 2 : !strcmp(s + 2, "bridges-offer") ? 3 : 0);
        }
        else if (s[0] == 'Z' && (!strcmp(s + 2, "cloud") || !strcmp(s + 2, "devforced"))) { // named mock case
            extern void ui_mock_cloud(int on);
            ui_mock_cloud(!strcmp(s + 2, "cloud"));
            extern void ui_mock_devforced(int on);   // Z:devforced  developer mode forced on by the key file
            if (!strcmp(s + 2, "devforced")) ui_mock_devforced(1);
        }
        else if (s[0] == 'O') {
            float x, y;
            int on = ui_test_pointer(&x, &y), want = atoi(s + 2);
            printf("POINTER %s: %s at %.0f,%.0f (want %s)\n", on == want ? "PASS" : "FAIL", on ? "shown" : "hidden", x, y, want ? "shown" : "hidden");
            if (on != want) failures++;
        }
        else if (s[0] == 'o') {             // o:<id>  assert the item with the pointer's hover outline (0 = none)
            int h = ui_test_pointer_hover(), ok = h == atoi(s + 2);
            printf("HOVER %s: %d (want %s)\n", ok ? "PASS" : "FAIL", h, s + 2);
            if (!ok) failures++;
        }
        else if (s[0] == 'G') {
            ui_test_info_t t;
            ui_test_info(&t);
            int ok = t.focus == atoi(s + 2);
            printf("FOCUS %s: %d (want %s) screen %d pages %d dlg %d\n", ok ? "PASS" : "FAIL", t.focus, s + 2, t.screen, t.npages, t.dlg);
            if (!ok) failures++;
        }
        else if (s[0] == 'L') {             // L:top | L:scrolled
            float sy = ui_test_panel_scroll();
            int ok = !strcmp(s + 2, "top") ? sy < 1.0f : sy > 20.f;
            printf("PANEL SCROLL %s: %.2f (want %s)\n", ok ? "PASS" : "FAIL", sy, s + 2);
            if (!ok) failures++;
        }
        else if (s[0] == 'Z') {             // Z:<zone>[,<screen>] assert the focus zone (and screen)
            ui_test_info_t t;
            ui_test_info(&t);
            int wz = atoi(s + 2), ws = strchr(s, ',') ? atoi(strchr(s, ',') + 1) : -1;
            int ok = t.focus_zone == wz && (ws < 0 || t.screen == ws);
            printf("ZONE %s: focus %d zone %d screen %d (want zone %d screen %d)\n", ok ? "PASS" : "FAIL", t.focus, t.focus_zone, t.screen, wz, ws);
            if (!ok) failures++;
        }
    }
    printf("done, %d frames, %.1f s, %d nav failure(s)\n", frames, (host_us() - t0) / 1e6, failures);
    return failures ? 2 : 0;
}
