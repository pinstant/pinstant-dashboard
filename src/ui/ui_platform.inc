// ui_platform.inc - Settings > <the platform> (PPS1, pin_platform_settings.h),
// included by ui.c just before draw_settings(): it uses ui.c's widgets.
//
// Nothing here knows the platform. The host describes its own settings
// (the Pi's overclock and clock governor, pinvirt's window scale...) and its
// live readings; this draws them: toggles, choices, buttons, read-outs,
// grouped as the host groups them, under the host's own title. Changes go
// straight back to the host (set), which saves them where it keeps them.
// No table (an older OS, a host without settings): the section says so.

#ifndef PIN_E_ACCES
#define PIN_E_ACCES (-6)                // pin_abi.h (the kernel's embedded build has no pin_abi.h here)
#endif
static const struct pin_platform_settings_api *pps;
#define PPS_MAX 48
#define PPS_STATS 24
static struct {
    uint32_t gen;
    int loaded, n;
    struct pin_pset_info info;
    struct pin_pset_desc d[PPS_MAX];
    int nopt[PPS_MAX];
    int32_t optv[PPS_MAX][PIN_PSET_MAX_OPTIONS];
    char optl[PPS_MAX][PIN_PSET_MAX_OPTIONS][40];
    int ns;
    struct pin_pset_stat s[PPS_STATS];
    long stat_ms;
} pc;
static struct { char id[PIN_PSET_ID_LEN]; int32_t value; char label[PIN_PSET_LABEL_LEN]; char warning[PIN_PSET_TEXT_LEN]; } pps_ask;   // DLG_PSET

void ui_pset_bind(const struct pin_platform_settings_api *api)
{
    if (!api || api->abi_major != PIN_PLATFORM_SETTINGS_ABI || api->size < sizeof *api || !api->info || !api->count ||
        !api->describe || !api->option || !api->set || !api->generation || !api->stat_count || !api->stat) return;
    pps = api;
    pc.loaded = 0;
}

static void pps_load(void)
{
    if (!pps) return;
    uint32_t g = pps->generation();
    if (!pc.loaded || g != pc.gen) {
        pc.gen = g; pc.loaded = 1;
        memset(&pc.info, 0, sizeof pc.info);
        pc.info.size = sizeof pc.info;
        if (pps->info(&pc.info) != 0) pc.info.title[0] = 0;
        int n = pps->count();
        pc.n = 0;
        for (int i = 0; i < n && pc.n < PPS_MAX; i++) {
            struct pin_pset_desc *d = &pc.d[pc.n];
            memset(d, 0, sizeof *d);
            d->size = sizeof *d;
            if (pps->describe((uint32_t)i, d) != 0) continue;
            d->id[sizeof d->id - 1] = d->label[sizeof d->label - 1] = d->group[sizeof d->group - 1] = 0;
            d->unit[sizeof d->unit - 1] = d->description[sizeof d->description - 1] = d->warning[sizeof d->warning - 1] = 0;
            int k = 0;
            if (d->type == PIN_PSET_ENUM)
                for (uint32_t o = 0; o < d->option_count && k < PIN_PSET_MAX_OPTIONS; o++) {
                    struct pin_pset_option op;
                    memset(&op, 0, sizeof op);
                    if (pps->option((uint32_t)i, o, &op) != 0) continue;
                    op.label[sizeof op.label - 1] = 0;
                    pc.optv[pc.n][k] = op.value;
                    snprintf(pc.optl[pc.n][k], sizeof pc.optl[0][0], "%s", op.label);
                    k++;
                }
            else if (d->type == PIN_PSET_INT && d->step > 0)
                for (int32_t v = d->min; v <= d->max && k < PIN_PSET_MAX_OPTIONS; v += d->step) {
                    pc.optv[pc.n][k] = v;
                    snprintf(pc.optl[pc.n][k], sizeof pc.optl[0][0], d->unit[0] ? "%d %s" : "%d", (int)v, d->unit);
                    k++;
                }
            pc.nopt[pc.n] = k;
            pc.n++;
        }
        pc.stat_ms = -100000;
    }
    if (now_ms - pc.stat_ms >= 500) {      // the readings: twice a second
        pc.stat_ms = now_ms;
        int n = pps->stat_count();
        pc.ns = 0;
        for (int i = 0; i < n && pc.ns < PPS_STATS; i++) {
            struct pin_pset_stat *s = &pc.s[pc.ns];
            memset(s, 0, sizeof *s);
            s->size = sizeof *s;
            if (pps->stat((uint32_t)i, s) != 0) continue;
            s->label[sizeof s->label - 1] = s->group[sizeof s->group - 1] = s->value[sizeof s->value - 1] = s->detail[sizeof s->detail - 1] = 0;
            pc.ns++;
        }
    }
}

