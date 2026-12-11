// input_test.c - host test of the dashboard's input glue (src/main.c):
// held keys and pad buttons come from the kernel's state, so an event the
// kernel dropped (lost KEY_UP) can't leave Up/Down stuck; overlay buttons
// are ignored until released.
// The observer installed before ours (the shell library's) keeps hearing the
// kernel's events. main.c's shell calls are not stubbed (never called here):
//   cc -w -I../../sdk/include -I../src/ui input_test.c -no-pie -Wl,--unresolved-symbols=ignore-all -o input_test && ./input_test
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <pinstant/pin.h>
#include "ui.h"

// ---- stubs: libpin (event-built state) and the kernel (authoritative)
static uint8_t lib_held[32], lib_edge[32], kern[32];
static struct pin_pad_state kpad[4];
static uint32_t lib_pad_held[4], lib_pad_edge[4];
static int paused, logged;
static int bit(const uint8_t *m, int u) { return m[u >> 3] >> (u & 7) & 1; }
static void setb(uint8_t *m, int u, int v) { if (v) m[u >> 3] |= (uint8_t)(1u << (u & 7)); else m[u >> 3] &= (uint8_t)~(1u << (u & 7)); }
int pin_key_down(int u) { return bit(lib_held, u); }
int pin_key_pressed(int u) { return bit(lib_edge, u); }
int pin_pad_connected(int s) { return kpad[s].kind != 0; }
int pin_pad_down(int s, int b) { return lib_pad_held[s] >> b & 1; }
int pin_pad_pressed(int s, int b) { return lib_pad_edge[s] >> b & 1; }
int pin_pad_axis(int s, int a) { (void)s; (void)a; return 0; }
int pin_pad_get(int s, struct pin_pad_state *o) { *o = kpad[s]; return 0; }
int pin_paused(void) { return paused; }
void pin_log(const char *f, ...) { va_list a; va_start(a, f); printf("  log: "); vprintf(f, a); printf("\n"); va_end(a); logged++; }
static int k_input_keys(uint8_t s[32]) { memcpy(s, kern, 32); return 0; }
static struct pin_abi abi;
const struct pin_abi *__pin_abi = &abi;
// unused by the code under test
void pin_input_update(void) {}
int pin_quit_requested(void) { return 1; }
uint64_t pin_time_us(void) { return 0; }
const struct pin_boot *pin_boot_info(void) { static struct pin_boot b; return &b; }
void pin_panic(const char *f, ...) { (void)f; for (;;) ; }
uint64_t (*ui_clock_us)(void);
int (*ui_store_read)(const char *name, char *buf, int cap);
const ui_storage_t *ui_storage;
int (*ui_launch_quit_ok)(const char *id);
int (*ui_store_write)(const char *name, const char *buf, int len);
int64_t pin_save_read(const char *p, void *b, size_t c) { (void)p; (void)b; (void)c; return -1; }
void *pin_save_load(const char *p, size_t *n) { (void)p; (void)n; return 0; }
int pin_save_list(const char *d, void (*fn)(const char *, uint64_t, int, void *), void *c) { (void)d; (void)fn; (void)c; return 0; }
void (*pin_input_event_hook)(const struct pin_event *ev);
static int ld_ret = -2, ld_kind;              // pin_input_last_device: NOSYS until a test sets it
int pin_input_last_device(int *k) { if (k) *k = ld_kind; return ld_ret; }
#include "ui_shell_contract.h"
struct pin_image pin_shell_image_decode(const void *d, size_t n) { (void)d; (void)n; struct pin_image i = { 0, 0, 0 }; return i; }
void pin_shell_image_free(struct pin_image *i) { (void)i; }
int  pin_shell_send_start(const char *k) { (void)k; return 0; }
void pin_shell_send_info(struct pin_send_info *o) { memset(o, 0, sizeof *o); }
int  pin_shell_send_take(void **d, size_t *n) { (void)d; (void)n; return -1; }
void pin_shell_send_cancel(void) {}
const ui_phone_upload_t *ui_phone_upload;
int (*ui_saver_preview)(const char *id);
int (*ui_launch_check)(const char *id);
void (*ui_saver_inhibit)(int on);
int (*ui_bg_list)(char (*names)[48], int max);
uint32_t *(*ui_bg_load)(const char *name, int *w, int *h);
int pin_save_write(const char *p, const void *d, size_t l) { (void)p; (void)d; (void)l; return 0; }
void (*ui_quake_hook)(void);
int ui_init(int w, int h) { (void)w; (void)h; return 0; }
void ui_frame(long ms, const ui_input_t *in) { (void)ms; (void)in; }
void ui_suspend(void) {}
int ui_text_active(void) { return 0; }

