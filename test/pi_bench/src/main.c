// Dash bench: the dashboard's own drawing code on the console, as an ordinary
// app with the mock shell's data (UI_STUB_DATA), timing the GPU per screen.
// It walks the same steps as test/ui_host's look tours for each look, with the
// drawing cuts off and on (ugfx_test_cuts), and writes a table to the log:
//
//   DASHBENCH <look> <cuts 0|1> <screen> gpu <avg ms> max <ms>
//   DASHBENCH <look> <cuts 0|1> <screen> cpu <avg ms> frame <avg ms> late <frames over 17.5 ms>/<frames>
//
// gpu_ms is pgl's own figure (bin + render of every job of the frame, waited
// for); frame_ms is the time from one present to the next. Nothing is read
// from or written to the console's storage; Esc leaves at any time.
//
// Build (from the folder that holds sdk/ and dashboard/); the manifest's
// pictures are the dashboard's own, copied in and not kept in git:
//   cp -r dashboard/media dashboard/test/pi_bench/
//   python sdk/tools/pin.py package dashboard/test/pi_bench
// GPL-2.0-or-later.
#include <pinstant/pin.h>
#include <GL/gl.h>
#include <pgl/pgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"

void ugfx_test_cuts(int on);
void ui_test_set_look(int glass, int smoke, int quality);
void ui_mock_storage_install(void);

static uint64_t clock_us(void) { return pin_time_us(); }
// The UI's settings store, in memory: nothing of the console's is touched.
static struct { char name[32], data[512]; int len; } st[8];
static int st_read(const char *name, char *buf, int cap)
{
    for (int i = 0; i < 8; i++)
        if (!strcmp(st[i].name, name)) { int n = st[i].len < cap ? st[i].len : cap; memcpy(buf, st[i].data, (size_t)n); return n; }
    return -1;
}
static int st_write(const char *name, const char *buf, int len)
{
    for (int i = 0; i < 8; i++)
        if (!st[i].name[0] || !strcmp(st[i].name, name)) {
            if (len > (int)sizeof st[i].data || strlen(name) >= sizeof st[i].name) return -1;
            strcpy(st[i].name, name); memcpy(st[i].data, buf, (size_t)len); st[i].len = len;
            return 0;
        }
    return -1;
}

static int quit;
static unsigned char hid_rep[8];
static double gpu_sum, gpu_max, cpu_sum, frame_sum; static int nmeas, late, measuring;
static uint64_t last_us;
static void frame(unsigned held)
{
    pin_input_update();
    if (pin_quit_requested() || pin_key_pressed(PIN_KEY_ESCAPE)) quit = 1;
    ui_input_t in = { 0 };
    in.held = held; in.hid = hid_rep;
    ui_frame((long)(pin_time_us() / 1000), &in);
    uint64_t t = pin_time_us();
    if (measuring) {
        int a = 0, b = 0, c = 0, d = 0;
        if (sscanf(pgl_hud, "gpu %d.%dms cpu %d.%dms", &a, &b, &c, &d) == 4) {
            double g = a + b / 10.0;
            gpu_sum += g; if (g > gpu_max) gpu_max = g;
            cpu_sum += c + d / 10.0;
        }
        double f = (double)(t - last_us) / 1000.0;
        frame_sum += f; if (f > 17.5) late++;
        nmeas++;
    }
    last_us = t;
}
// (the console's log keeps 64 characters of a line: two short lines per result)
static void report(const char *look, int cuts, const char *screen)
{
    if (!nmeas) return;
    pin_log("DASHBENCH %s %d %s gpu %.2f max %.1f", look, cuts, screen, gpu_sum / nmeas, gpu_max);
    pin_log("DASHBENCH %s %d %s cpu %.2f frame %.2f late %d/%d", look, cuts, screen, cpu_sum / nmeas, frame_sum / nmeas, late, nmeas);
}
static void settle(int ms) { uint64_t end = pin_time_us() + (uint64_t)ms * 1000; while (!quit && pin_time_us() < end) frame(0); }
static void key(unsigned k) { frame(k); frame(0); }
static void hid(unsigned u) { memset(hid_rep, 0, 8); hid_rep[2] = (unsigned char)u; frame(0); memset(hid_rep, 0, 8); frame(0); }
static void measure(const char *look, int cuts, const char *screen, int frames)
{
    gpu_sum = gpu_max = cpu_sum = frame_sum = 0; nmeas = late = 0;
    frame(0);                                   // (pgl_hud is one frame behind)
    measuring = 1;
    for (int i = 0; i < frames && !quit; i++) frame(0);
    measuring = 0;
    report(look, cuts, screen);
}
// Scrolling: the worst case for the blurred copies (they are made again every frame).
static void measure_scroll(const char *look, int cuts, const char *screen)
{
    gpu_sum = gpu_max = cpu_sum = frame_sum = 0; nmeas = late = 0;
    frame(0);
    measuring = 1;
    for (int k = 0; k < 6 && !quit; k++) { frame(UIK_DOWN); for (int i = 0; i < 14; i++) frame(0); }
    for (int k = 0; k < 6 && !quit; k++) { frame(UIK_UP); for (int i = 0; i < 14; i++) frame(0); }
    measuring = 0;
    report(look, cuts, screen);
}