// The Settings list's name for this section: the host's ("Raspberry Pi 400").
static const char *ui_pset_title(void)
{
    if (pps && !pc.loaded) pps_load();
    return pps && pc.info.title[0] ? pc.info.title : "Platform";
}

static ucol pps_tone(uint32_t t) { return t == PIN_PSET_TONE_GOOD ? TK_SUCCESS : t == PIN_PSET_TONE_WARNING ? TK_WARNING : t == PIN_PSET_TONE_ERROR ? TK_ERROR : MUTED; }

static void pps_set(const struct pin_pset_desc *d, int32_t v)
{
    int r = pps->set(d->id, v);
    if (r == 0) { snd(PIN_SHELL_SOUND_SELECT); pc.loaded = 0; }
    else toast(TO_WARN, UI_ICON_ALERT, r == PIN_E_ACCES ? "This setting can\xE2\x80\x99t be changed here" : "That didn\xE2\x80\x99t work", d->label);
}
// A change the player picked: straight in, or asked first (CONFIRM).
static void pps_change(const struct pin_pset_desc *d, int32_t v, const char *what)
{
    if (d->flags & PIN_PSET_F_CONFIRM) {
        snprintf(pps_ask.id, sizeof pps_ask.id, "%s", d->id);
        pps_ask.value = v;
        snprintf(pps_ask.label, sizeof pps_ask.label, "%s", what);
        snprintf(pps_ask.warning, sizeof pps_ask.warning, "%s", d->warning[0] ? d->warning : d->description);
        open_dlg(DLG_PSET);
        return;
    }
    pps_set(d, v);
}
// DLG_PSET: the player said yes.
static void pps_confirmed(void)
{
    for (int i = 0; i < pc.n; i++) if (!strcmp(pc.d[i].id, pps_ask.id)) { pps_set(&pc.d[i], pps_ask.value); return; }
}

static float pps_group(float px, float y, const char *g, const char **last)
{
    if (g[0] && (!*last || strcmp(g, *last))) {
        y += *last ? 24 : 0;
        ugfx_text(UI_FONT_SHELF, px, y, INK, g);
        y += 48;
    }
    *last = g;
    return y;
}

