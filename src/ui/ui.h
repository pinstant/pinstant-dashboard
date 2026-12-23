// ui.h - the interactive dashboard (Home / Games / Store / Library /
// Settings, game detail pages, card dialogs), drawn on the GPU (ui_gfx.h).
//
// Input is a set of logical actions so a gamepad can drive it later the same
// way as the keyboard does now. The platform glue (src/kernel/dash.c on the
// Pi, test/ui_host on the PC) feeds one ui_input_t per frame.
//
// GPL-2.0-or-later (this project).
#ifndef UI_H
#define UI_H

#include <stdint.h>
#include <stddef.h>
#include "pin_dash_services.h"
int ui_bind_services(const struct pin_dash_services *services);

enum {
    UIK_UP = 1, UIK_DOWN = 2, UIK_LEFT = 4, UIK_RIGHT = 8,
    UIK_OK = 16,        // Enter / E / Space (pad: A)
    UIK_BACK = 32,      // Esc (pad: B)
    UIK_TAB = 64,       // Tab: jump to the tab bar (pad: Start)
    UIK_TAB_PREV = 128, // previous / next tab (pad: LB / RB; Ctrl+Shift+Tab / Ctrl+Tab)
    UIK_TAB_NEXT = 256,
    UIK_PAGE_UP = 512,  // page up / down in lists (pad: LT / RT; PgUp / PgDn)
    UIK_PAGE_DOWN = 1024,
    UIK_INFO = 2048,    // details of the focused item (pad: X; keyboard: I)
    UIK_ALT = 4096,     // the screen's extra action, e.g. a new sign-in code (pad: Y; keyboard: R)
    UIK_SCROLL_UP = 8192,    // held: scroll the active text box (pad: right stick)
    UIK_SCROLL_DOWN = 16384,
    UIK_CANCEL = 32768,    // dismiss a modal keyboard (Select)
};
// Storage management (Settings > Storage), set by the shell to the kernel's
// calls (rc7 apps.manage). NULL, or a call answering UI_NOSYS, = not there
// yet: the page shows what it can and greys the action out ("coming soon").
#define UI_NOSYS (-38)
typedef struct {
    int kind;                            // 0 game card, 1 system drive
    int present, read_only, can_install;
    unsigned long long size_bytes, free_bytes;
    char label[24];
    unsigned flags;                       // bit 0: also holds the system
} ui_storage_dev_t;
typedef struct { int device; unsigned long long app_bytes, save_bytes, suspend_bytes; } ui_app_usage_t;
typedef struct { int state, progress, result; char text[48], error[64]; } ui_job_t;   // state 0 idle 1 running 2 done 3 failed
typedef struct {
    int (*device)(int i, ui_storage_dev_t *out);        // 0 ok, -1 past the end
    int (*usage)(const char *id, ui_app_usage_t *out);  // 0 ok, 1 still counting, -1 no such app
    int (*uninstall)(const char *id, int keep_saves);   // 0 started (a job), -1 busy (suspended, in use, a job runs)
    int (*move)(const char *id, int device);            // 0 started, -1 busy, -2 no space
    int (*clear_saves)(const char *id);                 // 0 done, -1 busy
    int (*clear_suspend)(const char *id);               // 0 done
    int (*job)(ui_job_t *out);                          // 0 ok
} ui_storage_t;
extern const ui_storage_t *ui_storage;

// Launching over a game that can't be suspended (rc9): pin_shell_launch()
// returns UI_E_NOSUSPEND (PIN_E_NOSUSPEND); after the user agrees, the shell's
// ui_launch_quit_ok(id) launches with PIN_LAUNCH_F_QUIT_OK (returns only on failure).
#define UI_E_NOSUSPEND (-24)
extern int (*ui_launch_quit_ok)(const char *id);
// The dashboard stays loaded behind the games it starts (the kernel's
// PIN_LAUNCH_F_STAY): a launch or resume call then returns 1 when the game
// is done, with nothing of the dashboard freed in between. ui_stay is set by
// whoever asked the kernel; ui_stay_returned() is called at once after such
// a return (the shell reads how the game ended and starts the way back).
extern int ui_stay;
extern void (*ui_stay_returned)(void);
// Settings > System, "Keep games running in the background" (dashboard.json
// keep_games_running, off by default). ui_stay_set(on) asks the kernel (0 = done,
// and ui_stay follows); NULL = the kernel cannot, and the row is not shown.
extern int (*ui_stay_set)(int on);
int ui_keep_games_running(void);

