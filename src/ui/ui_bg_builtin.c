// The dashboard's own default background (Settings > Theme > Picture,
// "builtin:night-city"): James's night city, 1920x1080 JPEG, embedded so it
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
#if defined(__wasm__)
__asm__(".section .rodata.ui_bg_builtin,\"\",@\n"
        ".p2align 4\n"
        ".globl ui_bg_builtin_jpg\n"
        ".type ui_bg_builtin_jpg,@object\n"
        "ui_bg_builtin_jpg:\n"
        ".incbin \"" UI_BG_PATH "\"\n"
        ".globl ui_bg_builtin_jpg_end\n"
        ".type ui_bg_builtin_jpg_end,@object\n"
        "ui_bg_builtin_jpg_end:\n"
        ".int8 0\n"
        ".size ui_bg_builtin_jpg_end, 1\n"
        ".size ui_bg_builtin_jpg, ui_bg_builtin_jpg_end-ui_bg_builtin_jpg\n");
#else
__asm__(UI_BG_SECTION
        ".balign 16\n"
        ".global ui_bg_builtin_jpg\n"
        "ui_bg_builtin_jpg:\n"
        ".incbin \"" UI_BG_PATH "\"\n"
        ".global ui_bg_builtin_jpg_end\n"
        "ui_bg_builtin_jpg_end:\n"
        ".text\n");
#endif
extern const unsigned char ui_bg_builtin_jpg[], ui_bg_builtin_jpg_end[];
const unsigned char *ui_bg_builtin(size_t *len) { *len = (size_t)(ui_bg_builtin_jpg_end - ui_bg_builtin_jpg); return ui_bg_builtin_jpg; }
