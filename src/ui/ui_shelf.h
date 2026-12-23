// SPDX-License-Identifier: GPL-2.0-or-later
// Single-row library browser. All IDs and actions are shared with the full
// dashboard so keyboard, pad, pointer, Duo and modal focus work the same way.
static const struct pin_dash_layout *dash_layout;
void pin_dashboard_set_layout(const struct pin_dash_layout *layout)
{
    dash_layout = layout;
}

static int shelf_item_id(enum pin_dash_section section, int i)
{
    if (section == DASH_APPS) return i < 32 ? 4200 + i : 300000000 + i;
    return section == DASH_HOME ? ID_SHELF(i) : ID_GAME(i);
}

static int draw_library_shelf(void)
{
    if (!dash_layout || !dash_layout->shelf) return 0;
    enum pin_dash_section section;
    switch (screen) {
        case SCR_HOME: section = DASH_HOME; break;
        case SCR_GAMES: section = DASH_GAMES; break;
        case SCR_SYSTEMS: section = DASH_CARTS; break;
        case SCR_APPS:
#ifdef PIN_SHELL_HAS_DASHBOARDS
            // Use the shared Apps grid when there is a second section to browse.
            if (has_service(PIN_DASH_VERSIONS) && pin_shell_dashboard_count() > 0) return 0;
#endif
            section = DASH_APPS; break;
        default: return 0;
    }
    static char selected[4][65];
    int app = section == DASH_APPS;
    int size = app ? napps : ngames;
    struct pin_app_info *base = app ? apps : games;
    int order[size > 0 ? size : 1], n = 0, pos = 0;
    for (int i = 0; i < size; i++) {
        if (app && (is_saver(&apps[i]) || app_hidden(apps[i].id))) continue;
        if (!app && section != DASH_HOME && (section == DASH_CARTS) != !!emulated(&games[i])) continue;
        if (!strcmp(selected[section], base[i].id)) pos = n;
        order[n++] = i;
    }
    if (!n) return 0;   // use the standard empty states, including drive setup
    for (int j = 0; j < n; j++) if (focus == shelf_item_id(section, order[j])) pos = j;
    int idx = order[pos];
    struct pin_app_info *a = &base[idx];
    snprintf(selected[section], 65, "%s", a->id);
    char key[80];
    snprintf(key, sizeof key, "i%s", a->id);
    bg_hero(bg_place(), key, 0);
    const struct pin_dash_selection view = {
        section, a->title, app ? "App" : a->format[0] ? a->format_name : "Native",
        a->creator_name, pos, n
    };
    dash_layout->shelf(&view);
    const char *action = app ? "Open" : susp_of(a->id) ? "Resume" : cloud_of(a->id) ? "Continue" : "Play";
    float y = dash_layout->actions_y;
    int play = button(10, SX, y, action, UI_ICON_PLAY, BTN_PRIMARY) == 2;
    if (key_info && (focus == 10 || focus == 12 || focus == 15)) push_page(app ? PG_ITEM : PG_GAME, a->id);
    if (!app) {
        float x = SX + btn_w(action, UI_ICON_PLAY, 0) + TK_SPACE_2;
        x = duo_button(idx, 15, x, y);
        if (button(12, x, y, "Details", UI_ICON_INFO, BTN_GLASS) == 2) push_page(PG_GAME, a->id);
    }
    int cols = dash_layout->columns;
    if (cols < 4 || cols > 8) cols = 4;
    int first = pos / cols * cols;
    float gap = TK_SPACE_3, w = (W - 2*SX - gap*(cols-1)) / cols;
    y = dash_layout->cards_y;
    for (int k = 0; k < n; k++) {
        int i = order[k], id = shelf_item_id(section, i);
        float x = SX + (k - first) * (w + gap);
        // Off-page items participate in directional navigation, never in drawing.
        if (k < first || k >= first + cols) {
            card_item(id, x, y, w, 0, 0);
            continue;
        }
        struct pin_app_info *g = &base[i];
        int f = card_open(id, x, y, w, g->id, g->title, 0, 0, g->format, g->format_name);
        card_info(x, y + w * 9 / 16, w, g->title, "", NULL, 0, NULL, NULL);
        card_close();
        if (f && key_info) push_page(app ? PG_ITEM : PG_GAME, g->id);
        else if (f == 2) { idx = i; play = 1; }
    }
    if (play) {
        if (app) launch_app(apps[idx].id, apps[idx].title);
        else play_shelf_game(idx);
    }
    return 1;
}
