// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdio.h>
#include "pindash.h"
#include "ui_gfx.h"
#include "ui_tokens.h"

static void heading(const struct pin_dash_selection *s)
{
    static const char *sections[] = {"Your games", "Games", "Carts", "Apps"};
    const float x = 96;
    char meta[180], page[48];
    snprintf(meta, sizeof meta, "%s%s%s", s->subtitle, *s->creator ? "   /   " : "", s->creator);
    snprintf(page, sizeof page, "%d / %d", s->index + 1, s->count);
    ugfx_text_fit(UI_FONT_BODY_LG, x, 209, 0xffffbdd7, meta, 840);
    ugfx_text_fit(UI_FONT_DISPLAY, x - 3, 265, TK_WHITE, s->title, 930);
    ugfx_text(UI_FONT_TITLE_3, x, 554, TK_WHITE, sections[s->section]);
    ugfx_text(UI_FONT_BODY_BOLD, 1920 - x - ugfx_text_w(UI_FONT_BODY_BOLD, page), 562, TK_INK_MUTED, page);
}

const struct pin_dash_layout minimal_layout = {
    .shelf = heading, .columns = 4, .actions_y = 410, .cards_y = 636
};
#ifndef UI_STUB_DATA
int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    return pin_dashboard_run(&minimal_layout);
}
#endif