// Suspended games, one snapshot per game (rc7 app_suspend_list, rc9
// app_resume_id / app_suspend_to_card). A game held in RAM (hold Home) is
// in_ram; the rest are on the game card. NULL hook or member = not available
// (then only pin_shell_suspended()'s one game is shown).
typedef struct {
    char id[72]; int in_ram; unsigned long long bytes; long long created_us;
    int saves_changed;                      // the game's saves changed since the suspend (played elsewhere?): ask before resuming
    int has_still;                          // a picture of where it stopped exists (ui_live->still)
} ui_susp_t;
typedef struct {
    int (*list)(ui_susp_t *out, int max);   // how many (only ones that can be resumed), < 0 error
    int (*resume_id)(const char *id);       // returns only on failure: UI_E_NOSUSPEND = the game in RAM can't go to the card
    int (*to_card)(void);                   // (kept for the shell; the UI has no "Save to card" since 2026-12-10) the game in RAM to the card now: 0 ok, UI_E_NOSUSPEND can't, -2 none in RAM, -3 not available, -1 other
    int (*del)(const char *id);             // delete its card snapshot (app_suspend_delete): 0 ok; NULL = not available
    // Optional: list, from a job on a worker (a kernel worker request);
    // UI_E_NOWORKER = not here after all (then list, on the main context).
    int (*list_worker)(ui_susp_t *out, int max);
} ui_susp_calls_t;
#define UI_E_NOWORKER (-38)
extern const ui_susp_calls_t *ui_susp_calls;

// Live view (the kernel's PLV1 side table, pinstant/pin_live_view.h): the
// last picture of a suspended game, shown on its card, its hero and its
// details instead of the artwork, and the morph between that card and the
// whole screen when the game resumes or the player comes back (ui_morph.h).
// NULL hook or member = not available: artwork is shown and nothing morphs.
typedef struct { int w, h; long long created_us; } ui_still_t;
typedef struct {
    // The still of a suspended game (960x540 today): XRGB8888, w * h pixels into xrgb (room
    // for cap_px). xrgb NULL = its size only. 0 ok, < 0 none (or unreadable).
    int (*still)(const char *id, uint32_t *xrgb, int cap_px, ui_still_t *out);
    // 1 = the game frozen in memory is `id` and the kernel can place its
    // full-size picture as a display plane; 2 = `id` is still running under
    // the dashboard and the plane is its live picture; the smallest
    // rectangle it takes. 0 = neither.
    int (*view)(const char *id, int *min_w, int *min_h);
    // Show that picture in (x, y, w, h) of the 1920x1080 screen, under this
    // plane. w = 0 hides it. rest = it stays this size for now (a running
    // game is told to render about that small); 0 = a step of an animation.
    // 0 ok; < 0: draw the still instead.
    int (*place)(int x, int y, int w, int h, int rest);
    // Present this plane with per-pixel alpha (so a ugfx_hole shows what is
    // under it) or opaque again. 0 ok, < 0 not available.
    int (*plane_alpha)(int on);
    // The picture the console keeps as card art of a game without any of its
    // own (taken at a clean quit, or its suspend still): as `still`. Shown
    // after the manifest's art and before the placeholder. NULL = none.
    int (*art)(const char *id, uint32_t *xrgb, int cap_px, ui_still_t *out);
    // Resolve into the spare texture. 1 reuses the current texture.
    int (*resolve_texture)(unsigned texture, unsigned w, unsigned h, unsigned radius, uint64_t *serial);
} ui_live_t;
extern const ui_live_t *ui_live;
// The shell was started straight after `id` was frozen or suspended (hold
// Home): its picture shrinks from the whole screen into its card. Call once
// after ui_init(). Without a still or a view nothing happens.
void ui_live_returned(const char *id);
// 1 while a morph runs (input is ignored then).
int ui_live_morphing(void);
// A line for the console's log (may be 0): how a morph went.
extern void (*ui_log_hook)(const char *line);

