/* Pinstant platform settings, optional PPS1 side table. SPDX-License-Identifier: MIT
 *
 * Settings that only make sense on one platform (the Pi's overclock and
 * clock governor, pinvirt's window scale, a handheld's fan curve...) are
 * declared by the HOST, not hard-coded in the shell. The host enumerates
 * self-describing descriptors; a shell (the dashboard) renders them
 * generically under a section named by the host ("Raspberry Pi 400").
 * Carts stay platform-neutral: a dashboard built once runs on every host and
 * shows whatever that host offers (docs/platform-settings.md).
 *
 *   const struct pin_platform_settings_api *ps = pin_platform_settings_get(pin_boot_info());
 *   if (ps) { struct pin_pset_info in = { sizeof in }; ps->info(&in); ... }
 *
 * An OS without the table returns NULL from get_abi: show no section.
 *
 * Reading (info, count, describe, option, get, stat_count, stat, generation)
 * is open to every program. Changing (set, apply) needs the "system"
 * permission (PIN_PERM_SYSTEM; only shells get it through their grant,
 * docs/CARTS.md 1.5): others get PIN_E_ACCES.
 *
 * Every struct is size in/out (put sizeof in .size; the host fills at most
 * that much and writes back what it filled), strings are fixed, NUL-terminated
 * UTF-8 arrays (no pointers cross the table, so ILP32 slices work as is).
 * Append-only: later minors add fields at the end and functions after
 * `stat`; check abi_minor/size before using them.
 * Same file as the kernel's src/kernel/pin_platform_settings.h and the
 * dashboard's src/ui/pin_platform_settings.h. */
#ifndef PIN_PLATFORM_SETTINGS_H
#define PIN_PLATFORM_SETTINGS_H
#include <stdint.h>
#include <stddef.h>

#define PIN_PLATFORM_SETTINGS_ABI 0x31535050u   /* "PPS1": pin_boot.get_abi(PIN_PLATFORM_SETTINGS_ABI, sizeof(struct pin_platform_settings_api)) */
#define PIN_PSET_ABI_MINOR 0

/* Setting types */
#define PIN_PSET_BOOL   1u   /* value 0/1: a toggle */
#define PIN_PSET_INT    2u   /* value in [min, max], a multiple of step from min; unit after the number */
#define PIN_PSET_ENUM   3u   /* value is one of option_count options (option()); show their labels */
#define PIN_PSET_ACTION 4u   /* a button: set(id, 1) runs it (e.g. "Restart now"); value unused */

/* Setting flags */
#define PIN_PSET_F_REBOOT   (1u << 0)  /* takes effect after a restart */
#define PIN_PSET_F_CONFIRM  (1u << 1)  /* dangerous: ask the player first, showing `warning` */
#define PIN_PSET_F_READONLY (1u << 2)  /* shown, cannot be changed (locked by the host) */
#define PIN_PSET_F_LIVE     (1u << 3)  /* takes effect at once */
#define PIN_PSET_F_HIDDEN   (1u << 4)  /* not relevant now (depends on another setting's value): don't show */
#define PIN_PSET_F_PENDING  (1u << 5)  /* the saved value is not what runs yet (restart to apply) */
#define PIN_PSET_F_ADVANCED (1u << 6)  /* show behind an "advanced" disclosure if the shell has one */

#define PIN_PSET_ID_LEN    48
#define PIN_PSET_LABEL_LEN 48
#define PIN_PSET_TEXT_LEN  192

struct pin_pset_info {                 /* 512 bytes */
    uint32_t size;                     /* in: sizeof; out: bytes filled */
    uint32_t flags;                    /* 0 */
    char     title[48];                /* section title: the platform's name, "Raspberry Pi 400" */
    char     subtitle[96];             /* one line under it: "Clocks, cooling and overclocking" */
    char     note[PIN_PSET_TEXT_LEN];  /* small print at the end of the section ("" = none) */
    char     platform[32];             /* stable platform id: "pi4", "pinvirt", "ps101" */
    uint8_t  _reserved[136];
};

struct pin_pset_desc {                 /* 640 bytes */
    uint32_t size;                     /* in: sizeof; out: bytes filled */
    uint32_t type;                     /* PIN_PSET_BOOL ... */
    uint32_t flags;                    /* PIN_PSET_F_* (may change between calls) */
    uint32_t option_count;             /* ENUM: options, at most PIN_PSET_MAX_OPTIONS */
    int32_t  value;                    /* the saved value now */
    int32_t  def;                      /* the default */
    int32_t  min, max, step;           /* INT */
    int32_t  _pad;
    char     id[PIN_PSET_ID_LEN];      /* stable, "<platform>.<name>": "pi.governor" ([a-z0-9._-]) */
    char     label[PIN_PSET_LABEL_LEN];/* "Clock governor" */
    char     group[PIN_PSET_LABEL_LEN];/* sub-heading the setting sits under, in order: "Overclock" */
    char     unit[16];                 /* INT/ENUM: "MHz", "\xC2\xB0""C", ""; ACTION: the button's text ("Restart now") */
    char     description[PIN_PSET_TEXT_LEN];  /* a line under the label; may describe the current value */
    char     warning[PIN_PSET_TEXT_LEN];      /* CONFIRM: what the player is asked to accept */
    uint8_t  _reserved[56];
};
#define PIN_PSET_MAX_OPTIONS 32
struct pin_pset_option {               /* 64 bytes */
    int32_t  value;                    /* what get/set use */
    uint32_t flags;                    /* 0 */
    char     label[56];                /* "Protection", "2000 MHz" */
};

