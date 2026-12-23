#include <pinstant/pin_auto_update.h>
// main.c - the official Pinstant dashboard as an SDK shell app.
//
// Glue only: the dashboard UI itself (ui.c, ui_gfx.c, ui_atlas.c,
// ui_logos.c, pin_shell.h) is built straight from the console project's
// src/ui/ (see pin.json build.sources) and is the same code the kernel's
// built-in dashboard runs (src/kernel/dash.c). Here pin_shell.h is
// implemented by libpinshell over the ABI + libpinsys, and ui_gfx.c draws
// with the SDK's pgl.
//
// Per frame: libpin keyboard state -> ui_input_t (logical actions plus an
// 8-byte HID boot-protocol report for text entry), then ui_frame(), which
// polls pin_shell, draws and presents (pgl_swap). Launching a game is
// pin_shell_launch() inside ui.c (ui_suspend() first); on success it does
// not return: the kernel runs the game and starts this shell again.
//
// SPDX-License-Identifier: GPL-2.0-or-later
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <pinstant/pin.h>
#include <pinstant/pin_debug_nav.h>
#include <pinstant/pin_pointer.h>
#include <pinstant/pin_live_surface.h>
#include <pinstant/pin_platform_settings.h> // host settings for Settings > <the platform> (PPS1)
#include <pinstant/pin_live_view.h>          // stills of suspended games + the frozen game's picture (PLV1)
#include <pgl/pgl.h>
#include <GL/gl.h>                        // glGetString(GL_RENDERER): what pgl opened (the renderer gate)
#include <pgl/pgl_shader.h>
#include "shader_bg.h"
#include <pinstant/pin_shell_cloud.h>        // cloud suspends (proposed, agent A)
#include <pinstant/pin_http.h>              // https:// stores (libpinhttp)
#include "ui.h"
#include "pindash.h"
#include "ui_shell_contract.h"
#include "ui/pin_hints.h"                // HNT1: the controller used last (OS 7)
#include "pin_osk.h"                     // OSK1: the OS on-screen keyboard (a copy of the kernel's)
#include "pin_renderer_check.h"          // the host's PIN_PGL_ABI table: without it the dashboard draws nothing

// ---- Settings > Storage: the kernel's rc7 storage calls (apps.manage) for
// ui_storage. A call the kernel doesn't have yet (older kernel, or a
// PIN_E_NOSYS stub) is left NULL, and the UI shows its action as "coming soon".
#define ABI_HAS(f) (__pin_abi->size >= offsetof(struct pin_abi, f) + sizeof(void *) && __pin_abi->f)
static int st_err(int r) { return r == 0 ? 0 : r == PIN_E_AGAIN ? 1 : r == PIN_E_NOSYS ? UI_NOSYS : r == PIN_E_NOSPC ? -2 : -1; }
static int st_device(int i, ui_storage_dev_t *o)
{
    struct pin_storage_device d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    int r = __pin_abi->storage_device((uint32_t)i, &d);
    if (r) return r == PIN_E_NOSYS ? UI_NOSYS : -1;
    o->kind = (int)d.kind; o->present = (int)d.present; o->read_only = (int)d.read_only; o->can_install = (int)d.can_install;
    o->size_bytes = d.size_bytes; o->free_bytes = d.free_bytes; o->flags = d.flags;
    memcpy(o->label, d.label, sizeof o->label); o->label[sizeof o->label - 1] = 0;
    return 0;
}
static int st_usage(const char *id, ui_app_usage_t *o)
{
    struct pin_app_usage u;
    memset(&u, 0, sizeof u);
    u.size = sizeof u;
    int r = st_err(__pin_abi->app_usage(id, &u));
    if (r == 0) { o->device = (int)u.device; o->app_bytes = u.app_bytes; o->save_bytes = u.save_bytes; o->suspend_bytes = u.suspend_bytes; }
    return r;
}
static int st_uninstall(const char *id, int keep) { return st_err(__pin_abi->app_uninstall(id, keep ? PIN_UNINSTALL_KEEP_SAVES : 0)); }
static int st_move(const char *id, int dev) { return st_err(__pin_abi->app_move(id, (uint32_t)dev)); }
static int st_clear_saves(const char *id) { return st_err(__pin_abi->app_clear_saves(id)); }
static int st_clear_suspend(const char *id) { return st_err(__pin_abi->app_suspend_delete(id)); }
static int st_job(ui_job_t *o)
{
    struct pin_job_status j;
    memset(&j, 0, sizeof j);
    j.size = sizeof j;
    int r = __pin_abi->job_status(&j);
    if (r) return st_err(r);
    o->state = (int)j.state; o->progress = j.progress; o->result = j.result;
    memcpy(o->text, j.text, sizeof o->text); o->text[sizeof o->text - 1] = 0;
    memcpy(o->error, j.error, sizeof o->error); o->error[sizeof o->error - 1] = 0;
    return 0;
}
// Launch over a game that can't be suspended, after the user agreed to quit
// it (rc9 PIN_LAUNCH_F_QUIT_OK). Older kernels ignore the flag and never
// return PIN_E_NOSUSPEND, so this is only reached on rc9.
#ifndef PIN_LAUNCH_F_QUIT_OK
#define PIN_LAUNCH_F_QUIT_OK 1u
#endif
static int launch_quit_ok(const char *id) { pin_shell_auto_games_pause(); int r=__pin_abi->app_launch(id, "", PIN_LAUNCH_F_QUIT_OK); pin_shell_auto_games_resume(); return r; }
// Suspended games (rc7 app_suspend_list, app_resume_id; rc9
// app_suspend_to_card): Home's tiles and Resume. (to_card stays wired; the UI no longer offers "Save to card".) Only
// snapshots this console can resume are listed.
static int susp_list_ok;                  // the kernel has app_suspend_list (else: app_suspended's one game)
static int susp_list(ui_susp_t *o, int max)
{
    if (!susp_list_ok) {                  // one game; held in RAM when it has nothing on the card yet
        char id[65] = "";
        if (max < 1 || __pin_abi->app_suspended(id) != 1 || !id[0]) return 0;
        struct pin_app_usage u;
        memset(&u, 0, sizeof u); u.size = sizeof u;
        memset(&o[0], 0, sizeof o[0]);
        memcpy(o[0].id, id, sizeof id);
        o[0].in_ram = !(ABI_HAS(app_usage) && __pin_abi->app_usage(id, &u) == 0 && u.suspend_bytes);
        o[0].bytes = u.suspend_bytes;
        return 1;
    }
    struct pin_suspend_entry e[16];
    memset(e, 0, sizeof e);
    int n = __pin_abi->app_suspend_list(e, 16, 0), k = 0;
    if (n < 0) return n;
    for (int i = 0; i < n && i < 16 && k < max; i++) {
        if (!e[i].valid) continue;
        memset(&o[k], 0, sizeof o[k]);
        memcpy(o[k].id, e[i].id, sizeof o[k].id - 1);
        o[k].in_ram = e[i].in_ram != 0;
        o[k].bytes = e[i].bytes;
        o[k].created_us = e[i].created_unix_us;
        o[k].saves_changed = (e[i]._reserved[0] & 1) != 0;   // rc9 proposal: flags, PIN_SUSPEND_F_SAVES_CHANGED
        o[k].has_still = (e[i]._reserved[0] & PIN_SUSPEND_F_STILL) != 0;
        k++;
    }
    return k;
}
#ifdef PIN_SHELL_HAS_SUSPEND_LIST_REQ
// The same, on a worker (PIN_REQ_SUSPEND_LIST, kernel 7.1.1+): no card walk in a frame.
static int susp_list_worker(ui_susp_t *o, int max)
{
    struct pin_suspend_entry e[16];
    memset(e, 0, sizeof e);
    int n = pin_shell_suspend_list(e, 16), k = 0;
    if (n == PIN_E_NOSYS) return UI_E_NOWORKER;
    if (n < 0) return n;
    for (int i = 0; i < n && i < 16 && k < max; i++) {
        if (!e[i].valid) continue;
        memset(&o[k], 0, sizeof o[k]);
        memcpy(o[k].id, e[i].id, sizeof o[k].id - 1);
        o[k].in_ram = e[i].in_ram != 0;
        o[k].bytes = e[i].bytes;
        o[k].created_us = e[i].created_unix_us;
        o[k].saves_changed = (e[i]._reserved[0] & 1) != 0;
        o[k].has_still = (e[i]._reserved[0] & PIN_SUSPEND_F_STILL) != 0;
        k++;
    }
    return k;
}
#endif
static int susp_resume_id(const char *id) { pin_shell_auto_games_pause(); int r=__pin_abi->app_resume_id(id); pin_shell_auto_games_resume(); return r; }   // no return on success
static int susp_to_card(void)
{
    if (!ABI_HAS(app_suspend_to_card)) return -3;
    int r = __pin_abi->app_suspend_to_card();
    return r == 0 ? 0 : r == PIN_E_NOSUSPEND ? PIN_E_NOSUSPEND : r == PIN_E_NOENT ? -2 : r == PIN_E_NOSYS ? -3 : -1;
}
static int susp_del(const char *id) { return __pin_abi->app_suspend_delete(id) == 0 ? 0 : -1; }   // a game in RAM: closed without its save window
static ui_susp_calls_t susp_calls;
// Cloud suspends (libpinshell pin_shell_cloud.h): uploads run by themselves;
// the dashboard shows conflicts and the player's choice.
#ifdef PIN_SHELL_HAS_CLOUD
static int cloud_conflicts(ui_cloud_conflict_t *o, int max)
{
    struct pin_cloud_conflict c[8];
    int n = pin_shell_cloud_conflicts(c, max < 8 ? max : 8);
    for (int i = 0; i < n && i < max && i < 8; i++) {
        memset(&o[i], 0, sizeof o[i]);
        snprintf(o[i].id, sizeof o[i].id, "%s", c[i].game_id);
        snprintf(o[i].title, sizeof o[i].title, "%s", c[i].title);
        snprintf(o[i].here_name, sizeof o[i].here_name, "%s", c[i].here_name);
        snprintf(o[i].cloud_name, sizeof o[i].cloud_name, "%s", c[i].cloud_name);
        o[i].here_created = c[i].here_created;
        o[i].cloud_created = c[i].cloud_created;
    }
    return n < max ? n : max;
}
static int cloud_resolve(const char *id, int keep)
{
    return pin_shell_cloud_resolve(id, keep == UI_CLOUD_KEEP_CLOUD ? PIN_CLOUD_KEEP_CLOUD : PIN_CLOUD_KEEP_HERE);
}
static void cloud_info(ui_cloud_info_t *o)
{
    struct pin_cloud_info i;
    memset(&i, 0, sizeof i);
    pin_shell_cloud_info(&i);
    memset(o, 0, sizeof *o);
    o->state = i.state; o->op = i.op; o->progress = i.progress; o->automatic = i.automatic;
    o->saves = i.step == PIN_CLOUD_STEP_SAVES;
    snprintf(o->id, sizeof o->id, "%s", i.game_id);
    snprintf(o->error, sizeof o->error, "%s", i.error);
}
static int cloud_refresh(void) { return pin_shell_cloud_refresh(); }
static int cloud_list(ui_cloud_entry_t *o, int max)
{
    int n = pin_shell_cloud_count();
    if (n < 0) return -1;
    int k = 0;
    struct pin_cloud_suspend c;
    for (int i = 0; i < n && k < max; i++) {
        if (pin_shell_cloud_get(i, &c) != 0) continue;
        ui_cloud_entry_t *e = &o[k++];
        memset(e, 0, sizeof *e);
        snprintf(e->id, sizeof e->id, "%s", c.game_id);
        snprintf(e->title, sizeof e->title, "%s", c.title);
        snprintf(e->device, sizeof e->device, "%s", c.device_name);
        e->created = c.created;
        e->game_version = c.game_version;
        e->from_here = c.from_here; e->same_kernel = c.same_kernel; e->claimed = c.claimed; e->synced = c.synced;
    }
    return k;
}
// Continue from the cloud (console docs/suspend-design.md 7.3): libpinshell
// syncs the game's saves first (PIN_CLOUD_STEP_SAVES), then gets the snapshot.
static int cloud_download(const char *id) { return pin_shell_cloud_download(id); }
static int cloud_remove(const char *id) { return pin_shell_cloud_delete(id); }
static void cloud_cancel(void) { pin_shell_cloud_cancel(); }
static const char *cloud_name(void) { return pin_shell_cloud_name(); }
static int cloud_set_name(const char *nm) { return pin_shell_cloud_set_name(nm); }
static void cloud_auto(int on) { pin_shell_cloud_auto(on); }
#ifdef PIN_SHELL_HAS_CLOUD_LAZY
static int cloud_rescan(void) { return pin_shell_cloud_rescan(); }
static unsigned cloud_scan_gen(void) { return pin_shell_cloud_scan_generation(); }
#else
#define cloud_rescan 0
#define cloud_scan_gen 0
#endif
static const ui_cloud_t cloud_calls = { cloud_conflicts, cloud_resolve, cloud_info, cloud_refresh, cloud_list,
                                        cloud_download, cloud_remove, cloud_cancel, cloud_name, cloud_set_name, cloud_auto,
                                        cloud_rescan, cloud_scan_gen };