// Cloud suspends (libpinshell pin_shell_cloud.h, agent A). Snapshots go up
// on their own; the dashboard shows a conflict (the same game suspended here
// and on another console) and lets the player keep one, and shows uploads.
// NULL = not available.
typedef struct {
    char id[72], title[64];
    long long here_created, cloud_created;  // unix seconds
    char here_name[64], cloud_name[64];     // this console's name, the other console's
} ui_cloud_conflict_t;
enum { UI_CLOUD_IDLE = 0, UI_CLOUD_BUSY, UI_CLOUD_DONE, UI_CLOUD_CONFLICT, UI_CLOUD_FAILED };   // = PIN_CLOUD_*
enum { UI_CLOUD_OP_NONE = 0, UI_CLOUD_OP_LIST, UI_CLOUD_OP_UPLOAD, UI_CLOUD_OP_DOWNLOAD, UI_CLOUD_OP_DELETE };
typedef struct {
    int state, op;
    char id[72];                            // the game
    int progress;                           // 0..1000 over the op
    int automatic;                          // the background upload, not the dashboard
    int saves;                              // download: syncing the game's saves first
    char error[96];
} ui_cloud_info_t;
#define UI_CLOUD_KEEP_HERE  1
#define UI_CLOUD_KEEP_CLOUD 2
// One suspend in the cloud (the last list). Home offers the ones another
// console made that this one can continue ("Continue from the cloud").
typedef struct {
    char id[72], title[64];
    char device[64];                        // the console that suspended it
    long long created;                      // unix seconds
    int game_version;                       // 0 unknown
    int from_here;                          // suspended on this console
    int same_kernel;                        // 1 resumable on this kernel build, 0 not, -1 unknown
    int claimed;                            // continued on a console since
    int synced;                             // the card already has this one
} ui_cloud_entry_t;
typedef struct {
    int  (*conflicts)(ui_cloud_conflict_t *out, int max);   // waiting for the player (reads the card: not every frame)
    int  (*resolve)(const char *id, int keep);              // 0 started (then info), -1 refused
    void (*info)(ui_cloud_info_t *out);
    // Optional (NULL = not there):
    int  (*refresh)(void);                                  // list again (network; then info, op LIST): 0 started
    int  (*list)(ui_cloud_entry_t *out, int max);           // the last list (memory only); -1 never listed
    int  (*download)(const char *id);                       // sync the game's saves, then get it (then info, op DOWNLOAD; saves)
    int  (*remove)(const char *id);                         // delete the cloud's copy (then info, op DELETE)
    void (*cancel)(void);                                   // stop the op
    const char *(*name)(void);                              // this console's name in the cloud
    int  (*set_name)(const char *name);                     // 0 kept (on the card)
    void (*set_auto)(int on);                               // background upload of new snapshots (the dashboard keeps the choice)
    // A lazy shell: the card's snapshots (what conflicts reads) are read on a
    // worker. rescan asks for a read (1; 0 = not lazy: conflicts reads the
    // card itself); scan_gen moves when one has come in, and conflicts then
    // answers from memory.
    int  (*rescan)(void);
    unsigned (*scan_gen)(void);
} ui_cloud_t;
extern const ui_cloud_t *ui_cloud;

// Settings > Theme pictures (system/config/backgrounds): the names (up to
// max, 47 chars) and one decoded as 0xAARRGGBB, malloc'd (ui frees it).
extern int (*ui_bg_list)(char (*names)[48], int max);
extern uint32_t *(*ui_bg_load)(const char *name, int *w, int *h);
// When an installed game was installed or last updated (unix seconds; its
// manifest's write time on the card), 0 unknown. Home's New and updated.
extern long long (*ui_app_time)(const char *id);
// Microapp tabs (7.2). An app's manifest may give it a dashboard tab of its
// own, shared with the other apps that name the same tab id, and may leave
// the Apps tab:   "tab": {"id": "media", "title": "Media", "icon": "play"},
//                 "hide_from_apps": true
// A mini-dash-only manifest may set hide_from_apps even when returning 0.
// ui_app_tab(id, out): 1 = the installed app asks for a tab (out filled),
// 0 = it doesn't (or there is no such app), < 0 = its manifest can't be read.
// NULL (older shells, the kernel's fallback): no app tabs, as before.
typedef struct { char id[24], title[24], icon[16]; int hide_from_apps; } ui_app_tab_t;
extern int (*ui_app_tab)(const char *app_id, ui_app_tab_t *out);
// A manifest's JSON text -> its tab (pure; the hooks above use it). 1 = a
// valid "tab", 0 = none or invalid (then hide_from_apps is ignored too).
int ui_app_tab_parse(const char *json, size_t len, ui_app_tab_t *out);
// The default picture, built into the dashboard (ui_bg_builtin.c): ui_bg_load
// gets this name for it, and it is first in the Theme's pictures.
#define UI_BG_BUILTIN "builtin:night-city"
const unsigned char *ui_bg_builtin(size_t *len);