/* Live readings the host wants shown (clocks, temperature, what a governor
 * is doing, notices like "Those limits didn't start"). Read-only text. */
#define PIN_PSET_TONE_NORMAL  0u
#define PIN_PSET_TONE_GOOD    1u
#define PIN_PSET_TONE_WARNING 2u
#define PIN_PSET_TONE_ERROR   3u
#define PIN_PSET_STAT_F_HEADLINE (1u << 0)  /* the section's summary line (at most one) */
#define PIN_PSET_STAT_F_NOTICE   (1u << 1)  /* an alert row, shown above the readings */
struct pin_pset_stat {                 /* 448 bytes */
    uint32_t size;                     /* in: sizeof; out: bytes filled */
    uint32_t tone;                     /* PIN_PSET_TONE_* */
    uint32_t flags;                    /* PIN_PSET_STAT_F_* */
    uint32_t _pad;
    int64_t  raw;                      /* the number behind value, in raw_unit (INT64_MIN = none) */
    char     id[PIN_PSET_ID_LEN];      /* "pi.cpu_mhz" */
    char     label[PIN_PSET_LABEL_LEN];/* "CPU clock" */
    char     group[PIN_PSET_LABEL_LEN];/* "Right now" */
    char     value[64];                /* "1800 MHz" */
    char     detail[PIN_PSET_TEXT_LEN];/* "Governor asks for 1800 \xC2\xB7 range 1200-1800" */
    char     raw_unit[16];             /* "MHz", "mC", "%" */
    uint8_t  _reserved[8];
};

/* apply(): what the changes so far need */
#define PIN_PSET_APPLY_REBOOT (1u << 0)

struct pin_platform_settings_api {
    uint32_t abi_major;                /* PIN_PLATFORM_SETTINGS_ABI */
    uint32_t abi_minor;                /* PIN_PSET_ABI_MINOR of the host */
    uint32_t size;                     /* sizeof this table as the host knows it */
    uint32_t reserved;
    int (*info)(struct pin_pset_info *out);
    /* Settings, in display order. describe/option return PIN_E_NOENT past the end. */
    int (*count)(void);
    int (*describe)(uint32_t index, struct pin_pset_desc *out);
    int (*option)(uint32_t index, uint32_t n, struct pin_pset_option *out);
    /* By id. get: 0 and *value, PIN_E_NOENT. set: 0 = saved (and live if
     * PIN_PSET_F_LIVE), PIN_E_INVAL (out of range / not an option),
     * PIN_E_ACCES (no "system" permission, or READONLY), PIN_E_NOENT. */
    int (*get)(const char *id, int32_t *value);
    int (*set)(const char *id, int32_t value);
    /* Optional commit point for hosts that stage: writes anything pending.
     * Returns 0 and *needs = PIN_PSET_APPLY_* (what the saved choice needs
     * now), or PIN_E_ACCES. Hosts that save on set just report *needs. */
    int (*apply)(uint32_t *needs);
    /* Changes (not necessarily up) whenever a value, a descriptor (flags,
     * labels) or the set of settings changes, by anyone: re-describe then.
     * Stats change all the time and don't move it: poll them (~2 Hz). */
    uint32_t (*generation)(void);
    int (*stat_count)(void);
    int (*stat)(uint32_t index, struct pin_pset_stat *out);
};

_Static_assert(sizeof(struct pin_pset_info) == 512, "pin_pset_info");
_Static_assert(sizeof(struct pin_pset_desc) == 640, "pin_pset_desc");
_Static_assert(sizeof(struct pin_pset_option) == 64, "pin_pset_option");
_Static_assert(sizeof(struct pin_pset_stat) == 448, "pin_pset_stat");
#endif /* PIN_PLATFORM_SETTINGS_H */

/* The helper needs struct pin_boot (pin_abi.h): it appears once pin_abi.h has
 * been included before this header (it may be included again after it). */
#if defined(PIN_BOOT_MAGIC) && !defined(PIN_PLATFORM_SETTINGS_GET)
#define PIN_PLATFORM_SETTINGS_GET
/* The table, or NULL (no such table on this host). */
static inline const struct pin_platform_settings_api *pin_platform_settings_get(const struct pin_boot *boot)
{
    if (!boot || boot->magic != PIN_BOOT_MAGIC || !boot->get_abi) return NULL;
    const struct pin_platform_settings_api *t = (const struct pin_platform_settings_api *)(const void *)
        boot->get_abi(PIN_PLATFORM_SETTINGS_ABI, (uint32_t)sizeof(struct pin_platform_settings_api));
    return t && t->abi_major == PIN_PLATFORM_SETTINGS_ABI && t->size >= sizeof *t ? t : NULL;
}
#endif
