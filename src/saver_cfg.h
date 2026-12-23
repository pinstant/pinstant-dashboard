/* saver_cfg.h - where the screensaver settings live: the file the OS reads.
 *
 * The kernel's idle timer and rotation read the system drive's
 * /system/config/screensaver.json (platforms/pi400 scrsave.c, SCRSAVE_CFG). A
 * dashboard started from the system drive has that folder as its save root, so
 * its own "screensaver.json" was the same file. Started as a shell cart (v55 on)
 * its save root is the card's pinstant/saves/<id>/, so Settings read and wrote
 * a second file the OS never looked at: the OS kept timeout_min 30 while
 * Settings showed the default, 5 minutes. One source of truth: the system
 * drive's file (PIN_ROOT_SYSTEM "config/screensaver.json"); the save root only
 * where there is no system drive (a host without one: the same file the OS would use).
 * A copy left in the cart's save folder is ignored: the OS never used it.
 *
 * Pure: the file access is passed in, so test/saver_cfg_test.c runs it on the host.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DASH_SAVER_CFG_H
#define DASH_SAVER_CFG_H
#include <stddef.h>
#include <string.h>
#include <stdlib.h>

#define SAVER_CFG_SYS  "config/screensaver.json"   /* under PIN_ROOT_SYSTEM: the OS's file */
#define SAVER_CFG_SAVE "screensaver.json"          /* under the save root (no system drive) */

struct saver_cfg_io {
    int   (*sys_present)(void);                                  /* 1: the system drive is there */
    void *(*sys_read)(const char *path, size_t *len);            /* malloc'd, NUL-terminated, or NULL */
    int   (*sys_write)(const char *path, const void *data, size_t len);   /* 0 or < 0 */
    int   (*save_read)(const char *name, char *buf, int cap);    /* bytes, or < 0 */
    int   (*save_write)(const char *name, const char *buf, int len);      /* 0 or < 0 */
};

/* The settings the OS uses, into buf (NUL-terminated): bytes, 0 when there is no file
 * (the OS then uses its defaults), < 0 when nothing can be read. */
static int saver_cfg_read(const struct saver_cfg_io *io, char *buf, int cap)
{
    if (cap < 1) return -1;
    buf[0] = 0;
    if (io->sys_present && io->sys_present()) {
        size_t n = 0;
        char *d = io->sys_read ? io->sys_read(SAVER_CFG_SYS, &n) : NULL;
        if (!d) return 0;
        if (n >= (size_t)cap) n = (size_t)cap - 1;
        memcpy(buf, d, n); buf[n] = 0;
        free(d);
        return (int)n;
    }
    int n = io->save_read ? io->save_read(SAVER_CFG_SAVE, buf, cap - 1) : -1;
    if (n < 0) return -1;
    buf[n < cap ? n : cap - 1] = 0;
    return n;
}

/* Write them where the OS reads them: 0 or < 0. */
static int saver_cfg_write(const struct saver_cfg_io *io, const char *buf, int len)
{
    if (io->sys_present && io->sys_present())
        return io->sys_write && io->sys_write(SAVER_CFG_SYS, buf, (size_t)len) == 0 ? 0 : -1;
    return io->save_write && io->save_write(SAVER_CFG_SAVE, buf, len) >= 0 ? 0 : -1;
}
#endif