#endif
// The kernel's launch check (web "Play on" reports "launched" only when the
// launch will go ahead). Kernels without it ignore flags, so it is used only
// after the probe (NULL id + the flag) answers 0; older ones say PIN_E_INVAL.
#ifndef PIN_LAUNCH_F_CHECK
#define PIN_LAUNCH_F_CHECK 2u
#endif
static int duo_ready(void) { return pin_player_connected(2); }
static int launch_check(const char *id) { return __pin_abi->app_launch(id, "", PIN_LAUNCH_F_CHECK); }
// Settings > Theme pictures: system/config/backgrounds/*.jpg|png (sent from a
// phone, PLATFORM_PLAN 7c), decoded by libpinshell (pin_shell.h 0.8).
struct bg_ctx { char (*names)[48]; int n, max; };
static void bg_entry(const char *name, uint64_t size, int is_dir, void *c)
{
    struct bg_ctx *x = c;
    size_t l = strlen(name);
    (void)size;
    if (is_dir || x->n >= x->max || l < 5 || l > 47) return;
    if (strcmp(name + l - 4, ".jpg") && strcmp(name + l - 4, ".png") && strcmp(name + l - 5, ".jpeg")) return;
    memcpy(x->names[x->n++], name, l + 1);
}
static int bg_list(char (*names)[48], int max)
{
    struct bg_ctx c = { names, 0, max };
    pin_save_list("backgrounds", bg_entry, &c);
    return c.n;
}
// An installed game's install / update time: the write time of its
// manifest (an install or update writes it; the kernel has no way to set a
// file's time, so it is when it landed on the card).
static long long app_time(const char *id)
{
    char p[160];
    struct pin_stat st;
    snprintf(p, sizeof p, "pinstant/games/%s/manifest.json", id);
    if (pin_abi()->fs_stat(PIN_ROOT_CARD, p, &st) < 0 || !st.mtime_us) return 0;
    return (long long)(st.mtime_us / 1000000);
}
// Microapp tabs: the installed app's manifest says whether it has a tab of
// its own (ui.h ui_app_tab; read again only when the apps change, ui.c).
static int app_tab(const char *id, ui_app_tab_t *out)
{
    char p[160];
    memset(out, 0, sizeof *out);
    snprintf(p, sizeof p, "pinstant/games/%s/manifest.json", id);
    int fd = pin_abi()->fs_open(PIN_ROOT_CARD, p, PIN_O_READ);
    if (fd < 0) return -1;
    static char j[16384];                   // manifests are a few KB (a description is at most 4000 bytes)
    int64_t n = 0, r;
    while (n < (int64_t)sizeof j - 1 && (r = pin_abi()->fs_read(fd, j + n, sizeof j - 1 - (uint64_t)n)) > 0) n += r;
    pin_abi()->fs_close(fd);
    if (n <= 0 || n >= (int64_t)sizeof j - 1) return n <= 0 ? -1 : 0;   // too big to be a manifest with a tab we understand
    j[n] = 0;
    return ui_app_tab_parse(j, (size_t)n, out);
}
static uint32_t *bg_load(const char *name, int *w, int *h)
{
    char p[80];
    size_t n = 0;
    if (!strcmp(name, UI_BG_BUILTIN)) {               // the dashboard's own (embedded) picture
        size_t bn = 0;
        const unsigned char *bd = ui_bg_builtin(&bn);
        struct pin_image im = pin_shell_image_decode(bd, bn);
        *w = im.w; *h = im.h;
        return (uint32_t *)im.pixels;
    }
    snprintf(p, sizeof p, "backgrounds/%s", name);
    void *d = pin_save_load(p, &n);
    if (!d) return 0;
    struct pin_image im = pin_shell_image_decode(d, n);
    free(d);
    *w = im.w; *h = im.h;
    return (uint32_t *)im.pixels;           // ui.c frees it with free() (malloc'd, as pin_shell_image_free does)
}

