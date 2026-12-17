// The dashboard's own default background (Settings > Theme > Picture,
// "builtin:night-city"): the project owner's night city, 1920x1080 JPEG, embedded so it
// is there before any picture has been uploaded.
#include <stddef.h>
#ifndef UI_BG_PATH
#define UI_BG_PATH "bg-night-city.jpg"   // resolved via the project include path for src/ui
#endif
#ifdef _WIN32
#define UI_BG_SECTION ".section .rdata,\"dr\"\n"   /* (the Windows host preview) */
#else
#define UI_BG_SECTION ".section .rodata\n"
#endif
__asm__(UI_BG_SECTION
        ".balign 16\n"
        ".global ui_bg_builtin_jpg\n"
        "ui_bg_builtin_jpg:\n"
        ".incbin \"" UI_BG_PATH "\"\n"
        ".global ui_bg_builtin_jpg_end\n"
        "ui_bg_builtin_jpg_end:\n"
        ".text\n");
extern const unsigned char ui_bg_builtin_jpg[], ui_bg_builtin_jpg_end[];
const unsigned char *ui_bg_builtin(size_t *len) { *len = (size_t)(ui_bg_builtin_jpg_end - ui_bg_builtin_jpg); return ui_bg_builtin_jpg; }
