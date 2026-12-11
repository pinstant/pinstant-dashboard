// shell_v07.c - pin_shell.h DRAFT 0.7 calls (dashboard versions, remote
// tools) for the shell package until runtime/libpinshell implements them.
// All weak: libpinshell's own versions win as soon as they exist.
//
// The ABI has no system-drive root or remote-tools calls yet, so:
//   * versions: only the running one (DASH_VERSION, set in pin.json
//     defines; keep it equal to manifest.version), "Always use the latest";
//   * restart: exit; the boot flow (sysboot.c) starts the active version again;
//   * remote tools: reported off and not switchable from the package.
//
// SPDX-License-Identifier: GPL-2.0-or-later
#include <string.h>
#include <stdio.h>
#include <pinstant/pin.h>
#include "ui_shell_contract.h"

#ifndef DASH_VERSION
#define DASH_VERSION "?"
#endif
#define WEAK __attribute__((weak))

WEAK uint32_t pin_shell_versions_generation(void) { return 1; }
WEAK int pin_shell_versions_state(void) { return PIN_STORE_READY; }
WEAK int pin_shell_version_count(void) { return 1; }
WEAK int pin_shell_version_get(int i, struct pin_shell_version *o)
{
    if (i != 0 || !o) return -1;
    memset(o, 0, sizeof *o);
    snprintf(o->version, sizeof o->version, "%s", DASH_VERSION);
    o->installed = o->running = o->active = 1;
    return 0;
}
WEAK int pin_shell_version_follow_latest(void) { return 1; }
WEAK int pin_shell_version_set_follow_latest(int on) { return on ? 0 : -1; }
WEAK int pin_shell_version_pin(const char *version) { (void)version; return -1; }
WEAK int pin_shell_version_progress(void) { return -1; }
WEAK void pin_shell_restart_shell(void) { pin_exit(0); }

WEAK void pin_shell_remote(struct pin_remote_info *o)
{
    memset(o, 0, sizeof *o);
    o->port = 7800;
}
WEAK int pin_shell_remote_set_enabled(int on) { return on ? -1 : 0; }
WEAK int pin_shell_remote_pc(int i, struct pin_remote_pc *o) { (void)i; (void)o; return -1; }
WEAK int pin_shell_remote_revoke(const char *id) { (void)id; return -1; }
