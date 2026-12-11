// Shared geometry for grouped scrolling lists. SPDX-License-Identifier: MIT
#ifndef UI_GROUP_HEADER_H
#define UI_GROUP_HEADER_H

// Keep a header below the navigation bar until its group leaves the viewport.
// The following group pushes it away rather than overlapping its wordmark.
static inline float ui_group_header_y(float natural, float end, float top, float height)
{
    float y = natural > top ? natural : top;
    return y < end - height ? y : end - height;
}

// Reserve a complete header above the focused child, including later rows.
static inline float ui_group_focus_top(float child_top, float header_height)
{
    return child_top - header_height;
}
#endif
