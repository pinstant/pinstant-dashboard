// ui_list.h - the dashboard's list: many rows of one layout in a scrolling
// panel, for the places that used to stack row buttons down a page (Storage,
// the licence page's parts, ...). Included by ui.c after its widgets.
//
//   art/icon   Title                               [badge]   value  >
//              secondary line
//
// What it does:
//   - virtualised: the owner's get() runs, and a row is laid out and drawn,
//     only for the rows in the viewport plus a margin of ULIST_MARGIN rows
//     (and the focused row's neighbours, for the navigation). The cost of a
//     frame does not depend on count. Row art is the owner's business inside
//     get(): it is only asked for rows on screen, so a cache there is lazy.
//   - the outline is one spatial focus target. Confirm enters the rows,
//     Back returns to the outline. Arrows beyond the first or last row
//     and horizontal directions return to spatial navigation. PgUp/PgDn,
//     Home/End and held-direction acceleration stay local.
//   - section headers (owner's header(i): a section starts at row i), the
//     current one stays at the top of the viewport while its rows scroll.
//   - a scrollbar when there is more than a viewport.
//   - loading (count < 0), error (error text set) and empty states.
// Sorting and filtering belong to the owner: it keeps an order array, maps
// the row index through it in get(), and changes `version` when the rows or
// their order change (the list then counts the headers again and goes back
// to the top). Nothing here reads the card or the network.
//
// ulist() returns the row chosen with OK (a click), else -1; *alt is the row
// the extra-action key (pad X, keyboard R) was pressed on, else -1.
// SPDX-License-Identifier: GPL-2.0-or-later

#define ULIST_ID_MIN  0x100000           // list rows have focus ids from here up (a list every 0x40000)
#define ULIST_MARGIN  2
#define ULIST_MAX_HDR 48
#define ULIST_HDR_H   52.0f
#define ULIST_WM_W    200.0f             // the wordmark box (ulist_row_t.wordmark)
#define ULIST_PAD     10.0f              // above the first and under the last row: room for the focus ring

typedef struct {
    const char *title, *sub, *value;     // sub and value may be 0
    ucol tcol, vcol;                     // 0: INK / MUTED
    int icon;                            // a system icon (-1: none), or
    ucol icol;
    const utex *art;                     // a picture, drawn square and rounded
    const tce_t *wordmark;               // or a system's wordmark, fitted in a wide box at the left (ULIST_WM_W),
    const char *wm_text;                 // with this text in the box when there is no wordmark (0: an empty box)
    const char *badge;                   // a small pill before the value (0: none)
    ucol bcol;
    int chevron;                         // ">" at the right: OK opens something
} ulist_row_t;

typedef struct ulist {
    // the owner sets these
    int id0;                             // row i is focus item id0 + i
    int count;                           // rows; < 0: still loading
    float row_h;                         // 0: 80
    void (*get)(struct ulist *L, int i, ulist_row_t *r);
    const char *(*header)(struct ulist *L, int i);       // may be 0
    const char *empty_title, *empty_text, *error;
    int empty_icon;
    uint32_t version;
    void *ctx;
    // state
    uint32_t seen_version;
    int inited, hdr[ULIST_MAX_HDR], nhdr;
    float scroll, scroll_t;
    int cur, had_focus, streak, last_dir;
    long last_dir_ms;
    int stat_rows, stat_get;             // rows laid out / get() calls in the last frame (tests)
} ulist_t;

static ulist_t *ulist_active;
static int ulist_seen;
static int ulist_down_target;  // crossed into a bottom list this frame

static int key_home, key_end;            // Home / End pressed this frame (ui_frame)

static int ulist_hdr_before(const ulist_t *L, int i)     // sections that start at or before row i
{
    int n = 0;
    while (n < L->nhdr && L->hdr[n] <= i) n++;
    return n;
}
static float ulist_row_y(const ulist_t *L, int i, float rh) { return ULIST_PAD + i * rh + ulist_hdr_before(L, i) * ULIST_HDR_H; }
static int ulist_row_at(const ulist_t *L, float y, float rh)   // the row whose band holds y (clamped)
{
    int lo = 0, hi = L->count - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (ulist_row_y(L, mid, rh) - (ulist_hdr_before(L, mid) > ulist_hdr_before(L, mid - 1) ? ULIST_HDR_H : 0) <= y) lo = mid;
        else hi = mid - 1;
    }
    return lo < 0 ? 0 : lo;
}
static int ulist_focused(const ulist_t *L) { return focus >= L->id0 && focus < L->id0 + (L->count > 0 ? L->count : 0); }
static void ulist_reset(ulist_t *L) { L->version++; }