// Settings > Theme > From your phone (PLATFORM_PLAN 7c): the shell runs the
// store's console-upload session (device token, long-poll, download, sha256
// check, saves the picture in backgrounds/); the UI shows the QR code, the
// countdown and the result. start() begins a new session, poll() never blocks.
enum { UI_UP_IDLE, UI_UP_STARTING, UI_UP_WAITING, UI_UP_RECEIVING, UI_UP_DONE, UI_UP_EXPIRED, UI_UP_FAILED };
typedef struct {
    int  state;                  /* UI_UP_* */
    int  expires_s;              /* WAITING: seconds left on the code */
    int  progress;               /* RECEIVING: 0..1000, -1 unknown */
    char url[192];               /* WAITING: what the QR code holds (<store>/u/<code>) */
    char name[48];               /* DONE: the saved picture (for ui_bg_load) */
    char error[96];              /* FAILED: why, in plain words */
} ui_upload_t;
typedef struct {
    int  (*start)(void);
    int  (*poll)(ui_upload_t *o);
    void (*cancel)(void);
} ui_phone_upload_t;
extern const ui_phone_upload_t *ui_phone_upload;

// Settings > Shaders (docs/screensavers.md): the shell's
// screensaver_run (run one now; returns when it is woken; <0 = failed) and
// screensaver_inhibit (1 = none while a code or a job is on screen). NULL =
// not available (no Preview button).
/* The wallpaper's size: in, the share of the frame it may take and the largest picture;
 * out, the size the host rendered (dyn = 1: chosen from the budget, so worth remembering). */
typedef struct { float budget_ms; unsigned max_w, max_h, start_w; unsigned w, h; int dyn; } ui_shader_size_t;
/* NULL id releases the backend after the last frame has been submitted. sz may be NULL
 * (the host's own fixed size). */
extern int (*ui_shader_frame)(const char *id, unsigned texture, float *u, float *v, ui_shader_size_t *sz);
extern int (*ui_saver_preview)(const char *id);
// Settings > <the platform>: settings and readings the HOST declares (PPS1,
// pin_platform_settings.h: the Pi's overclock and clock governor, pinvirt's
// window...), drawn generically (ui_platform.inc). NULL / never bound = the
// section says there is nothing to set.
#include "pin_platform_settings.h"
void ui_pset_bind(const struct pin_platform_settings_api *api);

// Settings > Network uses WFI1 when available. The platform settings
// callback remains available for advanced options and older kernels.
typedef struct {
    int  wifi;                                // 1 = the default interface is Wi-Fi
    char ssid[33];
    int  rssi_dbm;                            // 0 = unknown
    int  channel;                             // 0 = unknown (1..14: 2.4 GHz, 32+: 5 GHz)
} ui_net_link_t;
#include "pin_wifi.h"
void ui_wifi_bind(const struct pin_wifi_api *api);
int ui_wifi_open(void);
int ui_wifi_active(void);
// The keyboard and Wi-Fi overlays use X for their secondary action.
static inline unsigned ui_pad_xy(int x, int y, int keyboard_open)
{
    int overlay = keyboard_open || ui_wifi_active();
    return (x ? (overlay ? UIK_ALT : UIK_INFO) : 0) |
           (y ? (overlay ? UIK_INFO : UIK_ALT) : 0);
}
extern int (*ui_open_net_settings)(void);
extern int (*ui_net_link)(ui_net_link_t *out);
typedef struct { char name[64], detail[48]; int rssi, icon; } ui_wifi_entry;
enum { UI_WIFI_BUSY, UI_WIFI_LIST, UI_WIFI_KEYS, UI_WIFI_CONFIRM };
void ui_wifi_begin(const char *title, const char *status);
void ui_wifi_list(const ui_wifi_entry *rows, int count, int selected, const char *note);
void ui_keyboard_begin(const char *title, const char *status);
void ui_keyboard_end(void);
extern int (*ui_osk_frame)(long ms, unsigned held);
void ui_keyboard_preview(const char *preview, const char *note);
void ui_keyboard_key(int row, int unit, int span, const char *label, int focused);
void ui_wifi_end(int mode);