static void platform_section(float px, float y, float pw, float rg)
{
    if (!pps) {
        summary(px, y, pw, UI_ICON_SETTINGS, MUTED, "Platform", "This console\xE2\x80\x99s system has no settings of its own to show");
        return;
    }
    pps_load();
    char a[96];
    // the headline: the host's summary line, else its title
    int head = -1;
    for (int i = 0; i < pc.ns; i++) if (pc.s[i].flags & PIN_PSET_STAT_F_HEADLINE) { head = i; break; }
    if (head >= 0) y = summary(px, y, pw, UI_ICON_THERMO, pps_tone(pc.s[head].tone), pc.s[head].value[0] ? pc.s[head].value : pc.info.title, pc.s[head].detail) + rg;
    else y = summary(px, y, pw, UI_ICON_SETTINGS, TK_SUCCESS, pc.info.title[0] ? pc.info.title : "Platform", pc.info.subtitle) + rg;

    // notices ("Restart to apply", "Those limits didn't start")
    for (int i = 0; i < pc.ns; i++) {
        const struct pin_pset_stat *s = &pc.s[i];
        if (!(s->flags & PIN_PSET_STAT_F_NOTICE)) continue;
        int ic = s->tone == PIN_PSET_TONE_ERROR ? UI_ICON_ALERT : s->tone == PIN_PSET_TONE_GOOD ? UI_ICON_CHECK : UI_ICON_CLOCK;
        row(0, px, y, pw, 88, ic, pps_tone(s->tone), s->label, INK, s->detail, s->value[0] ? s->value : 0);
        y += 88 + rg;
    }
    // actions that are showing go first: they are what the saved choice needs now
    for (int i = 0; i < pc.n; i++) {
        const struct pin_pset_desc *d = &pc.d[i];
        if (d->type != PIN_PSET_ACTION || (d->flags & PIN_PSET_F_HIDDEN)) continue;
        int f = row(1700 + i, px, y, pw, 88, UI_ICON_REFRESH, (d->flags & PIN_PSET_F_CONFIRM) ? TK_WARNING : TK_SUCCESS, d->label, INK, d->description,
                    d->unit[0] ? d->unit : "Go");
        if (f == 2 && !(d->flags & PIN_PSET_F_READONLY)) pps_change(d, 1, d->label);
        y += 88 + rg;
    }

    // the readings, as the host groups them
    const char *last = 0;
    for (int i = 0; i < pc.ns; i++) {
        const struct pin_pset_stat *s = &pc.s[i];
        if (s->flags & (PIN_PSET_STAT_F_HEADLINE | PIN_PSET_STAT_F_NOTICE)) continue;
        y = pps_group(px, y, s->group, &last);
        float h = s->detail[0] ? 88 : 72;
        row(0, px, y, pw, h, -1, 0, s->label, s->tone ? pps_tone(s->tone) : INK, s->detail, s->value);
        y += h + rg;
    }
    // the settings
    for (int i = 0; i < pc.n; i++) {
        const struct pin_pset_desc *d = &pc.d[i];
        if ((d->flags & PIN_PSET_F_HIDDEN) || d->type == PIN_PSET_ACTION) continue;
        y = pps_group(px, y, d->group, &last);
        int id = (d->flags & PIN_PSET_F_READONLY) ? 0 : 1700 + i;
        if (d->type == PIN_PSET_BOOL) {
            int on = d->value != 0;
            if (id) { if (toggle_row(id, px, y, pw, 88, d->label, d->description, &on)) pps_change(d, on, d->label); }
            else row(0, px, y, pw, 88, -1, 0, d->label, INK, d->description, on ? "On" : "Off");
        } else if (pc.nopt[i] > 0) {
            int cur = -1;
            for (int k = 0; k < pc.nopt[i]; k++) if (pc.optv[i][k] == d->value) cur = k;
            const char *nm[PIN_PSET_MAX_OPTIONS];
            for (int k = 0; k < pc.nopt[i]; k++) nm[k] = pc.optl[i][k];
            if (cur < 0) {                      // a value the list doesn't have: show it as it is
                snprintf(a, sizeof a, d->unit[0] ? "%d %s" : "%d", (int)d->value, d->unit);
                row(id, px, y, pw, 88, -1, 0, d->label, INK, d->description, a);
            } else if (!id) row(0, px, y, pw, 88, -1, 0, d->label, INK, d->description, nm[cur]);
            else {
                int was = cur;
                if (choice_row_ex(id, px, y, pw, 88, d->label, d->description, nm, pc.nopt[i], &cur, 1) && cur != was) {
                    snprintf(a, sizeof a, "%s: %s", d->label, nm[cur]);
                    pps_change(d, pc.optv[i][cur], a);
                }
            }
        } else {
            snprintf(a, sizeof a, d->unit[0] ? "%d %s" : "%d", (int)d->value, d->unit);
            row(0, px, y, pw, 88, -1, 0, d->label, INK, d->description, a);
        }
        y += 88 + rg;
    }
    if (pc.info.note[0]) ugfx_text_wrap(UI_FONT_META, px, y + 12, MUTED, pc.info.note, pw, 3);
}