// Settings > Theme > From your phone: libpinshell runs the store session;
// once the file is here it is checked (it must decode) and kept as
// backgrounds/phone-<code>.jpg|png, which ui.c then selects.
static struct { int state; char name[48], error[96]; } up;
static int up_start(void)
{
    memset(&up, 0, sizeof up);
    return pin_shell_send_start("background");
}
static void up_cancel(void)
{
    pin_shell_send_cancel();
    memset(&up, 0, sizeof up);
}
static void up_fail(const char *why)
{
    up.state = UI_UP_FAILED;
    snprintf(up.error, sizeof up.error, "%s", why);
}
static void up_keep(const struct pin_send_info *i)
{
    void *d = 0;
    size_t n = 0;
    if (pin_shell_send_take(&d, &n) || !d) { up_fail("The picture didn\xE2\x80\x99t arrive. Try again."); return; }
    struct pin_image im = pin_shell_image_decode(d, n);
    if (!im.pixels) { free(d); up_fail("That file isn\xE2\x80\x99t a picture this console can show (use a JPEG or PNG)."); return; }
    pin_shell_image_free(&im);
    char code[16], p[80];
    int k = 0;
    for (const char *c = i->code; *c && k < 15; c++)
        if ((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z')) code[k++] = (char)(*c | 0x20);
    code[k] = 0;
    snprintf(up.name, sizeof up.name, "phone-%s.%s", k ? code : "picture", strstr(i->mime, "png") ? "png" : "jpg");
    snprintf(p, sizeof p, "backgrounds/%s", up.name);
    int r = pin_save_write(p, d, n);
    free(d);
    if (r) { up_fail("There isn\xE2\x80\x99t room to keep it on the system key."); return; }
    pin_log("dashboard: phone picture %s kept (%d bytes, %dx%d)", up.name, (int)n, i->width, i->height);
    up.state = UI_UP_DONE;
}
static int up_poll(ui_upload_t *o)
{
    memset(o, 0, sizeof *o);
    if (up.state == UI_UP_DONE || up.state == UI_UP_FAILED) {     // ours, until the next start / cancel
        o->state = up.state;
        snprintf(o->name, sizeof o->name, "%s", up.name);
        snprintf(o->error, sizeof o->error, "%s", up.error);
        return 0;
    }
    struct pin_send_info i;
    pin_shell_send_info(&i);
    switch (i.state) {
    case PIN_SEND_STARTING:    o->state = UI_UP_STARTING; break;
    case PIN_SEND_WAITING:     o->state = UI_UP_WAITING; o->expires_s = i.expires_in;
                               snprintf(o->url, sizeof o->url, "%s", i.url); break;
    case PIN_SEND_DOWNLOADING: o->state = UI_UP_RECEIVING; o->progress = i.progress; break;
    case PIN_SEND_DONE:        up_keep(&i); return up_poll(o);
    case PIN_SEND_EXPIRED:     o->state = UI_UP_EXPIRED; break;
    case PIN_SEND_FAILED:
        o->state = UI_UP_FAILED;
        if (i.error_status == 401 || i.error_status == 403) snprintf(o->error, sizeof o->error, "Sign in to your store account on this console first (Settings âº Account).");
        else if (i.error_status == 404) snprintf(o->error, sizeof o->error, "This store can\xE2\x80\x99t receive pictures yet.");
        else if (i.error_status == 413) snprintf(o->error, sizeof o->error, "That picture is too big to send.");
        else if (i.error_status == 0) snprintf(o->error, sizeof o->error, "Couldn\xE2\x80\x99t reach the store. Check the network and try again.");
        else snprintf(o->error, sizeof o->error, "The store couldn\xE2\x80\x99t take it (%s).", i.error[0] ? i.error : "error");
        break;
    default:                   o->state = UI_UP_IDLE; break;
    }
    return 0;
}
static const ui_phone_upload_t up_calls = { up_start, up_poll, up_cancel };
// Settings > Shaders: preview = run it now (returns when it is woken,
// then PIN_EV_RESUMED); inhibit while a code or a job is on screen.

static int saver_preview(const char *id)
{
#ifdef PIN_SHELL_HAS_WORK
    pin_shell_work_stop();                   // the saver comes to the front: the worker session is its to take
#endif
    int r = __pin_abi->screensaver_run(id);
    if (r < 0 && r != -9) pin_log("dashboard: screensaver_run(%s) = %d", id, r);
    return r == -9 || r >= 0 ? 0 : r;           // -9: woken by the player (the usual end)
}
static void saver_inhibit(int on) { __pin_abi->screensaver_inhibit(on ? 1u : 0u); }
// Advanced Wi-Fi settings and fallback for kernels without WFI1. Its Wi-Fi page
// opens over us (we are paused; Back there brings us back, PIN_EV_RESUMED).
static int open_net_settings(void)
{
    int r = __pin_abi->sys_open_page(PIN_SYSPAGE_WIFI);
    if (r < 0) pin_log("dashboard: sys_open_page(Wi-Fi) = %d", r);
    return r;
}
// The link for the read-only panel: net_info's rc6 Wi-Fi fields (a kernel
// that fills only the rc5 64 bytes: not available).
static int net_link(ui_net_link_t *o)
{
    struct pin_net_info n;
    memset(&n, 0, sizeof n);
    n.size = sizeof n;
    if (__pin_abi->net_info(&n) < 0 || n.size < offsetof(struct pin_net_info, _pad2)) return -1;
    memset(o, 0, sizeof *o);
    o->wifi = n.iface == PIN_NET_IFACE_WIFI;
    memcpy(o->ssid, n.ssid, sizeof o->ssid);
    o->ssid[sizeof o->ssid - 1] = 0;
    o->rssi_dbm = n.rssi_dbm;
    o->channel = n.wifi_channel;
    return 0;
}
static ui_storage_t st_calls;
static void storage_setup(void)
{
    static const char *probe = "org.pinstant.probe.none";     // never installed: a real call says NOENT, a stub NOSYS
    struct pin_storage_device d;
    struct pin_app_usage u;
    struct pin_job_status j;
    memset(&d, 0, sizeof d); d.size = sizeof d;
    memset(&u, 0, sizeof u); u.size = sizeof u;
    memset(&j, 0, sizeof j); j.size = sizeof j;
    if (ABI_HAS(storage_device) && __pin_abi->storage_device(0, &d) != PIN_E_NOSYS) st_calls.device = st_device;
    if (ABI_HAS(app_usage) && __pin_abi->app_usage(probe, &u) != PIN_E_NOSYS) st_calls.usage = st_usage;
    int jobs = ABI_HAS(job_status) && __pin_abi->job_status(&j) != PIN_E_NOSYS;
    if (jobs) st_calls.job = st_job;
    if (jobs && ABI_HAS(app_uninstall) && __pin_abi->app_uninstall(probe, PIN_UNINSTALL_KEEP_SAVES) != PIN_E_NOSYS) st_calls.uninstall = st_uninstall;
    if (jobs && ABI_HAS(app_move) && __pin_abi->app_move(probe, 0) != PIN_E_NOSYS) st_calls.move = st_move;
    if (ABI_HAS(app_clear_saves) && __pin_abi->app_clear_saves(probe) != PIN_E_NOSYS) st_calls.clear_saves = st_clear_saves;
    if (ABI_HAS(app_suspend_delete) && __pin_abi->app_suspend_delete(probe) != PIN_E_NOSYS) st_calls.clear_suspend = st_clear_suspend;
    ui_storage = &st_calls;
    ui_launch_quit_ok = launch_quit_ok;
    susp_list_ok = ABI_HAS(app_suspend_list) && __pin_abi->app_suspend_list(0, 0, 0) >= 0;   // NULL, 0: the count
    if (ABI_HAS(app_resume_id) && __pin_abi->app_resume_id(probe) != PIN_E_NOSYS) {   // rc9 kernels; older: pin_shell_resume only
        susp_calls.list = susp_list;
#ifdef PIN_SHELL_HAS_SUSPEND_LIST_REQ
        if (susp_list_ok && pin_shell_work_io()) susp_calls.list_worker = susp_list_worker;
#endif
        susp_calls.resume_id = susp_resume_id;
        if (ABI_HAS(app_suspend_to_card)) susp_calls.to_card = susp_to_card;   // no probe: it would act on a game in RAM
        if (st_calls.clear_suspend) susp_calls.del = susp_del;               // probed above
        ui_susp_calls = &susp_calls;
    }
#ifdef PIN_SHELL_HAS_CLOUD
    ui_cloud = &cloud_calls;
#endif
    if (__pin_abi->app_launch(0, "", PIN_LAUNCH_F_CHECK) == 0) ui_launch_check = launch_check;
    ui_bg_list = bg_list;
    ui_app_time = app_time;
    ui_app_tab = app_tab;
    ui_duo_launch = pin_shell_launch_duo;
    ui_duo_ready = duo_ready;
    ui_bg_load = bg_load;
    ui_phone_upload = &up_calls;
    if (ABI_HAS(screensaver_run)) ui_saver_preview = saver_preview;
    if (ABI_HAS(screensaver_inhibit)) ui_saver_inhibit = saver_inhibit;
    ui_pset_bind(pin_platform_settings_get(pin_boot_info()));   // Settings > <the platform> (PPS1)

    if (ABI_HAS(sys_open_page)) ui_open_net_settings = open_net_settings;
    if (ABI_HAS(net_info)) ui_net_link = net_link;
    pin_log("dashboard: storage calls: device %d usage %d uninstall %d move %d saves %d suspend %d job %d",
            !!st_calls.device, !!st_calls.usage, !!st_calls.uninstall, !!st_calls.move, !!st_calls.clear_saves,
            !!st_calls.clear_suspend, !!st_calls.job);
    pin_log("dashboard: suspended games: list %d resume_id %d to_card %d",
            !!susp_calls.list, !!susp_calls.resume_id, !!susp_calls.to_card);
}

// The UI is laid out in fixed 1080p pixels (design-system tokens, fonts
// pre-rasterised at their token sizes), so it renders at 1920x1080 and the
// HVS scales that to the screen mode.
#define DASH_W 1920
#define DASH_H 1080

static uint64_t t_start;
static uint64_t clock_us(void) { return pin_time_us(); }

// Settings (Settings > System: sounds, volume) in the save root, which for a
// system-drive shell is 1:/system/config, shared by every dashboard version.
static int store_read(const char *name, char *buf, int cap)
{
    int64_t r = pin_save_read(name, buf, (size_t)cap);       // the file's size, may be > cap
    return r < 0 ? -1 : (int)(r > cap ? cap : r);
}
static int store_write(const char *name, const char *buf, int len) { return pin_save_write(name, buf, (size_t)len) < 0 ? -1 : 0; }

// Screensaver settings: the system drive's config/screensaver.json, the file the OS's
// idle timer reads, not the save root (a shell cart's is on the card). saver_cfg.h.
#include "saver_cfg.h"
static int sys_present(void)
{
    const struct pin_abi *a = pin_abi();
    struct pin_stat st;
    return a && a->fs_stat && a->fs_stat(PIN_ROOT_SYSTEM, "config", &st) == 0;
}
static void *sys_read(const char *path, size_t *len) { return pin_shell_file_read(PIN_ROOT_SYSTEM, path, len); }
static int sys_write(const char *path, const void *d, size_t len) { return pin_shell_file_write(PIN_ROOT_SYSTEM, path, d, len); }
static const struct saver_cfg_io saver_io = { sys_present, sys_read, sys_write, store_read, store_write };
static int saver_read(char *buf, int cap) { return saver_cfg_read(&saver_io, buf, cap); }
static int saver_write(const char *buf, int len) { return saver_cfg_write(&saver_io, buf, len); }

// Held state comes from the kernel (input_keys / input_pad), not from
// libpin's event-built copy: when the kernel's event queue is full it drops
// events, and a lost KEY_UP left libpin thinking Up or Down was still held,
// so every later press of it had no edge ("navigation gets stuck", user
// report on v3). The kernel's own state can't drift that way. libpin's
// press edges still count, so a tap shorter than a frame is not missed.
static uint8_t kstate[32];
static int have_kstate;
// Keys still held when the dashboard gets control back (the key that woke the
// screensaver, closed a modal app or the overlay) belong to that, not to us:
// ignored until released. The kernel hands the wake key over as held state
// without a KEY_DOWN (docs/screensavers.md, wake step 5), so without this the
// first frame back would see it as a new press; its release is then ignored.
static uint8_t kmask[32];
static int key(int hid)
{
    int held = have_kstate ? (kstate[hid >> 3] >> (hid & 7)) & 1 : pin_key_down(hid);
    uint8_t bit = (uint8_t)(1u << (hid & 7));
    if (kmask[hid >> 3] & bit) {
        if (held) return 0;
        kmask[hid >> 3] &= (uint8_t)~bit;
        return pin_key_pressed(hid);
    }
    return held || pin_key_pressed(hid);
}
static void keys_mask_held(void)
{
    for (int k = 0; k < 256; k++) {
        int held = have_kstate ? (kstate[k >> 3] >> (k & 7)) & 1 : pin_key_down(k);
        if (held) kmask[k >> 3] |= (uint8_t)(1u << (k & 7));
        else kmask[k >> 3] &= (uint8_t)~(1u << (k & 7));
    }
}

static void read_kernel_keys(void)
{
    have_kstate = pin_input_keys_held(kstate) == 0;   // pin_input.h (OS 7.2: input through the SDK)
    // Log (once) when libpin's copy has drifted from the kernel's: proof of
    // dropped events on hardware.
    static int warned;
    static unsigned bad_frames;
    if (!have_kstate || warned) return;
    static const int watch[] = { PIN_KEY_UP, PIN_KEY_DOWN, PIN_KEY_LEFT, PIN_KEY_RIGHT, PIN_KEY_ENTER, PIN_KEY_ESCAPE, PIN_KEY_TAB };
    int bad = 0;
    for (unsigned i = 0; i < sizeof watch / sizeof watch[0]; i++)
        if (pin_key_down(watch[i]) != ((kstate[watch[i] >> 3] >> (watch[i] & 7)) & 1)) bad = watch[i];
    bad_frames = bad ? bad_frames + 1 : 0;
    if (bad_frames == 30) {
        pin_log("dashboard: key 0x%02x: libpin and kernel disagree for 30 frames (an event was dropped); using the kernel's state", bad);
        warned = 1;
    }
}

// Pads: the kernel's state per slot (falls back to libpin's events).
static int pad_state(int s, struct pin_pad_state *st)
{
    if (pin_pad_get(s, st) == 0) return st->kind != 0;
    if (!pin_pad_connected(s)) return 0;
    memset(st, 0, sizeof *st);
    for (int b = 0; b < 32; b++) if (pin_pad_down(s, b)) st->buttons |= 1u << b;
    for (int a = 0; a < PIN_PAD_AXES; a++) st->axis[a] = (int16_t)pin_pad_axis(s, a);
    return 1;
}
// Buttons still held when the overlay closed (e.g. A on its "Close") are
// the overlay's, not ours: ignored until released.
static uint32_t pad_mask[PIN_PAD_SLOTS];
static void pads_mask_held(void)
{
    for (int s = 0; s < PIN_PAD_SLOTS; s++) {
        struct pin_pad_state st;
        pad_mask[s] = pad_state(s, &st) ? st.buttons : 0;
    }
}
static int pad_btn(int s, const struct pin_pad_state *st, int b)
{
    uint32_t bit = 1u << b;
    if (pad_mask[s] & bit) {
        if (st->buttons & bit) return 0;
        pad_mask[s] &= ~bit;
    }
    return (st->buttons & bit) || pin_pad_pressed(s, b);
}

// HID boot-protocol keyboard report: [0] modifiers, [1] reserved, [2..7] up
// to six keys held (or pressed and released since the last frame, so a quick
// tap still reaches the text field).
static void make_report(unsigned char r[8])
{
    memset(r, 0, 8);
    for (int m = 0; m < 8; m++)
        if (key(PIN_KEY_LEFTCTRL + m)) r[0] |= (unsigned char)(1u << m);
    int n = 2;
    for (int u = PIN_KEY_A; u <= 0x65 && n < 8; u++)
        if (key(u)) r[n++] = (unsigned char)u;
}

// The input used last, for the button hints: switches the moment the other
// device is used (a key or button going down, a stick past the deadzone).
static int pad_last, pad_style, kb_was, pad_was;
static int resumed_ev;                    // PIN_EV_RESUMED seen: a screensaver, modal app or overlay gave us control back
#ifndef PIN_EV_BG_TICK
#define PIN_EV_BG_TICK 42                 // proposed: a background slice under a screensaver
#endif
static int bg_tick_ev;                    // PIN_EV_BG_TICK seen this frame
// The mouse, summed until the next frame (ui.c keeps the pointer). Using it
// makes the hints show the keyboard style.
static int m_dx, m_dy, m_wheel, m_pan;
static unsigned m_down, m_held;
// The observer that was installed before ours: the shell library's (it hooks
// in ps_init, which ui_init reaches first). It needs the kernel's card, net
// and job-done events: without the job-done one an uninstalled game stayed
// in Settings > Storage, and a removed bridge kept its store, until a restart.
static void (*ev_next)(const struct pin_event *);
static void on_event(const struct pin_event *ev)
{
    if (ev_next) ev_next(ev);
    switch (ev->type) {
    case PIN_EV_RESUMED: resumed_ev = 1; break;
    case PIN_EV_BG_TICK: bg_tick_ev = 1; break;
    case PIN_EV_MOUSE_MOVE: m_dx += ev->value; m_dy += ev->value2; pad_last = 0; break;
    case PIN_EV_MOUSE_WHEEL: m_wheel += ev->value; m_pan += ev->value2; pad_last = 0; break;
    case PIN_EV_MOUSE_BUTTON:
        if (ev->code < 3) {
            unsigned b = 1u << ev->code;
            if (ev->value) { m_down |= b; m_held |= b; } else m_held &= ~b;
        }
        pad_last = 0;
        break;
    }
}
static void events_hook(void)
{
    if (pin_input_event_hook == on_event) return;
    ev_next = pin_input_event_hook;          // chain, never replace
    pin_input_event_hook = on_event;
}
static int style_kind(int kind)
{
    if (kind == PIN_PAD_KIND_PS4 || kind == PIN_PAD_KIND_PS5) return UI_PAD_PLAYSTATION;
    if (kind == PIN_PAD_KIND_SWITCH) return UI_PAD_NINTENDO;
    return UI_PAD_XBOX;
}
static int style_of(const struct pin_pad_state *st) { return style_kind(st->kind); }
// What was used last, from the kernel (rc7 input_last_device), which also saw
// the input while a game, the mini-dash or a modal app had it: at start (after
// hold-Guide the dashboard starts again) and when the overlay closes. Older
// kernels say NOSYS: then only our own tracking counts.
static void sync_last_device(void)
{
    int kind = 0, r = pin_input_last_device(&kind);
    if (r == PIN_INPUT_PAD) { pad_last = 1; pad_style = style_kind(kind); }
    else if (r == PIN_INPUT_KEYBOARD) pad_last = 0;
}
// OS 7's HNT1 side table (pin_hints.h): the kernel's record of the device
// used last (mouse included) and that pad's family and button layout, the
// one every program's hints follow. Older kernels don't serve it: then our
// own tracking above counts, and no pad is taken as swapped.
static const struct pin_hints_api *hnt;
static int hnt_looked, pad_swap;
static void hints_sync(void)
{
    if (!hnt_looked) {
        hnt_looked = 1;
        const struct pin_boot *b = pin_boot_info();
        if (b && b->size >= offsetof(struct pin_boot, get_abi) + sizeof b->get_abi && b->get_abi) {
            const struct pin_hints_api *a = (const struct pin_hints_api *)b->get_abi(PIN_HINTS_ABI, sizeof *a);
            if (a && a->abi_major == PIN_HINTS_ABI && a->size >= sizeof *a && a->input_hint) hnt = a;
        }
    }
    struct pin_input_hint h;
    memset(&h, 0, sizeof h);
    if (!hnt || hnt->input_hint(&h)) {             // older kernel: a Switch pad is on its default Nintendo layout
        pad_swap = pad_style == UI_PAD_NINTENDO;   // (confirm is its right-hand A, as the kernel swaps it)
        return;
    }
    pad_last = h.device == PIN_HINT_DEV_PAD;
    if (h.pad_kind) { pad_style = h.family; pad_swap = (h.flags & PIN_HINT_F_SWAPPED) != 0; }   // UI_PAD_* = PIN_HINT_FAMILY_*
}
// The OS on-screen keyboard (OSK1): ui.c opens it when a text field is
// activated with a pad. Older kernels don't serve it: ui.c's fields then
// take a keyboard only, as before.
static const struct pin_osk_api *osk;
static int g_osk_open(int kind, const char *title, const char *text, int max_len)
{
    struct pin_osk_params p;
    memset(&p, 0, sizeof p);
    p.size = sizeof p;
    p.kind = (uint32_t)kind;
    p.flags = PIN_OSK_F_PREVIEW | (kind == PIN_OSK_PASSWORD ? PIN_OSK_F_KEEP_ON_KEY : 0);         // the field may sit under the panel
    p.max_len = (uint32_t)(max_len < 1 ? 1 : max_len > PIN_OSK_LEN_MAX ? PIN_OSK_LEN_MAX : max_len);
    p.title = title;
    p.text = text;
    p.cursor = -1;
    int r = osk->open(&p);
    if (r) pin_log("dashboard: the on-screen keyboard didn't open (%d)", r);
    return r;
}
static int g_osk_poll(int *type, char *text, int cap)
{
    static struct pin_osk_event e;
    e.size = sizeof e;
    if (osk->poll(&e) != 1) return 0;
    *type = (int)e.type;
    snprintf(text, (size_t)cap, "%s", e.text);
    memset(e.text, 0, sizeof e.text);
    return 1;
}
static void g_osk_close(void) { osk->close(); }
static void osk_setup(const struct pin_boot *b)
{
    if (!b || b->size < offsetof(struct pin_boot, get_abi) + sizeof b->get_abi || !b->get_abi) return;
    const struct pin_osk_api *a = (const struct pin_osk_api *)b->get_abi(PIN_OSK_ABI, sizeof *a);
    if (!a || a->major != PIN_OSK_ABI || a->size < sizeof *a || !a->open || !a->poll || !a->close) return;
    osk = a;
    ui_osk_open = g_osk_open;
    ui_osk_poll = g_osk_poll;
    ui_osk_close = g_osk_close;
}
// The OS pointer (rc9 112..115): the console draws the glass pointer on its
// own plane; we only read where it is. Pads hide it, keys don't (the
// keyboard and the mouse are used together). A kernel without it says NOSYS:
// then ui.c draws its own arrow from the mouse events.
static int ptr_os;
// Web store "Install on" / "Play on" (pin_shell.h 0.9, 7b): libpinshell
// holds the token, the long-poll and the checks; ui.c acts and reports.
// Before a launch the LAUNCHED report is flushed (we are unloaded next), and
// the command id is kept in web_launch.json (the save folder, shared by
// every dashboard version) so a crash can still be reported as FAILED by
// the dashboard that starts afterwards.
#ifdef PIN_SHELL_HAS_WEB
static char web_last_cmd[40], web_last_game[65];   // the newest launch command handed to ui.c
static int web_next(ui_web_cmd_t *o)
{
    struct pin_web_cmd c;
    if (pin_shell_web_next(&c) != 1) return 0;
    memset(o, 0, sizeof *o);
    memcpy(o->id, c.id, sizeof o->id); o->id[sizeof o->id - 1] = 0;
    o->action = c.action;
    memcpy(o->game, c.game, sizeof o->game); o->game[sizeof o->game - 1] = 0;
    memcpy(o->title, c.title, sizeof o->title); o->title[sizeof o->title - 1] = 0;
    o->version = c.version;
    if (c.action == PIN_WEB_LAUNCH) { snprintf(web_last_cmd, sizeof web_last_cmd, "%s", o->id); snprintf(web_last_game, sizeof web_last_game, "%s", o->game); }
    return 1;
}
static void web_report(const char *id, int st, int pct, const char *detail)
{
    pin_shell_web_report(id, st, pct, detail);
    if (st != PIN_WEB_LAUNCHED) return;
    if (!strcmp(id, web_last_cmd)) {             // {"cmd":..,"game":..}: ids and game ids are [A-Za-z0-9._-]
        char j[160];
        int n = snprintf(j, sizeof j, "{\"cmd\":\"%s\",\"game\":\"%s\"}", web_last_cmd, web_last_game);
        if (n > 0 && n < (int)sizeof j) store_write("web_launch.json", j, n);
    }
    pin_shell_web_flush(500);                    // out before the launch unloads us
}
static int web_cancelled(const char *id) { return pin_shell_web_cancelled(id); }
static void web_hello(void) { pin_shell_web_hello(); }
static const ui_web_t web_calls = { web_next, web_report, web_cancelled, web_hello };
static const char *json_str(const char *j, const char *key, char *out, int n)
{
    char k[24];
    snprintf(k, sizeof k, "\"%s\":\"", key);
    const char *p = strstr(j, k);
    out[0] = 0;
    if (!p) return out;
    p += strlen(k);
    int i = 0;
    while (*p && *p != '"' && i < n - 1) out[i++] = *p++;
    out[i] = 0;
    return out;
}
// Once the web store is on after a start (reports need it): the last launch
// from the web is settled. A crash is reported FAILED (the one correction
// after LAUNCHED); a game that ran (or a restart that can't tell, e.g. a
// reboot) is reported LAUNCHED again, in case that report didn't get out
// before we were unloaded (the store answers 409 if it already has it);
// another program having run instead means the launch never happened.
// Either way the record goes.
static void web_launch_aftermath(void)
{
    char j[160], cmd[40], game[65], last[65];
    int n = store_read("web_launch.json", j, sizeof j - 1), status = 0;
    if (n <= 0) return;
    j[n] = 0;
    json_str(j, "cmd", cmd, sizeof cmd);
    json_str(j, "game", game, sizeof game);
    if (cmd[0] && game[0]) {
        int known = pin_shell_last_run(last, sizeof last, &status) == 0 && last[0];
        int st = !known || !strcmp(last, game) ? (status < 0 && known ? PIN_WEB_FAILED : PIN_WEB_LAUNCHED) : PIN_WEB_FAILED;
        const char *why = st == PIN_WEB_LAUNCHED ? "" : known && !strcmp(last, game) ? "the game stopped with an error"
                                                                                       : "the game didn't start";
        int r = pin_shell_web_report(cmd, st, 0, why);
        pin_log("dashboard: web launch %s (%s): last run %s (%d): %s %s", cmd, game, known ? last : "unknown", status,
                st == PIN_WEB_LAUNCHED ? "launched" : "failed", r == 0 ? "reported" : "not reported");
    }
    store_write("web_launch.json", "{}", 2);
}
// Started once signed in (and again after a sign-in): start is cheap and
// does nothing when running. A store that refused the token is asked again
// only every 10 minutes.
static void web_log_state(const char *why)
{
    static const char *names[] = { "off", "connecting", "online", "offline (retrying)", "unavailable" };
    static int last = -1, last_err = -1;
    struct pin_web_info wi;
    pin_shell_web_info(&wi);
    if (wi.state == last && wi.error_status == last_err && !why) return;
    last = wi.state; last_err = wi.error_status;
    pin_log("dashboard: web: %s%s%s (console %s, pending %d, dropped %u, error %d %s)",
            wi.state >= 0 && wi.state <= 4 ? names[wi.state] : "?", why ? " after " : "", why ? why : "",
            wi.console[0] ? wi.console : "-", wi.pending, (unsigned)wi.dropped, wi.error_status, wi.error);
}
static int aftermath_done;                           // web_launch_aftermath ran (once the web is on)
static void web_tick(void)
{
    static uint64_t next_us;
    static int refused;
    web_log_state(0);                                // one line per state change
    uint64_t now = pin_time_us();
    if (now < next_us) return;
    struct pin_web_info wi;
    pin_shell_web_info(&wi);
    if (wi.state == PIN_WEB_UNAVAILABLE && refused) { refused = 0; next_us = now + 600ull * 1000000; pin_log("dashboard: web: refused; next try in 10 min"); return; }
    if (wi.state == PIN_WEB_OFF || wi.state == PIN_WEB_UNAVAILABLE) {
        int r = pin_shell_web_start();
        refused = r == 0;
        static int logged_start = 0;
        if (r == 0 || !logged_start) { web_log_state(r == 0 ? "start" : "start refused locally"); logged_start = 1; }
        if (r == 0 && !aftermath_done) { aftermath_done = 1; web_launch_aftermath(); }
    }
    next_us = now + 5ull * 1000000;
}
#endif
// A screensaver covers the screen and the kernel gave us a background slice
// (PIN_EV_BG_TICK, about once a second): keep the network moving (the web
// store's long-poll and reports, phone uploads, downloads) and draw nothing.
// Something that needs the screen - a web store command waiting, or a store
// job running - ends the screensaver (screensaver_inhibit(1) does that in a
// slice) and the normal frame runs. Returns 1 when the slice is over.
static int bg_slice(void)
{
    pin_shell_auto_games_idle(1);
    pin_shell_poll();
    int want = pin_shell_job_progress() >= 0;
#ifdef PIN_SHELL_HAS_WEB
    web_tick();
    struct pin_web_info wi;
    pin_shell_web_info(&wi);
    if (wi.pending > 0) want = 1;
#endif
    if (want && ABI_HAS(screensaver_inhibit)) {
        __pin_abi->screensaver_inhibit(1);           // ends the screensaver (we are in a slice)
        __pin_abi->screensaver_inhibit(0);           // ui.c sets its own inhibit as before
        pin_log("dashboard: screensaver ended for a %s", want && pin_shell_job_progress() < 0 ? "web store command" : "store job");
        return 0;
    }
    __pin_abi->display_wait_vsync(0);                // the slice ends here; the screensaver runs on
    return 1;
}
static void pointer_setup(void)
{
    if (pin_pointer_show(1) != 0) { ptr_os = 0; return; }
    struct pin_pointer_config c;
    memset(&c, 0, sizeof c);
    c.size = sizeof c;
    c.flags = PIN_POINTER_HIDE_ON_PAD;          // not HIDE_ON_KEY
    c.idle_hide_ms = 5000;
    c.speed_pct = 100;
    int r = pin_pointer_config(&c);
    if (!ptr_os) pin_log("dashboard: OS pointer on (config %d)", r);
    ptr_os = 1;
}
// After pin_input_update: coming back from something that had the input.
static void after_input(void)
{
    if (!resumed_ev) return;
    resumed_ev = 0;
    keys_mask_held();
    pads_mask_held();
    sync_last_device();
    m_dx = m_dy = m_wheel = m_pan = 0;       // the input that woke the screensaver is not ours
    m_down = m_held = 0;
    if (ptr_os) pointer_setup();            // ours again after a screensaver or modal app
}

static unsigned held_actions(const unsigned char report[8])
{
    unsigned h = 0;
    int kb_any = report[0] || report[2], pad_any = 0, pad_sty = pad_style;
    if (key(PIN_KEY_UP)) h |= UIK_UP;
    if (key(PIN_KEY_DOWN)) h |= UIK_DOWN;
    if (key(PIN_KEY_LEFT)) h |= UIK_LEFT;
    if (key(PIN_KEY_RIGHT)) h |= UIK_RIGHT;
    if (key(PIN_KEY_ENTER) || key(PIN_KEY_KP_ENTER) || key(PIN_KEY_E) || key(PIN_KEY_SPACE)) h |= UIK_OK;
    if (key(PIN_KEY_ESCAPE)) h |= UIK_BACK;
    if (ui_wifi_active() && key(PIN_KEY_R)) h |= UIK_ALT;
    int ctrl = key(PIN_KEY_LEFTCTRL) || key(PIN_KEY_RIGHTCTRL), shift = key(PIN_KEY_LEFTSHIFT) || key(PIN_KEY_RIGHTSHIFT);
    if (key(PIN_KEY_TAB)) h |= !ctrl ? UIK_TAB : shift ? UIK_TAB_PREV : UIK_TAB_NEXT;   // Ctrl+(Shift+)Tab: next / previous tab
    if (key(PIN_KEY_PAGEUP)) h |= UIK_PAGE_UP;
    if (key(PIN_KEY_PAGEDOWN)) h |= UIK_PAGE_DOWN;
    // gamepads: d-pad / left stick = arrows, A / Start = OK, B = Back, View = tab bar
    for (int s = 0; s < PIN_PAD_SLOTS; s++) {
        struct pin_pad_state st;
        if (!pad_state(s, &st)) continue;
        int ly = st.axis[PIN_PAD_AXIS_LY], lx = st.axis[PIN_PAD_AXIS_LX];   // +Y = down
        unsigned v = 0;
        if (pad_btn(s, &st, PIN_PAD_UP) || ly < -20000) v |= UIK_UP;
        if (pad_btn(s, &st, PIN_PAD_DOWN) || ly > 20000) v |= UIK_DOWN;
        if (pad_btn(s, &st, PIN_PAD_LEFT) || lx < -20000) v |= UIK_LEFT;
        if (pad_btn(s, &st, PIN_PAD_RIGHT) || lx > 20000) v |= UIK_RIGHT;
        if ((v & (UIK_UP | UIK_DOWN)) == (UIK_UP | UIK_DOWN)) v &= ~(unsigned)(UIK_UP | UIK_DOWN);      // never both
        if ((v & (UIK_LEFT | UIK_RIGHT)) == (UIK_LEFT | UIK_RIGHT)) v &= ~(unsigned)(UIK_LEFT | UIK_RIGHT);
        if (pad_btn(s, &st, PIN_PAD_A) || pad_btn(s, &st, PIN_PAD_START)) v |= UIK_OK;
        if (pad_btn(s, &st, PIN_PAD_B)) v |= UIK_BACK;
        v |= ui_pad_xy(pad_btn(s, &st, PIN_PAD_X), pad_btn(s, &st, PIN_PAD_Y), 0);
        if (pad_btn(s, &st, PIN_PAD_BACK)) v |= UIK_TAB;
        if (pad_btn(s, &st, PIN_PAD_LB)) v |= UIK_TAB_PREV;          // bumpers: previous / next tab
        if (pad_btn(s, &st, PIN_PAD_RB)) v |= UIK_TAB_NEXT;
        int ry = st.axis[PIN_PAD_AXIS_RY];                           // right stick: scroll a text box
        if (ry < -16000) v |= UIK_SCROLL_UP;
        if (ry > 16000) v |= UIK_SCROLL_DOWN;
        if (pad_btn(s, &st, PIN_PAD_LT)) v |= UIK_PAGE_UP;           // triggers (past 50 %): page up / down
        if (pad_btn(s, &st, PIN_PAD_RT)) v |= UIK_PAGE_DOWN;
        if ((v & (UIK_PAGE_UP | UIK_PAGE_DOWN)) == (UIK_PAGE_UP | UIK_PAGE_DOWN)) v &= ~(unsigned)(UIK_PAGE_UP | UIK_PAGE_DOWN);
        if (v || (st.buttons & ~(1u << PIN_PAD_GUIDE))) { pad_any = 1; pad_sty = style_of(&st); }
        h |= v;
    }
    if (kb_any && !kb_was) pad_last = 0;
    if (pad_any && !pad_was) { pad_last = 1; pad_style = pad_sty; }
    kb_was = kb_any; pad_was = pad_any;
    return h;
}

static const struct ui_auto_games_api auto_games_api={pin_shell_auto_games_set,pin_shell_auto_games_status};

// Live view: the kernel's PLV1 side table (shells only; older kernels do not
// serve it and the dashboard shows artwork as before).
static const struct pin_live_view_api *live;
static int live_still(const char *id, uint32_t *xrgb, int cap_px, ui_still_t *out)
{
    struct pin_live_still st;
    memset(&st, 0, sizeof st);
    st.size = sizeof st;
    int r = xrgb ? live->still_read(id, xrgb, (uint32_t)cap_px * 4u, &st) : live->still_info(id, &st);
    if (r) return r;
    if (!st.width || !st.height || st.stride != st.width * 4u) return -1;     // rows without padding only
    if (out) { out->w = (int)st.width; out->h = (int)st.height; out->created_us = (long long)st.created_unix_us; }
    return 0;
}
// OS 7 appends art_read to PLV1 (the screenshot kept as card art of a game
// without any). An older SDK header lacks it: then it is read past the end of
// the struct we know, when the kernel says its table is that long.
#ifdef PIN_LIVE_VIEW_HAS_ART_READ
struct plv1_art { struct pin_live_view_api base; };
#define PLV1_ART_READ(l) ((l)->art_read)
#define PLV1_ART_END (offsetof(struct pin_live_view_api, art_read) + sizeof(void *))
#else
struct plv1_art {
    struct pin_live_view_api base;
    int (*art_read)(const char *id, void *xrgb, uint32_t cap_bytes, struct pin_live_still *out);
};
#define PLV1_ART_READ(l) (((const struct plv1_art *)(l))->art_read)
#define PLV1_ART_END sizeof(struct plv1_art)
#endif
static int live_art(const char *id, uint32_t *xrgb, int cap_px, ui_still_t *out)
{
    if (!xrgb) return -1;
    struct pin_live_still st;
    memset(&st, 0, sizeof st);
    st.size = sizeof st;
    int r = PLV1_ART_READ(live)(id, xrgb, (uint32_t)cap_px * 4u, &st);
    if (r) return r;
    if (!st.width || !st.height || st.stride != st.width * 4u) return -1;
    if (out) { out->w = (int)st.width; out->h = (int)st.height; out->created_us = (long long)st.created_unix_us; }
    return 0;
}
#ifdef PGL_HAS_PLANE_ALPHA
static void ui_log_line(const char *line) { pin_log("%s", line); }
static int live_view(const char *id, int *min_w, int *min_h)
{
    struct pin_live_info inf;
    memset(&inf, 0, sizeof inf);
    inf.size = sizeof inf;
    int ir = live->info(&inf);
    if (ir != 0 || (inf.state != PIN_LIVE_FROZEN && inf.state != PIN_LIVE_RUNNING) ||
        !(inf.flags & PIN_LIVE_F_VIEW) || strcmp(inf.id, id) || inf.view_w != DASH_W || inf.view_h != DASH_H) {
        static char said[72];                                       // once per game: why there is no picture
        if (strcmp(said, id)) {
            snprintf(said, sizeof said, "%s", id);
            pin_log("dashboard: live view of %s: none (info %d, state %u, flags %x, view %ux%u, id %s)",
                    id, ir, (unsigned)inf.state, (unsigned)inf.flags, (unsigned)inf.view_w, (unsigned)inf.view_h, inf.id);
        }
        return 0;                                                   // the UI's pixels are the screen's only at 1920x1080
    }
    *min_w = (int)inf.min_w; *min_h = (int)inf.min_h;
    return inf.state == PIN_LIVE_RUNNING ? 2 : 1;                  // 2: it runs on under the dashboard, the picture is live
}
static int live_place(int x, int y, int w, int h, int rest)
{
    static int no_rest;                                            // a kernel from before PIN_LIVE_PLACE_REST
    struct pin_live_place pl;
    memset(&pl, 0, sizeof pl);
    pl.size = sizeof pl;
    pl.flags = PIN_LIVE_PLACE_UNDER | (rest && !no_rest && w && h ? PIN_LIVE_PLACE_REST : 0);
    pl.x = x; pl.y = y; pl.w = (uint32_t)w; pl.h = (uint32_t)h;
    pl.alpha = 255;
    int r = live->place(&pl);
    if (r == PIN_E_INVAL && (pl.flags & PIN_LIVE_PLACE_REST)) {
        pl.flags &= ~PIN_LIVE_PLACE_REST;
        r = live->place(&pl);
        if (r == 0) no_rest = 1;
    }
    return r;
}
static int live_alpha(int on) { pgl_plane_alpha = on; return 0; }
#endif
static const struct pin_live_surface_api *live_source;
static int live_resolve_texture(unsigned texture, unsigned w, unsigned h, unsigned radius, uint64_t *serial)
{
    return pgl_live_texture(texture,live_source,w,h,radius,serial);
}
static ui_live_t live_calls;
static void live_setup(const struct pin_boot *b)
{
    live = b && b->get_abi ? (const struct pin_live_view_api *)b->get_abi(PIN_LIVE_VIEW_ABI, sizeof(struct pin_live_view_api)) : 0;
    if (live && (live->abi_major != PIN_LIVE_VIEW_ABI || live->size < sizeof *live || !live->info || !live->place ||
                 !live->still_info || !live->still_read)) live = 0;
    if (!live) { pin_log("dashboard: live view: not served by this kernel"); return; }
    live_calls.still = live_still;
    if (live->size >= PLV1_ART_END && PLV1_ART_READ(live)) live_calls.art = live_art;   // OS 7: kept card art
#ifdef PGL_HAS_PLANE_ALPHA
    live_calls.view = live_view;
    live_calls.place = live_place;
    live_calls.plane_alpha = live_alpha;
    const struct pin_live_surface_api *source =
        (const struct pin_live_surface_api *)b->get_abi(PIN_LIVE_SURFACE_ABI, sizeof *source);
    if (source && source->abi_major == PIN_LIVE_SURFACE_ABI && source->size >= sizeof *source) {
        live_source = source;
        live_calls.resolve_texture = live_resolve_texture;
    }
#endif
    ui_live = &live_calls;
    pin_log("dashboard: live view: stills%s", live_calls.view ? " + the frozen game's picture" : "");
    ui_log_hook = ui_log_line;
}

// Back from a game that stays suspended (hold Home, or it went to the
// card): its picture shrinks from the whole screen into its card. At start,
// and each time a launch call returns to the resident dashboard.
static void back_from_game(void)
{
    const struct pin_boot *b = pin_boot_info();
    if (ui_live && (b->launch_reason == PIN_LAUNCH_APP_SUSPENDED || b->launch_reason == PIN_LAUNCH_APP_EXITED)) {
        struct pin_live_info inf;
        memset(&inf, 0, sizeof inf);
        inf.size = sizeof inf;
        // held in memory: the kernel's name for it (an engine-run game is the game, not the engine)
        if (b->launch_reason == PIN_LAUNCH_APP_SUSPENDED && live->info(&inf) == 0 &&
            (inf.state == PIN_LIVE_FROZEN || inf.state == PIN_LIVE_RUNNING) && inf.id[0])
            ui_live_returned(inf.id);
        else if (b->last_app_id && b->last_app_id[0])
            ui_live_returned(b->last_app_id);
    }
}

#ifndef PIN_LAUNCH_F_STAY
#define PIN_LAUNCH_F_STAY 4u
#endif
static int stay_set(int on)
{
    int r = __pin_abi->app_launch(0, on ? "" : "off", PIN_LAUNCH_F_STAY);
    if (r != 0) return r;
    ui_stay = on;
    ui_stay_returned = on ? back_from_game : 0;
    pin_log("dashboard: games %s in the background%s", on ? "keep running" : "pause", on ? "; it stays loaded behind them" : "");
    return 0;
}

// The dashboard's renderer gate (docs/CONSOLE-UPDATE-PLAN.md R3 / S1.3 / T7).
// A host with no PIN_PGL_ABI table (OS 7.4.0 and older) starts us, draws
// nothing and never says so; a host that serves the table can still refuse at
// open(), which pgl swallows (ugfx_init ignores pgl_init's result). Either way
// the screen is blank, so we exit with a negative code instead: the OS counts
// it as a crash, and three of them reach recovery with the previous version
// offered, with no 2-second limit (see pin_renderer_check.h).
//
// Both halves run before ui_init(), before any store, storage, network, worker
// or settings code: ui_init() arms "fx_trial" on the card (fx_trial_check),
// and leaving after that would turn the player's effects down on the next
// start. The renderer is proved by opening it here with pgl_init() and closing
// it again with pgl_shutdown(); ui_init() opens it a second time, which pgl
// supports (pglb_init closes what is open, and the host's open() calls
// close_all() first). A host that serves a renderer takes the same path as
// before, one open/close at startup.
static void renderer_gate(const struct pin_boot *b)
{
    if (!pin_renderer_ok(b)) {
        pin_logl(PIN_LOG_ERROR, "dashboard: this host has no pgl renderer (no PIN_PGL_ABI table); exiting (%d) so the console falls back to the previous dashboard", PIN_RENDERER_EXIT);
        pin_exit(PIN_RENDERER_EXIT);
    }
    pgl_init(DASH_W, DASH_H);                 // opens the host's renderer, or logs and opens nothing
    if (!pin_renderer_opened((const char *)glGetString(GL_RENDERER))) {
        pin_logl(PIN_LOG_ERROR, "dashboard: the host refused the renderer (pgl opened nothing); exiting (%d) so the console falls back to the previous dashboard", PIN_RENDERER_EXIT);
        pin_exit(PIN_RENDERER_EXIT);
    }
    pgl_shutdown();                           // ui_init() opens it again
}

int pin_dashboard_run(const struct pin_dash_layout *layout)
{
    renderer_gate(pin_boot_info());        // first: nothing is read or written before this
    pin_dashboard_set_layout(layout);
    const struct pin_boot *b = pin_boot_info();
    const struct pin_debug_nav_api *debug_nav = b && b->get_abi ?
        (const struct pin_debug_nav_api *)b->get_abi(PIN_DEBUG_NAV_ABI,sizeof(struct pin_debug_nav_api)) : 0;
    if(debug_nav && (debug_nav->abi_major!=PIN_DEBUG_NAV_ABI||debug_nav->size<sizeof *debug_nav||!debug_nav->take||!debug_nav->report))debug_nav=0;
    if (b->app_type != PIN_APP_SHELL)
        pin_log("dashboard: not started as a shell (manifest \"type\":\"shell\"); shell calls will fail");

    pin_http_enable_pinsys();            // store calls + downloads may use https:// stores
    ui_auto_games = &auto_games_api;
    ui_clock_us = clock_us;
    ui_store_read = store_read;
    ui_store_write = store_write;
    ui_saver_cfg_read = saver_read;
    ui_saver_cfg_write = saver_write;
    if (pgl_shader_available())          // shader wallpapers: run by the host through pgl
        ui_shader_frame = shader_bg_frame;
    storage_setup();
    osk_setup(b);
    if (osk && b && b->get_abi)
        ui_wifi_bind((const struct pin_wifi_api *)b->get_abi(PIN_WIFI_ABI, sizeof(struct pin_wifi_api)));
#ifdef PIN_SHELL_HAS_WORK2
    pin_shell_lazy_apps(1);              // the installed list is read on a worker; Home shows the cached one meanwhile
#endif
#if defined(PIN_SHELL_HAS_CLOUD_LAZY) && defined(PIN_SHELL_HAS_CLOUD)
    if (pin_shell_work_io()) pin_shell_cloud_lazy(1);   // the cloud's look at the card's snapshots, on a worker too (WRQ1)
#endif
    if (ui_init(DASH_W, DASH_H) != 0)
        pin_panic("dashboard: ui_init failed (no GPU)");
    t_start = pin_time_us();
    live_setup(b);
    back_from_game();
    // "Keep games running in the background" (Settings > System, on by
    // default; James 2026-12-12: opt-out). The kernel's stay call (PIN_LAUNCH_F_STAY, OS 7) carries it:
    // on, the dashboard stays loaded behind the games it starts and a game
    // put away with Home plays on in its card; off, both are as in OS 6. Said
    // at every start (the kernel keeps it while we are gone); a kernel that
    // refuses even "off" has neither, and the setting is not offered.
    if (stay_set(ui_keep_games_running()) == 0) ui_stay_set = stay_set;
    sync_last_device();
    events_hook();
    pointer_setup();
#ifdef PIN_SHELL_HAS_WEB
    ui_web = &web_calls;                 // web_launch_aftermath runs once the web store is on (web_tick)
#endif

    int perf = 0;
    unsigned char report[8];
    while (!pin_quit_requested()) {
        pin_input_update();
        if (bg_tick_ev) {                // under a screensaver: poll only
            bg_tick_ev = 0;
            if (bg_slice()) continue;
        }
        read_kernel_keys();
        after_input();
        static int was_paused;
        if (was_paused && !pin_paused()) { pads_mask_held(); sync_last_device(); }
        was_paused = pin_paused();
        pin_shell_auto_games_idle(!was_paused);
        if (pin_paused()) {              // overlay open: keep presenting, take no input
            ui_input_t idle = { 0, 0, perf, 0, pad_last, pad_style };
            m_dx = m_dy = m_wheel = m_pan = 0;   // the overlay's mouse input
            m_down = m_held = 0;
            ui_frame((long)((pin_time_us() - t_start) / 1000), &idle);
            continue;
        }
        // No synthetic button presses: the trusted shell consumes a one-shot
        // authenticated debug command at a normal frame boundary. Direct app
        // launch may unload this shell; accepted/dispatched is not completion.
        if(debug_nav){
            struct pin_debug_nav_cmd d={.size=sizeof d};
            if(debug_nav->take(&d)==1){
                int r=ui_debug_navigate(d.target,d.id[0]?d.id:0);
                debug_nav->report(d.serial,r);
                m_dx=m_dy=m_wheel=m_pan=0;m_down=0;
                ui_input_t idle={0,0,perf,0,pad_last,pad_style};
                ui_frame((long)((pin_time_us()-t_start)/1000),&idle);
                continue;
            }
        }
        if (!ui_text_active() && pin_key_pressed(PIN_KEY_F3)) perf = !perf;
        make_report(report);
        ui_input_t in;
        memset(&in, 0, sizeof in);
        in.held = held_actions(report);  // ui.c ignores actions itself while a text field is active
        hints_sync();
        in.hid = report;
        in.show_perf = perf;
        in.perf_extra = 0;
        in.pad_last = pad_last;
        in.pad_style = pad_style;
        in.pad_swapped = pad_swap;
        in.mouse_dx = m_dx; in.mouse_dy = m_dy; in.mouse_wheel = m_wheel; in.mouse_pan = m_pan;
        in.mouse_down = m_down; in.mouse_held = m_held;
        struct pin_pointer_state ps;
        if (ptr_os && pin_pointer_get(&ps) == 0) {
            in.pointer_os = 1;
            in.pointer_x = ps.x; in.pointer_y = ps.y; in.pointer_visible = ps.visible != 0;
        }
        m_dx = m_dy = m_wheel = m_pan = 0;
        m_down = 0;
#ifdef PIN_SHELL_HAS_WEB
        web_tick();
#endif
        ui_frame((long)((pin_time_us() - t_start) / 1000), &in);
    }
    ui_suspend();                        // frees every pgl/GPU object
    return 0;
}
