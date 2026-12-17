// ui_textbox.h - a box of long text (a store description, a licence, an
// engine's notes) that keeps to its rect and scrolls. Included by ui.c after
// its widgets, beside ui_list.h.
//
// What it does:
//   - word-wrapped text; a newline starts a new line, an empty line leaves a
//     gap between paragraphs.
//   - all of it fits: plain text, not a focus stop at all (utbox() returns
//     the height it used, so what follows sits under it).
//   - more than fits: clipped to the rect, with a slim scrollbar and a fade
//     at the edge that hides more text. The box is then one focus item that
//     the D-pad passes over like any other ("A: Read" in the hints). A (OK,
//     a click) makes it active: Up/Down scroll a line, LT/RT (PgUp/PgDn) a
//     page, the right stick smoothly; B (Esc) leaves, nothing else does -
//     the edges do not let the focus out. The active box has a ring of its
//     own.
//   - the mouse wheel over a box scrolls it without moving the focus or
//     activating it (the air-mouse rules: hover never takes the focus).
// The owner keeps a utbox_t per box (static); it starts at the top again
// when the text or the width changes.
// SPDX-License-Identifier: GPL-2.0-or-later

#define UTB_REG       8
#define UTB_STICK_PXS 900.0f             // right stick, all the way: pixels a second

typedef struct utbox {
    int id;                              // its focus item, this frame
    float x, y, w, h;                    // its rect, this frame
    float scroll, scroll_t;              // drawn / target offset (px)
    float content_h, line;
    int n;                               // wrapped lines
    uint32_t sig;
    long seen;                           // frame_no it was last drawn
} utbox_t;

static utbox_t *utb_reg[UTB_REG];        // boxes drawn lately (for the keys and the wheel)
static int utb_active;                   // the focus id of the active box (0: none)
static int utb_test_drawn;               // boxes drawn with more than fits, last frame (tests)

