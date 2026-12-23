/* Dashboard host services. Bind before ui_init and keep callbacks alive.
 * This is a source interface for shells, not a privilege grant to games.
 * SPDX-License-Identifier: MIT */
#ifndef PIN_DASH_SERVICES_H
#define PIN_DASH_SERVICES_H
#include <stdint.h>
enum {
    PIN_DASH_BROWSE = 1u << 0,
    PIN_DASH_INSTALL = 1u << 1,
    PIN_DASH_INBOX = 1u << 2,
    PIN_DASH_VERSIONS = 1u << 3,
    PIN_DASH_PAIRING = 1u << 4,
    PIN_DASH_NETWORK = 1u << 5,
    PIN_DASH_AUTO_UPDATE = 1u << 6,
    PIN_DASH_ACCOUNT = 1u << 7,
    PIN_DASH_UI_SOUND = 1u << 8,
    PIN_DASH_FULL = (1u << 9) - 1
};
struct pin_dash_services {
    uint32_t size, capabilities;
    uint32_t default_scale, uploads_per_frame;
    const char *delivery;                   /* update method shown in Settings */
    const char *(*status)(void);
    const char *(*progress)(void);          /* NULL when idle */
    void (*poll_updates)(void);             /* host validates and commits */
    int (*install)(const char *id);
    int (*update)(const char *id);
    /* Optional account-free provider. start=0 queries support, 1 installs
       the exact catalogue offer. Return zero on support / acceptance. */
    int (*offer)(int store, const char *id, int version, int start);
};
#endif
