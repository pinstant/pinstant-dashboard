/* pin_renderer_check.h - the packaged dashboard's "is there a renderer?" gate.
 *
 * The dashboard draws with pgl, which draws through the host's PIN_PGL_ABI
 * table. A host with no such table (OS 7.4.0 and older: no PGL, no PCT4)
 * starts this dashboard, draws nothing and never says so. So the dashboard's
 * own startup asks for the table first and exits with a negative code when it
 * is not there: the OS counts that as a crash, and after three of them
 * loader_shell_session returns -7 ("shell crashed 3 times"), which sysboot_run
 * turns into recovery with the previous version offered (on trial:
 * sysupdate_mark_failed and the version before it; not on trial: the recovery
 * screen). Neither path waits on the 2-second limit.
 *
 * The decision lives here and not in src/ui/ui.c or src/ui/ui_gfx.c: those are
 * shared with the kernel's built-in recovery dashboard (platforms/pi400/src/
 * kernel/dash.c calls ui_init directly), which must keep drawing on a host
 * with no renderer.
 *
 *   pin_renderer_ok(pin_boot_info())              -> 1 when the host serves a
 *       PIN_PGL_ABI table as big as pgl itself asks for
 *   pin_renderer_opened(pgl's renderer name)      -> 0 when pgl never opened a
 *       renderer (pgl answers "pgl (no renderer)" when it did not)
 *   PIN_RENDERER_EXIT                             -> the exit code both use
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PIN_RENDERER_CHECK_H
#define PIN_RENDERER_CHECK_H
#include <string.h>
#include <pinstant/pin_abi.h>
#include <pinstant/pin_pgl.h>

#ifndef PIN_PGL_RENDERER_NONE
#define PIN_PGL_RENDERER_NONE "pgl (no renderer)"   /* pgl_client.c pglc_renderer() */
#endif

/* The exit code for "this host cannot draw": negative, so the OS treats it as
 * a crash and not as a clean quit (which is only forgiven under 2 s, five
 * times in a row). Not LOADER_HUNG (-10), which the loader reads as a hang. */
#define PIN_RENDERER_EXIT (-7)

/* 1 = the host serves a PIN_PGL_ABI table this dashboard can use: the same
 * abi_major and size pgl asks for (runtime/pgl/pgl_client.c api()), with the
 * entries the dashboard needs. 0 = no boot block, no table, a table for
 * another ABI, a table too small, or a table with no open(). */
static inline int pin_renderer_ok(const struct pin_boot *b)
{
    if (!b || !b->get_abi) return 0;
    const struct pin_pgl_api *t =
        (const struct pin_pgl_api *)b->get_abi(PIN_PGL_ABI, sizeof(struct pin_pgl_api));
    return t && t->abi_major == PIN_PGL_ABI && t->size >= sizeof(struct pin_pgl_api) && t->open;
}

/* 0 = pgl did not open a renderer: the name it reports is NULL, empty or pgl's
 * own "no renderer" answer (pglc_renderer, which glGetString(GL_RENDERER)
 * returns). */
static inline int pin_renderer_opened(const char *renderer)
{
    return renderer && renderer[0] && strcmp(renderer, PIN_PGL_RENDERER_NONE);
}

#endif /* PIN_RENDERER_CHECK_H */