static uint32_t utb_hash(const char *s)
{
    uint32_t h = 2166136261u;
    for (; s && *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}
static utbox_t *utb_get(int id)          // a box drawn last frame (or this one) with that focus id
{
    if (!id) return 0;
    for (int i = 0; i < UTB_REG; i++)
        if (utb_reg[i] && utb_reg[i]->id == id && utb_reg[i]->seen >= frame_no - 1) return utb_reg[i];
    return 0;
}
static void utb_add(utbox_t *B)
{
    int free_i = -1;
    for (int i = 0; i < UTB_REG; i++) {
        if (utb_reg[i] == B) return;
        if (free_i < 0 && (!utb_reg[i] || utb_reg[i]->seen < frame_no - 1)) free_i = i;
    }
    if (free_i >= 0) utb_reg[free_i] = B;
}
static float utb_max(const utbox_t *B) { return B->content_h > B->h ? B->content_h - B->h : 0; }
static void utb_by(utbox_t *B, float d) { B->scroll_t = clampf(B->scroll_t + d, 0, utb_max(B)); }

// The keys, from handle_input_ before the usual navigation: 1 = taken.
// `held` is what is held now (the right stick is a held bit).
static int utb_keys(unsigned pressed, unsigned held, int dir)
{
    utbox_t *B = utb_active ? utb_get(utb_active) : 0;
    if (!B || focus != utb_active) { utb_active = 0; return 0; }
    if (held & (UIK_SCROLL_UP | UIK_SCROLL_DOWN))
        utb_by(B, (held & UIK_SCROLL_DOWN ? 1 : -1) * UTB_STICK_PXS * dt);
    if (pressed & UIK_BACK) { utb_active = 0; return 1; }
    if (dir == UIK_UP || dir == UIK_DOWN) utb_by(B, (dir == UIK_DOWN ? 1 : -1) * B->line);
    if ((pressed & (UIK_PAGE_UP | UIK_PAGE_DOWN)) && (pressed & (UIK_PAGE_UP | UIK_PAGE_DOWN)) != (UIK_PAGE_UP | UIK_PAGE_DOWN))
        utb_by(B, (pressed & UIK_PAGE_DOWN ? 1 : -1) * fmaxf(B->line, B->h - B->line));
    // everything else stays in the box too (Left/Right, OK); the tabs (bumpers, Tab) still work
    return !(pressed & (UIK_TAB | UIK_TAB_PREV | UIK_TAB_NEXT));
}
// The wheel over a box (the pointer awake): 1 = it scrolled that box.
static int utb_wheel(int hover_id, int steps)
{
    utbox_t *B = utb_get(hover_id);
    if (!B || !steps) return 0;
    utb_by(B, -steps * B->line * 2);
    return 1;
}

// Draw text in (x, y, w, h). Returns the height used: h when it scrolls,
// else the text's own height. bg: the colour behind it (the fades).
static float utbox(utbox_t *B, int id, float x, float y, float w, float h, int font, ucol c, ucol bg, const char *text)
{
    if (!text) text = "";
    float tw = w - 24;                   // room for the scrollbar
    uint32_t sig = utb_hash(text) ^ (uint32_t)(int)tw * 2654435761u ^ (uint32_t)font;
    if (sig != B->sig) {
        B->sig = sig;
        B->scroll = B->scroll_t = 0;
        B->n = ugfx_text_lines(font, text, tw, 100000);
    }
    B->line = ugfx_line(font);
    B->content_h = B->n * B->line;
    if (B->content_h <= h + 0.5f) {      // it fits: just text
        ugfx_text_wrap(font, x, y, c, text, tw, B->n);
        if (utb_active == id) utb_active = 0;
        B->id = 0;
        return B->content_h;
    }
    B->id = id; B->x = x; B->y = y; B->w = w; B->h = h;
    B->seen = frame_no;
    utb_add(B);
    utb_test_drawn++;
    int on = utb_active == id;
    int f = item(id, x - 14, y - 10, w + 28, h + 20, TK_RADIUS_LG);
    if (f == 2) utb_active = id;                         // A / a click: read it
    if (utb_active == id && focus != id) utb_active = 0;
    on = utb_active == id;
    B->scroll_t = clampf(B->scroll_t, 0, utb_max(B));
    B->scroll = approach(B->scroll, B->scroll_t, 18);
    if (on)                                              // active: a ring of its own, in the accent
        ugfx_rrect_line(x - 14, y - 10, w + 28, h + 20, TK_RADIUS_LG, 3, TK_RASPBERRY_LIGHT);
    clip_push((int)x, (int)y, (int)ceilf(w), (int)ceilf(h));
    ugfx_text_wrap(font, x, y - B->scroll, c, text, tw, B->n);
    ucol fb = bg;
    float fh = fminf(56, h / 3);
    if (B->scroll > 1) ugfx_rect_grad(x, y, tw, fh, fb, CLEAR(fb));
    if (B->scroll < utb_max(B) - 1) ugfx_rect_grad(x, y + h - fh, tw, fh, CLEAR(fb), fb);
    clip_pop();
    // the scrollbar
    float th = fmaxf(36, h * h / B->content_h), ty = y + (h - th) * (B->scroll / utb_max(B));
    ugfx_rrect(x + w - 6, y, 4, h, 2, ucol_a(TK_SLATE, 0.5f));
    ugfx_rrect(x + w - 7, ty, 6, th, 3, on || f ? INK : MUTED);
    return h;
}
int ui_test_textbox(int what)            // host tours: 0 boxes that scroll, 1 the active one's id, 2 its scroll (px)
{
    utbox_t *B = utb_get(focus);
    for (int i = 0; !B && i < UTB_REG; i++) if (utb_reg[i] && utb_reg[i]->id && utb_reg[i]->seen >= frame_no - 1) B = utb_reg[i];
    return what == 0 ? utb_test_drawn : what == 1 ? utb_active : B ? (int)(B->scroll_t + 0.5f) : -1;
}