static void ulist_one(ulist_t *L, int i, float x, float y, float w, float h, float rh, int *chosen)
{
    float ry = y + ulist_row_y(L, i, rh) - L->scroll;
    int vis = ry + rh > y && ry < y + h;
    L->stat_rows++;
    if (vis && L->header && ulist_hdr_before(L, i) > (i ? ulist_hdr_before(L, i - 1) : 0)) {
        const char *ht = L->header(L, i);
        if (ht) ugfx_text(UI_FONT_META_BOLD, x + 28, vc(UI_FONT_META_BOLD, ry - ULIST_HDR_H + 8, ULIST_HDR_H - 8), MUTED, ht);
    }
    int active = ulist_active == L;
    int foc = active && focus == L->id0 + i;
    int f = active ? focusable(L->id0 + i, x + 12, ry + 3, w - 24 - 14, rh - 6, TK_RADIUS_MD, 1) : 0;
    if (vis) {
        ulist_row_t r;
        memset(&r, 0, sizeof r);
        r.icon = -1;
        L->get(L, i, &r);
        L->stat_get++;
        if (foc) ugfx_surface(x + 12, ry + 3, w - 24 - 14, rh - 6, TK_RADIUS_MD, USURF_LIT, 0);
        else ugfx_rect(x + 28, ry + rh - 1, w - 56 - 14, 1, TK_SLATE);
        float tx = x + 28, right = x + w - 28 - 14;
        if (r.wordmark || r.wm_text) {
            float bh = rh - 28;
            if (r.wordmark) {
                float lw = ULIST_WM_W, lh = lw / r.wordmark->aspect;
                if (lh > bh) { lh = bh; lw = lh * r.wordmark->aspect; }
                system_wordmark(r.wordmark, tx, ry + (rh - lh) / 2, lw, lh);
            } else ugfx_text_fit(UI_FONT_META_BOLD, tx, vc(UI_FONT_META_BOLD, ry, rh), MUTED, r.wm_text, ULIST_WM_W);
            tx += ULIST_WM_W + TK_SPACE_4;
        } else if (r.art) {
            float s = rh - 20;
            ugfx_image(r.art, tx, ry + 10, s, s, TK_WHITE);
            tx += s + TK_SPACE_3;
        } else if (r.icon >= 0) {
            ugfx_icon(r.icon, tx, ry + (rh - 28) / 2, 28, r.icol ? r.icol : MUTED);
            tx += 28 + TK_SPACE_3;
        }
        if (r.chevron) { ugfx_icon(UI_ICON_CHEVRON, right - 24, ry + (rh - 24) / 2, 24, MUTED); right -= 24 + 8; }
        if (r.value && r.value[0]) {
            ugfx_tnum(1);
            right -= text_r(UI_FONT_ROW, right, vc(UI_FONT_ROW, ry, rh), r.vcol ? r.vcol : MUTED, r.value) + TK_SPACE_3;
            ugfx_tnum(0);
        }
        if (r.badge && r.badge[0]) {
            float bw = ugfx_text_w(UI_FONT_META_BOLD, r.badge) + 24;
            ucol bc = r.bcol ? r.bcol : MUTED;
            ugfx_rrect_line(right - bw, ry + (rh - 32) / 2, bw, 32, 16, 2, bc);
            ugfx_text(UI_FONT_META_BOLD, right - bw + 12, vc(UI_FONT_META_BOLD, ry, rh), bc, r.badge);
            right -= bw + TK_SPACE_3;
        }
        float mw = right - tx;
        if (r.sub && r.sub[0]) {
            float th = ugfx_line(UI_FONT_ROW) + ugfx_line(UI_FONT_META), ty = ry + (rh - th) / 2;
            ugfx_text_fit(UI_FONT_ROW, tx, ty, r.tcol ? r.tcol : INK, r.title ? r.title : "", mw);
            ugfx_text_fit(UI_FONT_META, tx, ty + ugfx_line(UI_FONT_ROW), MUTED, r.sub, mw);
        } else ugfx_text_fit(UI_FONT_ROW, tx, vc(UI_FONT_ROW, ry, rh), r.tcol ? r.tcol : INK, r.title ? r.title : "", mw);
    }
    if (active) fx_end();
    if (f == 2) *chosen = i;
}