#define pin_main dashboard_main
#include "../src/main.c"

static int fails;
static int lib_jobs, lib_cards, lib_other;
static void lib_observer(const struct pin_event *e)
{
    if (e->type == PIN_EV_JOB_DONE) lib_jobs++;
    else if (e->type == PIN_EV_CARD_CHANGED) lib_cards++;
    else lib_other++;
}
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); fails += !ok; }
static unsigned frame(void)
{
    unsigned char r[8];
    read_kernel_keys();
    after_input();
    make_report(r);
    unsigned h = held_actions(r);
    memset(lib_edge, 0, 32); memset(lib_pad_edge, 0, sizeof lib_pad_edge);
    return h;
}

int main(void)
{
    abi.size = sizeof abi;
    abi.input_keys = k_input_keys;
    // 1. Down pressed: both agree
    setb(lib_held, PIN_KEY_DOWN, 1); setb(lib_edge, PIN_KEY_DOWN, 1); setb(kern, PIN_KEY_DOWN, 1);
    check(frame() & UIK_DOWN, "Down held");
    // 2. released, but the KEY_UP event was dropped: libpin still says held
    setb(kern, PIN_KEY_DOWN, 0);
    check(!(frame() & UIK_DOWN), "lost KEY_UP: Down not held (kernel state wins)");
    for (int i = 0; i < 40; i++) frame();
    check(logged == 1, "the drift is logged once");
    // 3. the next press is a fresh press (libpin gives no edge: it thinks it's held)
    setb(kern, PIN_KEY_DOWN, 1);
    check(frame() & UIK_DOWN, "Down works again on the next press");
    setb(kern, PIN_KEY_DOWN, 0);
    check(!(frame() & UIK_DOWN), "and releases");
    // 4. a tap inside one frame: kernel no longer holds it, libpin has the edge
    setb(lib_edge, PIN_KEY_UP, 1);
    check(frame() & UIK_UP, "tap shorter than a frame still counts");
    // 5. pad: lost button-up event
    kpad[0].kind = 1;
    kpad[0].buttons = 1u << PIN_PAD_DOWN; lib_pad_held[0] = 1u << PIN_PAD_DOWN;
    check(frame() & UIK_DOWN, "pad Down held");
    kpad[0].buttons = 0;
    check(!(frame() & UIK_DOWN), "pad: lost release, Down not held");
    // 6. overlay closed with A still held: ignored until released
    kpad[0].buttons = 1u << PIN_PAD_A;
    pads_mask_held();
    check(!(frame() & UIK_OK), "A held from the overlay is ignored");
    kpad[0].buttons = 0; frame();
    kpad[0].buttons = 1u << PIN_PAD_A;
    check(frame() & UIK_OK, "A works after release");
    // 7. old kernel without input_keys: libpin's state
    abi.size = offsetof(struct pin_abi, input_keys);
    memset(kern, 0, 32); memset(lib_held, 0, 32); kpad[0].buttons = 0;
    setb(lib_held, PIN_KEY_LEFT, 1);
    check(frame() & UIK_LEFT, "no input_keys: falls back to libpin");
    // 8. button hints follow the input used last
    abi.size = sizeof abi;
    memset(kern, 0, 32); memset(lib_held, 0, 32); frame();
    kpad[0].kind = PIN_PAD_KIND_SWITCH; kpad[0].buttons = 1u << PIN_PAD_Y;
    check((frame() & UIK_INFO) && pad_last == 1 && pad_style == UI_PAD_NINTENDO, "pad Y: details, hints switch to the pad (Nintendo)");
    kpad[0].buttons = 0; frame();
    kpad[0].axis[PIN_PAD_AXIS_LX] = 9000;                 // stick noise inside the deadzone
    setb(kern, PIN_KEY_DOWN, 1); frame(); setb(kern, PIN_KEY_DOWN, 0);
    check(pad_last == 0, "a key: hints switch to the keyboard");
    frame();
    check(pad_last == 0, "stick noise below the deadzone: stays keyboard");
    kpad[0].axis[PIN_PAD_AXIS_LX] = 0; kpad[0].kind = 1;
    // 7. back from hold-Guide: the kernel says a PS5 pad was used last
    ld_ret = PIN_INPUT_PAD; ld_kind = PIN_PAD_KIND_PS5;
    sync_last_device();
    check(pad_last == 1 && pad_style == UI_PAD_PLAYSTATION, "back from hold-Guide: hints follow the PS5 pad the kernel saw");
    ld_ret = -2; pad_last = 0;
    sync_last_device();
    check(pad_last == 0, "older kernel (NOSYS): our own tracking stays");
    // 8. the screensaver is woken with Enter: the kernel hands Enter over as
    // held (no KEY_DOWN) and sends RESUMED; it must not select anything
    memset(kern, 0, sizeof kern); memset(lib_held, 0, sizeof lib_held); frame();
    setb(kern, PIN_KEY_ENTER, 1);
    struct pin_event rev = { .type = PIN_EV_RESUMED };
    on_event(&rev);
    check(!(frame() & UIK_OK), "screensaver woken with Enter: no select on return");
    check(!(frame() & UIK_OK), "  still held: still ignored");
    setb(kern, PIN_KEY_ENTER, 0);
    check(!(frame() & UIK_OK), "  its release (KEY_UP with no KEY_DOWN) does nothing");
    setb(kern, PIN_KEY_ENTER, 1); setb(lib_edge, PIN_KEY_ENTER, 1);
    check(frame() & UIK_OK, "  the next Enter selects");
    setb(kern, PIN_KEY_ENTER, 0); frame();
    // 9. the mouse: summed for the next frame, hints go to the keyboard style;
    // what woke the screensaver is dropped
    pad_last = 1;
    struct pin_event mv = { .type = PIN_EV_MOUSE_MOVE, .value = 5, .value2 = -3 }, bt = { .type = PIN_EV_MOUSE_BUTTON, .code = 0, .value = 1 };
    on_event(&mv); on_event(&mv); on_event(&bt);
    check(m_dx == 10 && m_dy == -6 && m_down == 1 && m_held == 1 && pad_last == 0, "mouse: moves summed, left down, keyboard hints");
    on_event(&rev); after_input();
    check(!m_dx && !m_dy && !m_down && !m_held, "  back from the screensaver: the waking mouse input is dropped");
    // 10. the shell library hooked the kernel's events first (ui_init ->
    // ps_init): ours must chain to it, or it never hears that a job (an
    // uninstall) is done and the app list is stale until a restart
    pin_input_event_hook = lib_observer;
    events_hook();
    struct pin_event jd = { .type = PIN_EV_JOB_DONE }, cc = { .type = PIN_EV_CARD_CHANGED };
    pin_input_event_hook(&jd); pin_input_event_hook(&cc);
    check(pin_input_event_hook == on_event && lib_jobs == 1 && lib_cards == 1, "events: the library's observer still hears job-done and card events");
    resumed_ev = 0;
    pin_input_event_hook(&rev);
    check(resumed_ev == 1 && lib_other == 1, "  and ours still gets its own");
    events_hook();
    lib_jobs = 0;
    pin_input_event_hook(&jd);
    check(lib_jobs == 1, "  hooking twice neither loops nor doubles");
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
