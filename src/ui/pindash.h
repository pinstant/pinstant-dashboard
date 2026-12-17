// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// A layout owns presentation only. The library owns all catalogue objects,
// focus, navigation, input hints, suspend, cloud state and launch requests.
// Coordinates use the 1920 by 1080 TV canvas. Strings last for this frame.
enum pin_dash_section { DASH_HOME, DASH_GAMES, DASH_CARTS, DASH_APPS };
struct pin_dash_selection {
    enum pin_dash_section section;
    const char *title, *subtitle, *creator;
    int index, count;
};
struct pin_dash_layout {
    // A null callback keeps the standard multi-row browser. Supply one for
    // a single shelf. It draws the heading and hero text above the controls.
    void (*shelf)(const struct pin_dash_selection *);
    int columns;                      // 4 to 8
    float actions_y, cards_y;
};
int pin_dashboard_run(const struct pin_dash_layout *layout);
void pin_dashboard_set_layout(const struct pin_dash_layout *layout);