static int ulist(ulist_t *L, float x, float y, float w, float h, unsigned pressed, int *alt)
{
    float rh = L->row_h > 0 ? L->row_h : 80;
    int chosen = -1;
    if (alt) *alt = -1;
    L->stat_rows = L->stat_get = 0;
    ugfx_surface(x, y, w, h, TK_RADIUS_LG, USURF_PANEL, TK_CARBON);
    if (L->error && L->error[0]) {
        ugfx_icon(UI_ICON_ALERT, x + w / 2 - 24, y + h / 2 - 60, 48, TK_WARNING);
        text_c(UI_FONT_ROW, x + w / 2, y + h / 2 + 4, INK, "This list can\xE2\x80\x99t be shown");
        text_c(UI_FONT_META, x + w / 2, y + h / 2 + 40, MUTED, L->error);
        return -1;
    }
    if (L->count < 0) {
        spinner(x + w / 2, y + h / 2 - 20, 36, MUTED);
        text_c(UI_FONT_META, x + w / 2, y + h / 2 + 24, MUTED, "Loading\xE2\x80\xA6");
        return -1;
    }
    if (L->count == 0) {
        ugfx_icon(L->empty_icon > 0 ? L->empty_icon : UI_ICON_INFO, x + w / 2 - 24, y + h / 2 - 60, 48, MUTED);
        text_c(UI_FONT_ROW, x + w / 2, y + h / 2 + 4, INK, L->empty_title ? L->empty_title : "Nothing here");
        if (L->empty_text) text_c(UI_FONT_META, x + w / 2, y + h / 2 + 40, MUTED, L->empty_text);
        return -1;
    }
    if (!L->inited || L->seen_version != L->version) {       // rows or order changed: count the sections, back to the top
        int was = L->inited && ulist_focused(L);
        L->nhdr = 0;
        for (int i = 0; L->header && i < L->count && L->nhdr < ULIST_MAX_HDR; i++) if (L->header(L, i)) L->hdr[L->nhdr++] = i;
        L->inited = 1;
        L->seen_version = L->version;
        L->scroll = L->scroll_t = 0;
        L->cur = 0;
        L->streak = 0;
        if (was || (focus >= L->id0 && focus < L->id0 + 0x40000)) focus = L->id0;
    }
    float total = L->count * rh + L->nhdr * ULIST_HDR_H + 2 * ULIST_PAD, max = fmaxf(0, total - h);
    int page = (int)(h / rh) - 1, infocus = ulist_focused(L);
    if (page < 1) page = 1;
    if (infocus) L->cur = focus - L->id0;
    if (L->cur >= L->count) L->cur = L->count - 1;
    int entered = infocus && ulist_down_target == focus && (pressed & UIK_DOWN);
    if (entered) {
        // Crossing from above lands at the top even after a previous visit.
        // Confirm on the outline still resumes the remembered row.
        focus = L->id0;
        L->cur = 0;
        L->scroll = L->scroll_t = 0;
    }
    if (infocus && (entered || act == focus) && ulist_active != L) {
        ulist_active = L;
        act = 0;                         // the same press cannot choose a row
        L->streak = L->last_dir = 0;
    }
    if (!infocus && ulist_active == L) ulist_active = 0;
    int active = ulist_active == L;
    if (active) ulist_seen = 1;
    else {
        focusable(L->id0 + L->cur, x, y, w, h, TK_RADIUS_LG, 1);
        fx_end();
    }
    if (active) {
        int cur = L->cur, to = cur;
        if (L->had_focus && !entered) {
            int dir = (pressed & UIK_DOWN) ? 1 : (pressed & UIK_UP) ? -1 : 0;
            if (dir && dir == L->last_dir && now_ms - L->last_dir_ms < 200) L->streak++;
            else if (dir) L->streak = 0;
            if (dir) { L->last_dir = dir; L->last_dir_ms = now_ms; }
            if (dir) {
                int extra = L->streak > 36 ? 7 : L->streak > 20 ? 3 : L->streak > 8 ? 1 : 0;
                to = cur + dir * (1 + extra);
            }
            if (pressed & UIK_PAGE_DOWN) to = L->cur + page;
            if (pressed & UIK_PAGE_UP) to = L->cur - page;
        }
        if (key_home) to = 0;
        if (key_end) to = L->count - 1;
        if (to < 0) to = 0;
        if (to > L->count - 1) to = L->count - 1;
        if (to != cur) { focus = L->id0 + to; cur = to; }
        L->cur = cur;
        if (!scroll_hold) {              // keep the focused row in view (under the pinned header)
            float top = ulist_row_y(L, cur, rh), pin = L->nhdr ? ULIST_HDR_H : 0;
            if (top - pin - ULIST_PAD < L->scroll_t) L->scroll_t = top - pin - ULIST_PAD;
            if (top + rh + ULIST_PAD > L->scroll_t + h) L->scroll_t = top + rh + ULIST_PAD - h;
            if (cur == 0) L->scroll_t = 0;
        }
        if (alt && (pressed & UIK_ALT)) *alt = cur;
    }
    L->had_focus = active;
    L->scroll_t = fminf(fmaxf(L->scroll_t, 0), max);
    // a long jump does not scroll through everything in between: at most two viewports of travel
    if (L->scroll < L->scroll_t - 2 * h) L->scroll = L->scroll_t - 2 * h;
    if (L->scroll > L->scroll_t + 2 * h) L->scroll = L->scroll_t + 2 * h;
    L->scroll = reduce_motion ? L->scroll_t : approach(L->scroll, L->scroll_t, 14);

    clip_push((int)x - 96, (int)y + 2, (int)w + 192, (int)h - 4);   // (only up and down: the ring's glow may pass the sides)
    int a = ulist_row_at(L, L->scroll, rh) - ULIST_MARGIN, b = ulist_row_at(L, L->scroll + h, rh) + ULIST_MARGIN;
    if (a < 0) a = 0;
    if (b > L->count - 1) b = L->count - 1;
    for (int i = a; i <= b; i++) ulist_one(L, i, x, y, w, h, rh, &chosen);
    if (active)                          // the focused row and its neighbours are always items (a jump, the navigation)
        for (int i = L->cur - ULIST_MARGIN; i <= L->cur + ULIST_MARGIN; i++)
            if (i >= 0 && i < L->count && (i < a || i > b)) ulist_one(L, i, x, y, w, h, rh, &chosen);
    if (L->nhdr && L->header) {          // the section of the top row stays in sight
        int top = ulist_row_at(L, L->scroll + ULIST_HDR_H, rh), s = ulist_hdr_before(L, top) - 1;
        if (s >= 0 && L->scroll > ulist_row_y(L, L->hdr[s], rh) - ULIST_HDR_H + 1) {
            float hy = y;
            if (s + 1 < L->nhdr) {       // the next section's header pushes it out
                float ny = y + ulist_row_y(L, L->hdr[s + 1], rh) - ULIST_HDR_H - L->scroll;
                if (ny < y + ULIST_HDR_H) hy = ny - ULIST_HDR_H;
            }
            const char *ht = L->header(L, L->hdr[s]);
            ugfx_rect(x + 12, hy + 2, w - 24 - 14, ULIST_HDR_H - 2, TK_CARBON);
            ugfx_rect_grad(x + 12, hy + ULIST_HDR_H, w - 24 - 14, 10, TK_CARBON, CLEAR(TK_CARBON));
            if (ht) ugfx_text(UI_FONT_META_BOLD, x + 28, vc(UI_FONT_META_BOLD, hy + ULIST_PAD + 8, ULIST_HDR_H - 8), INK, ht);
        }
    }
    clip_pop();
    if (max > 0) {
        float th = h - 32, kh = fmaxf(40, th * h / total);
        ugfx_rrect(x + w - 8, y + 16, 4, th, 2, TK_SLATE);
        ugfx_rrect(x + w - 8, y + 16 + (th - kh) * (L->scroll / max), 4, kh, 2, infocus ? INK : MUTED);
    }
    return chosen;
}
