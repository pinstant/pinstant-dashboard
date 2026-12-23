// saver_cfg_test.c - host test of src/saver_cfg.h: Settings reads and writes the
// screensaver settings the OS uses (the system drive's config/screensaver.json),
// not a copy in the shell cart's save folder; without a system drive, the save root.
//   cc -I../src saver_cfg_test.c -o saver_cfg_test && ./saver_cfg_test
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "saver_cfg.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// The two files: the system drive's (what the kernel reads) and the cart's save folder.
static char sys_file[256], save_file[256];
static int have_sys_drive, have_sys_file, have_save_file;
static int sys_present(void) { return have_sys_drive; }
static void *sys_read(const char *path, size_t *len)
{
    if (strcmp(path, "config/screensaver.json") || !have_sys_file) return NULL;
    char *d = malloc(strlen(sys_file) + 1); strcpy(d, sys_file); *len = strlen(sys_file); return d;
}
static int sys_write(const char *path, const void *d, size_t len)
{
    if (strcmp(path, "config/screensaver.json")) return -1;
    memcpy(sys_file, d, len); sys_file[len] = 0; have_sys_file = 1; return 0;
}
static int save_read(const char *name, char *buf, int cap)
{
    if (strcmp(name, "screensaver.json") || !have_save_file) return -1;
    int n = (int)strlen(save_file); if (n > cap) n = cap; memcpy(buf, save_file, n); return n;
}
static int save_write(const char *name, const char *buf, int len)
{
    if (strcmp(name, "screensaver.json")) return -1;
    memcpy(save_file, buf, len); save_file[len] = 0; have_save_file = 1; return 0;
}
static const struct saver_cfg_io io = { sys_present, sys_read, sys_write, save_read, save_write };

int main(void)
{
    char b[256];
    // The Pi as reported: the OS holds 30 minutes, the cart's save folder a stale 5.
    have_sys_drive = have_sys_file = have_save_file = 1;
    strcpy(sys_file, "{\"timeout_min\":30,\"rotation\":[]}\n");
    strcpy(save_file, "{\"timeout_min\":5}\n");
    CHECK(saver_cfg_read(&io, b, sizeof b) > 0 && strstr(b, "\"timeout_min\":30"), "shows the OS's 30 minutes: %s", b);
    CHECK(saver_cfg_write(&io, "{\"timeout_min\":10}\n", 18) == 0, "write");
    CHECK(strstr(sys_file, "\"timeout_min\":10") != NULL, "the OS's file changes: %s", sys_file);
    CHECK(!strcmp(save_file, "{\"timeout_min\":5}\n"), "the stale copy is left alone: %s", save_file);
    CHECK(saver_cfg_read(&io, b, sizeof b) > 0 && strstr(b, "10"), "reads back 10: %s", b);
    // A system drive without the file: no settings (the OS's default), not the stale copy.
    have_sys_file = 0;
    CHECK(saver_cfg_read(&io, b, sizeof b) == 0 && !b[0], "no file: empty, so the defaults (%s)", b);
    // No system drive: the save root is all there is.
    have_sys_drive = 0;
    CHECK(saver_cfg_read(&io, b, sizeof b) > 0 && strstr(b, "\"timeout_min\":5"), "no system drive: save root: %s", b);
    CHECK(saver_cfg_write(&io, "{\"timeout_min\":2}\n", 17) == 0 && strstr(save_file, ":2"), "writes the save root");
    // A long file is cut, still NUL-terminated.
    have_sys_drive = have_sys_file = 1;
    memset(sys_file, 'x', 200); sys_file[200] = 0;
    char small[16];
    CHECK(saver_cfg_read(&io, small, sizeof small) == 15 && small[15] == 0, "cut to the buffer");
    printf(fails ? "saver_cfg: %d failure(s)\n" : "saver_cfg: all passed\n", fails);
    return fails != 0;
}
