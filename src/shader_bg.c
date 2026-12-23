/* Shader wallpaper: the installed shader package, run by the host through pgl
 * (pgl/pgl_shader.h), drawn from a pgl texture. No GPU driver in the cart.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <pinstant/pin.h>
#include <pinstant/pin_shell.h>
#include <pinstant/pin_audio_viz.h>
#include <pgl/pgl_shader.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "shader/idle_motion.h"
#include "shader_bg.h"

#define ASSETS "pinstant/games/org.pinstant.engine.shader/assets"

static struct { struct pgl_shader *s; uint64_t last; unsigned frames; } bg;

static void drop(void)
{
    pgl_shader_destroy(bg.s);
    memset(&bg, 0, sizeof bg);
}

int shader_bg_frame(const char *id, unsigned texture, float *u, float *v, ui_shader_size_t *sz)
{
    if (!id) { drop(); return 0; }
    if (!bg.s) {
        if (!pgl_shader_available()) return -1;
        char path[128];
        size_t n = 0;
        snprintf(path, sizeof path, "pinstant/games/%s/shader/shader.pshd", id);
        void *bytes = pin_shell_file_read(PIN_ROOT_CARD, path, &n);
        if (!bytes) { pin_log("wallpaper: no shader bundle for %s", id); return -1; }
        bg.s = pgl_shader_create(bytes, n, PIN_ROOT_CARD, ASSETS);
        free(bytes);
        if (!bg.s) { pin_log("wallpaper: setup failed for %s", id); return -1; }
        pin_log("wallpaper: %s running", id);
    }
    uint64_t now = pin_time_us();
    struct pgl_shader_input in = {.dt = bg.last ? (double)(now - bg.last) * 1e-6 : 1.0 / 60};
    bg.last = now;
    int64_t us = 0;
    pin_utc(&us);
    time_t seconds = (time_t)(us / 1000000);
    struct tm utc = {0};
    gmtime_r(&seconds, &utc);
    in.date[0] = (float)(utc.tm_year + 1900); in.date[1] = (float)utc.tm_mon;
    in.date[2] = (float)utc.tm_mday; in.date[3] = (float)(us % 86400000000LL) * 1e-6f;
    static struct pin_audio_viz a;
    if (pgl_shader_uses_audio(bg.s)) {
        memset(&a, 0, sizeof a);
        a.size = sizeof a;
        int idle = pin_audio_viz_read(&a) || (a.media_state != PIN_MEDIA_PLAYING &&
                   (a.flags & (PIN_AUDIO_VIZ_SILENT | PIN_AUDIO_VIZ_STALE)));
        if (idle) se_idle_motion(a.fft, a.wave, now);
        in.audio = 1; in.fft = a.fft; in.wave = a.wave;
        in.channel_time = idle ? -1 : (double)a.position_ms * 1e-3; in.sample_rate = (float)a.rate;
    }
    if (sz) {
        in.budget_ms = sz->budget_ms;
        in.max_w = sz->max_w; in.max_h = sz->max_h; in.start_w = sz->start_w;
    }
    if (pgl_shader_frame(bg.s, texture, &in, u, v)) { pin_log("wallpaper: frame failed"); return -1; }
    uint32_t w = 0, h = 0;
    int dyn = pgl_shader_size(bg.s, &w, &h);
    if (sz) { sz->w = w; sz->h = h; sz->dyn = dyn; }
    if (++bg.frames == 1) pin_log("wallpaper: first frame %ux%u%s (%.2f x %.2f of the texture)", (unsigned)w, (unsigned)h,
                                  dyn ? ", dynamic" : "", *u, *v);
    return 0;
}