static void tour(const char *look, int cuts)
{
    const int N = 120;
    ui_debug_navigate("dashboard.home", 0); settle(1500);
    key(UIK_DOWN); settle(900); measure(look, cuts, "home_hero", N);
    key(UIK_DOWN); key(UIK_DOWN); settle(900); measure(look, cuts, "home_tiles", N);
    measure_scroll(look, cuts, "home_scroll");
    ui_debug_navigate("dashboard.games", 0); settle(900);
    key(UIK_DOWN); settle(900); measure(look, cuts, "games", N);
    hid(0x0C); settle(1500); key(UIK_RIGHT); settle(600); measure(look, cuts, "game_page", N);
    key(UIK_BACK); settle(600); key(UIK_DOWN); key(UIK_DOWN); settle(900);
    key(UIK_OK); settle(1200); measure(look, cuts, "dialog", N);
    key(UIK_OK); settle(600);
    ui_debug_navigate("dashboard.store", 0); settle(1800);
    key(UIK_DOWN); settle(900); measure(look, cuts, "store_top", N);
    key(UIK_DOWN); key(UIK_DOWN); key(UIK_DOWN); key(UIK_DOWN); settle(900); measure(look, cuts, "store_down", N);
    measure_scroll(look, cuts, "store_scroll");
    ui_debug_navigate("dashboard.settings", 0); settle(900);
    key(UIK_RIGHT); settle(600); measure(look, cuts, "settings", N);
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    ui_clock_us = clock_us;
    ui_store_read = st_read; ui_store_write = st_write;
    ui_mock_storage_install();
    if (ui_init(1920, 1080)) { pin_log("DASHBENCH ui_init failed"); return 1; }
    pin_log("DASHBENCH start");
    static const struct { const char *name; int glass, smoke, quality; } looks[] = {
        { "plain", 0, 0, 0 },                   // no glass, outline: what v25 draws
        { "default", 1, 1, 0 },                 // Simple glass + smoke ring, Balanced
        { "full_bal", 2, 1, 0 },           // blurred glass + smoke ring
        { "full_high", 2, 1, 1 },
    };
    for (int l = 0; l < 4 && !quit; l++)
        for (int cuts = 0; cuts < 2 && !quit; cuts++) {
            ugfx_test_cuts(cuts);
            ui_test_set_look(looks[l].glass, looks[l].smoke, looks[l].quality);
            tour(looks[l].name, cuts);
        }
    pin_log("DASHBENCH done%s", quit ? " (stopped)" : "");
    ugfx_test_cuts(1);
    ui_debug_navigate("dashboard.home", 0);
    while (!quit) frame(0);                     // left showing Home with the last look until Esc
    return 0;
}