// Web store "Install on" / "Play on" (PLATFORM_PLAN 7b). The shell runs the
// store side (device token, long-poll, signature + expiry checks, hello) and
// hands each new command over once; the UI acts and reports. NULL = none.
enum { UI_WEB_INSTALL = 1, UI_WEB_LAUNCH = 2 };
enum { UI_WEBST_ACK = 1, UI_WEBST_DOWNLOADING, UI_WEBST_INSTALLED, UI_WEBST_BUSY, UI_WEBST_LAUNCHED, UI_WEBST_FAILED };
typedef struct { char id[40]; int action; char game[65]; char title[64]; int version; } ui_web_cmd_t;
typedef struct {
    int  (*next)(ui_web_cmd_t *out);          // 1 = a new command (each is handed over once)
    void (*report)(const char *id, int status, int progress, const char *detail);
    int  (*cancelled)(const char *id);        // 1 = cancelled at the store: drop it
    void (*hello)(void);                      // the installed list changed
} ui_web_t;
extern const ui_web_t *ui_web;
// The kernel's launch check (app_launch with PIN_LAUNCH_F_CHECK): what a
// launch of id would return, without launching (0 = it would go ahead).
// NULL = not available (the web launch then reports "launched" first).
extern int (*ui_duo_launch)(const char *id, int alternate);
extern int (*ui_duo_ready)(void);
extern int (*ui_launch_check)(const char *id);
extern void (*ui_saver_inhibit)(int on);

// Button hints follow the input used last (ui_input_t.pad_last).
enum { UI_PAD_XBOX = 0, UI_PAD_NINTENDO = 1, UI_PAD_PLAYSTATION = 2, UI_PAD_GENERIC = 3 };   // = PIN_HINT_FAMILY_*

typedef struct {
    unsigned held;               // UIK_* currently held
    const unsigned char *hid;    // latest 8-byte HID keyboard report (text entry), or NULL
    int show_perf;               // draw the perf line (debug overlay is on)
    const char *perf_extra;      // extra perf text (pgl stats), or NULL
    int pad_last;                // 1 = a gamepad was used last: hints show pad buttons
    int pad_style;               // UI_PAD_* glyph set of that pad
    // Mouse (PIN_EV_MOUSE_*), summed since the last frame. The UI keeps the
    // pointer: it shows on mouse use, hides on pad input and after 5 s still;
    // hover moves the focus, left click activates, right click is Back, the
    // wheel steps through rows and lists.
    int mouse_dx, mouse_dy;      // movement in mouse counts
    unsigned mouse_down;         // buttons pressed since the last frame: 1 left, 2 right, 4 middle
    unsigned mouse_held;         // buttons held now (slider drags)
    int mouse_wheel, mouse_pan;  // wheel clicks (+ = away from the player / to the right)
    // The OS pointer (pointer_show / pointer_get, docs/pointer.md), when the
    // shell has it: the kernel moves, draws and hides it; the UI takes its
    // state (1920x1080) for hover and clicks and draws none of its own.
    int pointer_os;              // 1 = the fields below are the OS pointer
    int pointer_x, pointer_y, pointer_visible;
    int pad_swapped;             // that pad's face buttons are swapped (Nintendo layout): A is the east button
    // Optional firmware text stream, consumed only while editing. ASCII,
    // Backspace, Enter, Escape and Tab. Backends supplying HID leave it NULL.
    const char *text;
} ui_input_t;

int  ui_init(int w, int h);      // 0 = ok (GPU up)
void ui_frame(long ms, const ui_input_t *in);   // one frame: input, draw, present
void ui_busy_frame(long ms);     // draw a frame only (storage busy hook)
// Debug broker navigation; no input synthesis. 0 accepted/handled (including
// ordinary launch confirmations/errors), -11 busy, -2 invalid, -4 absent,
// -38 UI/launch route unavailable. App launch may block/unload normally.
int ui_debug_navigate(const char *target,const char *id);
int  ui_text_active(void);       // a text field has the keyboard (no hotkeys)
void ui_suspend(void);           // release the GPU (before a game runs)
int  ui_resume(void);            // take it back (after the game returned)

// Optional dashboard-only game updater. Set before ui_init; NULL is safe.
// status is read-only: 1 actual background work, 0 idle/off/paused;
// bounded text, progress 0..1000 or -1 when indeterminate.
struct ui_auto_games_api {
    void (*set_enabled)(int on);
    int (*status)(char *text, int capacity, int *progress);
};
extern const struct ui_auto_games_api *ui_auto_games;

