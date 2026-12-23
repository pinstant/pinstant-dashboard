// pgl_host_stubs.c - the dashboard host preview's answers to what pgl's
// front-end (pgl.c) asks of pgl_client.c and libpin in a cart. Here the
// back-end is pgl_soft.c, linked directly, so there is no PIN_PGL_ABI host
// to ask: these return fixed values. Not synced from the SDK
// (tools/sync_pgl_host.py leaves it alone).
// GPL-2.0-or-later (this project).
#include "pgl_client.h"

const char *pglc_vendor(void) { return "Pinstant (host preview)"; }
const char *pglc_renderer(void) { return "pgl soft rasteriser"; }

// libpin: the host's screen mode. 0x0 = unknown, pgl_init_display then
// picks 1920x1080.
void pin_screen_size(int *w, int *h) { if (w) *w = 0; if (h) *h = 0; }