// Platform hooks (set by the glue; NULL = not available).
extern uint64_t (*ui_clock_us)(void);       // monotonic microseconds
// The OS on-screen keyboard (OSK1, pin_osk.h; NULL = none): a text field
// activated with a pad opens it over the dashboard. open: kind UI_OSK_*
// (= PIN_OSK_*), the title, the text so far, max characters; 0 = up.
// poll: 1 = news (type UI_OSK_EV_*, the whole text copied), 0 = none.
enum { UI_OSK_TEXT = 0, UI_OSK_SEARCH = 1, UI_OSK_URL = 3, UI_OSK_PASSWORD = 5 };
enum { UI_OSK_EV_EDIT = 1, UI_OSK_EV_DONE, UI_OSK_EV_CANCEL, UI_OSK_EV_KEYBOARD };
extern int (*ui_osk_open)(int kind, const char *title, const char *text, int max_len);
extern int (*ui_osk_poll)(int *type, char *text, int cap);
extern void (*ui_osk_close)(void);
// Dashboard settings kept between starts (a small JSON file in the shell's
// config folder): bytes read / -1, and 0 / -1. NULL: not kept.
/* Embedded hosts without a theme store can persist the scale independently. */
int ui_scale_percent(void);
void ui_scale_set(int percent);
void ui_panel_look(int *light, uint32_t *accent, int *blur, int *dim);
extern int (*ui_scale_load)(void);
extern int (*ui_scale_save)(int percent);
extern int (*ui_store_read)(const char *name, char *buf, int cap);
extern int (*ui_store_write)(const char *name, const char *buf, int len);
// The screensaver settings the OS uses (src/saver_cfg.h): bytes read (0 = no file: the
// OS's defaults), < 0 on error; write 0 or < 0. NULL: ui_store's "screensaver.json".
extern int (*ui_saver_cfg_read)(char *buf, int cap);
extern int (*ui_saver_cfg_write)(const char *buf, int len);

long ui_time_ms(void);           // ms of the last ui_frame (for the data stubs)

// Test hooks (host harness test/ui_host): the focus state and last frame's
// focusable items; ui_test_nav = where `dir` (UIK_*) would move from `from`
// among the items of `zone` (0 = none), without changing anything.
typedef struct { int focus, focus_zone, npages, page_type, screen, dlg, nitems; } ui_test_info_t;
void ui_test_info(ui_test_info_t *o);
int  ui_test_item(int i, int *id, int *zone, int *lr);   // 0 ok, -1 past the end
int  ui_test_game_app(int item_id);                    // shell app index, -1 for other controls
int  ui_test_nav(int from, int dir, int zone);
float ui_test_panel_scroll(void);                       // current content scroll (host tests)
void ui_test_list(int *count, int *rows, int *gets, int *cur, float *scroll);   // the Storage list's last frame (ui_list.h)
void ui_test_list_state(int s);   // the Storage list shown as: 0 it is, 1 loading, 2 empty, 3 error
void ui_test_set_focus(int id);                       // move the focus (no other effect)
void ui_test_set_look(int glass, int smoke, int quality);   // glass 0 off / 1 simple / 2 blur; ring; 1 = High (not saved)
void ui_test_set_glass_blur(int pct);                      // Glass blur 0..100 (not saved)
void ui_test_hide_focus(int on);                      // leave the focus ring / outline out (test/ui_host ring audit)
int  ui_test_set_highlight(int smoke);                // Highlight: outline (0) or smoke ring; returns what it was (not saved)
int  ui_test_pointer(float *x, float *y);              // 1 = the pointer is shown; where it is
void ui_test_pointer_warp(float x, float y);           // put the pointer there (a deliberate move: awake, hover outline; never the focus)
int  ui_test_pointer_hover(void);                      // the item with the hover outline (0 = none)
int  ui_test_item_rect(int id, float r[4]);           // last frame's rect of item id (-1: not drawn)
// Microapp tabs: how many app tabs show (titles in order, '|'-separated, into
// names), the tab pill's x and width and the status' left edge last frame.
int  ui_test_tabs(char *names, int cap, float bar[3]);
int  ui_test_apps_tab_has(const char *id);            // the Apps tab drew the app's card last time it was drawn

#endif
