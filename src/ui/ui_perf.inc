// ui_perf.inc - Settings > Performance (kernel docs/performance.md), included
// by ui.c just before draw_settings(): it uses ui.c's widgets.
//
// The settings go to system/config/perf.json (the kernel reads it: the
// governor takes the ranges at once; new ceilings are tried once on the next
// restart and kept only if the console comes up healthy). The live readout
// comes from ui_perf_status (the kernel's pin_sys_info perf fields).

int (*ui_perf_status)(ui_perf_t *o);
void (*ui_sys_restart)(void);

enum { PFP_STOCK, PFP_MILD, PFP_HIGH, PFP_CUSTOM, PFP_N };
static const char *const perf_preset_key[PFP_N] = { "stock", "mild", "high", "custom" };
static const char *const perf_preset_name[PFP_N] = { "Stock", "Mild", "High", "Custom" };
static const int perf_preset_arm[3] = { 1800, 2000, 2100 }, perf_preset_v3d[3] = { 500, 600, 700 }, perf_preset_ov[3] = { 0, 6, 6 };
// The hard limits (the kernel enforces them again): never force_turbo, over_voltage <= 6.
static const int perf_arm_vals[] = { 1800, 1850, 1900, 1950, 2000, 2050, 2100, 2147 };
static const int perf_v3d_vals[] = { 500, 550, 600, 650, 700, 750 };
static const int perf_backoff_vals[] = { 65, 70, 75, 80 };
static const int perf_armmin_vals[] = { 600, 800, 1000, 1200, 1500, 1800 };
static const int perf_armmax_vals[] = { 0, 1200, 1500, 1800, 2000, 2100 };      // 0 = up to the ceiling
static const int perf_v3dmin_vals[] = { 250, 300, 400, 500 };
static const int perf_v3dmax_vals[] = { 0, 400, 500, 600, 700 };
#define PFP_NV(a) ((int)(sizeof a / sizeof a[0]))

static struct {
    int preset, arm, v3d, ov;        // custom ceilings (used when preset is Custom)
    int mode;                        // 0 off, 1 protection (default), 2 optimal
    int back_off, arm_min, arm_max, v3d_min, v3d_max;
    int loaded;
} pset = { PFP_STOCK, 1800, 500, 0, 1, 75, 1200, 0, 400, 0, 0 };

static int pset_json_str(const char *js, const char *key, char *out, int cap)
{
    char k[32];
    snprintf(k, sizeof k, "\"%s\"", key);
    const char *c = strstr(js, k);
    c = c ? strchr(c + strlen(k), ':') : 0;
    c = c ? strchr(c, '"') : 0;
    if (!c) return -1;
    int n = 0;
    for (c++; c[n] && c[n] != '"' && n < cap - 1; n++) out[n] = c[n];
    out[n] = 0;
    return n;
}
static int pset_index(const int *v, int n, int x)
{
    for (int i = 0; i < n; i++) if (v[i] == x) return i;
    return -1;
}
static void perf_load(void)
{
    char js[512], s[24];
    int n = ui_store_read ? pf_store_read("perf.json", js, (int)sizeof js - 1) : -1;
    pset.loaded = 1;
    if (n <= 0) return;
    js[n] = 0;
    if (pset_json_str(js, "preset", s, sizeof s) > 0) for (int i = 0; i < PFP_N; i++) if (!strcmp(s, perf_preset_key[i])) pset.preset = i;
    if (pset_json_str(js, "governor", s, sizeof s) > 0) pset.mode = !strcmp(s, "off") ? 0 : !strcmp(s, "optimal") ? 2 : 1;
    pset.arm = pref_int(js, "arm_freq", pset.arm);
    pset.v3d = pref_int(js, "v3d_freq", pset.v3d);
    pset.ov = pref_int(js, "over_voltage", pset.ov);
    pset.back_off = pref_int(js, "back_off_c", pset.back_off);
    pset.arm_min = pref_int(js, "arm_min", pset.arm_min);
    pset.arm_max = pref_int(js, "arm_max", pset.arm_max);
    pset.v3d_min = pref_int(js, "v3d_min", pset.v3d_min);
    pset.v3d_max = pref_int(js, "v3d_max", pset.v3d_max);
    if (pset.ov < 0) pset.ov = 0;
    if (pset.ov > 6) pset.ov = 6;
}
static void perf_save(void)
{
    if (!ui_store_write) return;
    int c = pset.preset == PFP_CUSTOM;
    int arm = c ? pset.arm : perf_preset_arm[pset.preset < 3 ? pset.preset : 0];
    int v3d = c ? pset.v3d : perf_preset_v3d[pset.preset < 3 ? pset.preset : 0];
    int ov = c ? pset.ov : perf_preset_ov[pset.preset < 3 ? pset.preset : 0];
    static const char *const modes[3] = { "off", "protection", "optimal" };
    char js[384];
    int n = snprintf(js, sizeof js,
                     "{\"preset\": \"%s\", \"arm_freq\": %d, \"v3d_freq\": %d, \"over_voltage\": %d,\n"
                     " \"governor\": \"%s\", \"back_off_c\": %d, \"arm_min\": %d, \"arm_max\": %d, \"v3d_min\": %d, \"v3d_max\": %d}\n",
                     perf_preset_key[pset.preset], arm, v3d, ov, modes[pset.mode], pset.back_off, pset.arm_min, pset.arm_max, pset.v3d_min, pset.v3d_max);
    ui_store_write("perf.json", js, n);
}

// "Throttled now", "Under-voltage since boot" ... from get_throttled.
static void perf_thr_text(unsigned t, char *o, int n, ucol *c)
{
    *c = TK_SUCCESS;
    if (t & 1) { snprintf(o, n, "Under-voltage now: check the power supply"); *c = TK_ERROR; }
    else if (t & 4) { snprintf(o, n, "The firmware is throttling now"); *c = TK_ERROR; }
    else if (t & 8) { snprintf(o, n, "At the firmware\xE2\x80\x99s soft temperature limit"); *c = TK_WARNING; }
    else if (t & 2) { snprintf(o, n, "Clock capped by the firmware"); *c = TK_WARNING; }
    else if (t & 0x10000) { snprintf(o, n, "None now \xC2\xB7 under-voltage earlier since start-up"); *c = TK_WARNING; }
    else if (t & 0xE0000) { snprintf(o, n, "None now \xC2\xB7 throttled earlier since start-up"); *c = TK_WARNING; }
    else snprintf(o, n, "None");
}

static void perf_section(float px, float y, float pw, float rg)
{
    if (!pset.loaded) perf_load();
    ui_perf_t st;
    memset(&st, 0, sizeof st);
    int have = ui_perf_status && ui_perf_status(&st) == 0 && st.ok;
    static const char *const st_name[] = { "Off", "Full speed", "Idle: clocks down", "Cooling: coming back up", "Warm: stepping down", "Hot: at the minimum", "Protecting: firmware warning" };
    char a[96], b[160];

    // live summary: clocks, temperature, what the governor is doing
    if (have) {
        snprintf(a, sizeof a, "CPU %u MHz \xC2\xB7 GPU %u MHz \xC2\xB7 %d.%d \xC2\xB0""C", st.arm_mhz, st.v3d_mhz, st.temp_mc / 1000, st.temp_mc % 1000 / 100);
        snprintf(b, sizeof b, "%s \xC2\xB7 limits %u / %u MHz%s", st.state >= 0 && st.state < 7 ? st_name[st.state] : "?",
                 st.arm_ceil, st.v3d_ceil, st.ov ? " \xC2\xB7 over_voltage " : "");
        if (st.ov) { char v[8]; snprintf(v, sizeof v, "%u", st.ov); strncat(b, v, sizeof b - strlen(b) - 1); }
    } else {
        snprintf(a, sizeof a, "Performance");
        snprintf(b, sizeof b, "This console\xE2\x80\x99s system doesn\xE2\x80\x99t report its clocks yet");
    }
    ucol ic = !have ? MUTED : st.state >= 5 || (st.throttled & 5) ? TK_ERROR : st.state >= 3 ? TK_WARNING : TK_SUCCESS;
    y = summary(px, y, pw, UI_ICON_THERMO, ic, a, b) + rg;

    // what the saved choice needs: a restart, or why it isn't used
    if (have && (st.flags & (UI_PERF_F_REBOOT | UI_PERF_F_ARMED))) {
        if (row(1701, px, y, pw, 88, UI_ICON_REFRESH, TK_WARNING, "Restart to apply", INK,
                "The new limits are tried once; if the console doesn\xE2\x80\x99t start properly it goes back to the old ones by itself",
                ui_sys_restart ? "Restart now" : 0) == 2 && ui_sys_restart) {
            snd(PIN_SHELL_SOUND_SELECT);
            ui_sys_restart();
        }
        y += 88 + rg;
    }
    if (have && (st.flags & UI_PERF_F_FAILED)) {
        row(0, px, y, pw, 88, UI_ICON_ALERT, TK_ERROR, "Those limits didn\xE2\x80\x99t start", INK, "The console went back to the old ones. Pick other limits to try again.", 0);
        y += 88 + rg;
    } else if (have && (st.flags & UI_PERF_F_REVERTED)) {
        row(0, px, y, pw, 88, UI_ICON_ALERT, TK_ERROR, "Back to Stock after crashes", INK, "The console crashed twice in a row on those limits. Pick other limits to try again.", 0);
        y += 88 + rg;
    } else if (have && (st.flags & UI_PERF_F_TRIAL)) {
        row(0, px, y, pw, 72, UI_ICON_CLOCK, TK_WARNING, "Trying the new limits", INK, "They\xE2\x80\x99re kept once the console has run properly for 30 seconds", 0);
        y += 72 + rg;
    } else if (have && (st.flags & UI_PERF_F_PROVED)) {
        row(0, px, y, pw, 72, UI_ICON_CHECK, TK_SUCCESS, "New limits kept", INK, "The console started properly on them", 0);
        y += 72 + rg;
    }

    // live readout
    ugfx_text(UI_FONT_SHELF, px, y, INK, "Right now");
    y += 48;
    if (have) {
        snprintf(a, sizeof a, "%u MHz", st.arm_mhz);
        snprintf(b, sizeof b, "Governor asks for %u \xC2\xB7 range %u\xE2\x80\x93%u", st.arm_target, st.arm_min, st.arm_max);
        row(0, px, y, pw, 88, -1, 0, "CPU clock", INK, b, a); y += 88 + rg;
        snprintf(a, sizeof a, st.v3d_mhz ? "%u MHz" : "Off", st.v3d_mhz);
        snprintf(b, sizeof b, "Governor asks for %u \xC2\xB7 range %u\xE2\x80\x93%u", st.v3d_target, st.v3d_min, st.v3d_max);
        row(0, px, y, pw, 88, -1, 0, "GPU clock", INK, b, a); y += 88 + rg;
        snprintf(a, sizeof a, "%d.%d \xC2\xB0""C", st.temp_mc / 1000, st.temp_mc % 1000 / 100);
        row(0, px, y, pw, 72, -1, 0, "Temperature", INK, 0, a); y += 72 + rg;
        ucol tc;
        perf_thr_text(st.throttled, b, sizeof b, &tc);
        row(0, px, y, pw, 72, -1, 0, "Throttling", INK, 0, b); y += 72 + rg;
        if (st.cpu_pct >= 0) snprintf(a, sizeof a, "CPU %d%% \xC2\xB7 GPU %d%%", st.cpu_pct, st.gpu_pct < 0 ? 0 : st.gpu_pct);
        else snprintf(a, sizeof a, "Not known");
        row(0, px, y, pw, 72, -1, 0, "Busiest core and GPU", INK, 0, a); y += 72 + rg;
    } else {
        row(0, px, y, pw, 72, -1, 0, "Clocks and temperature", INK, 0, "Not reported"); y += 72 + rg;
    }
    y += 24;
    // overclock ceilings
    ugfx_text(UI_FONT_SHELF, px, y, INK, "Overclock");
    y += 48;
    int p = pset.preset;
    // "needs a restart" only while the choice is not what the console runs
    // (no status from the kernel: say it whenever it isn't Stock)
    const char *rs = (have ? (st.flags & (UI_PERF_F_REBOOT | UI_PERF_F_ARMED)) != 0 : p != 0) ? " \xC2\xB7 needs a restart" : "";
    if (p == PFP_CUSTOM) snprintf(b, sizeof b, "Your limits, inside the safe range%s", rs);
    else snprintf(b, sizeof b, "CPU %d MHz \xC2\xB7 GPU %d MHz%s%s", perf_preset_arm[p], perf_preset_v3d[p],
                  perf_preset_ov[p] ? " \xC2\xB7 over_voltage 6" : " \xC2\xB7 as it came", rs);
    if (choice_row_ex(1710, px, y, pw, 88, "Clock limits", b, perf_preset_name, PFP_N, &p, 1)) {
        if (p == PFP_CUSTOM && pset.preset != PFP_CUSTOM && pset.preset < 3) {   // start Custom from the preset it was on
            pset.arm = perf_preset_arm[pset.preset]; pset.v3d = perf_preset_v3d[pset.preset]; pset.ov = perf_preset_ov[pset.preset];
        }
        pset.preset = p; perf_save();
    }
    y += 88 + rg;
    if (pset.preset == PFP_CUSTOM) {
        const char *nm[8];
        char tx[8][16];
        int i = pset_index(perf_arm_vals, PFP_NV(perf_arm_vals), pset.arm);
        if (i < 0) i = 0;
        for (int k = 0; k < PFP_NV(perf_arm_vals); k++) { snprintf(tx[k], 16, "%d MHz", perf_arm_vals[k]); nm[k] = tx[k]; }
        if (choice_row_ex(1711, px, y, pw, 88, "CPU limit", "Stock is 1800 MHz; 2147 is the most the Pi 4 firmware allows", nm, PFP_NV(perf_arm_vals), &i, 1)) { pset.arm = perf_arm_vals[i]; perf_save(); }
        y += 88 + rg;
        i = pset_index(perf_v3d_vals, PFP_NV(perf_v3d_vals), pset.v3d);
        if (i < 0) i = 0;
        for (int k = 0; k < PFP_NV(perf_v3d_vals); k++) { snprintf(tx[k], 16, "%d MHz", perf_v3d_vals[k]); nm[k] = tx[k]; }
        if (choice_row_ex(1712, px, y, pw, 88, "GPU limit", "The 3D clock; stock is 500 MHz", nm, PFP_NV(perf_v3d_vals), &i, 1)) { pset.v3d = perf_v3d_vals[i]; perf_save(); }
        y += 88 + rg;
        i = pset.ov;
        for (int k = 0; k <= 6; k++) { snprintf(tx[k], 16, "%d", k); nm[k] = tx[k]; }
        if (choice_row_ex(1713, px, y, pw, 88, "Over-voltage", "More voltage for higher clocks. Never above 6 (above that the Pi 4 sets a warranty bit for good)", nm, 7, &i, 1)) { pset.ov = i; perf_save(); }
        y += 88 + rg;
    }

    // the governor
    y += 24;
    ugfx_text(UI_FONT_SHELF, px, y, INK, "When it\xE2\x80\x99s working hard");
    y += 48;
    static const char *const modes[3] = { "Off", "Protection", "Optimal" };
    static const char *const mode_say[3] = {
        "Only the firmware\xE2\x80\x99s own limit (it slows down near 80 \xC2\xB0""C)",
        "Steps the clocks down when it gets hot or the power dips, and back up when it\xE2\x80\x99s cool",
        "Protection, and lower clocks when nothing is busy; full speed the moment a game needs it" };
    int m = pset.mode;
    if (choice_row_ex(1720, px, y, pw, 88, "Clock governor", mode_say[m], modes, 3, &m, 1)) { pset.mode = m; perf_save(); }
    y += 88 + rg;
    if (pset.mode) {
        const char *nm[8];
        char tx[8][24];
        int i = pset_index(perf_backoff_vals, PFP_NV(perf_backoff_vals), pset.back_off);
        if (i < 0) i = 2;
        for (int k = 0; k < PFP_NV(perf_backoff_vals); k++) { snprintf(tx[k], 24, "%d \xC2\xB0""C", perf_backoff_vals[k]); nm[k] = tx[k]; }
        if (choice_row_ex(1721, px, y, pw, 88, "Back off at", "Steps down from here; straight to the minimum 5 \xC2\xB0""C above it", nm, PFP_NV(perf_backoff_vals), &i, 1)) { pset.back_off = perf_backoff_vals[i]; perf_save(); }
        y += 88 + rg;
        i = pset_index(perf_armmin_vals, PFP_NV(perf_armmin_vals), pset.arm_min);
        if (i < 0) i = 3;
        for (int k = 0; k < PFP_NV(perf_armmin_vals); k++) { snprintf(tx[k], 24, "%d MHz", perf_armmin_vals[k]); nm[k] = tx[k]; }
        if (choice_row_ex(1722, px, y, pw, 88, "CPU lowest", "The slowest it goes when backing off or idle", nm, PFP_NV(perf_armmin_vals), &i, 1)) { pset.arm_min = perf_armmin_vals[i]; perf_save(); }
        y += 88 + rg;
        i = pset_index(perf_armmax_vals, PFP_NV(perf_armmax_vals), pset.arm_max);
        if (i < 0) i = 0;
        for (int k = 0; k < PFP_NV(perf_armmax_vals); k++) { if (perf_armmax_vals[k]) snprintf(tx[k], 24, "%d MHz", perf_armmax_vals[k]); else snprintf(tx[k], 24, "The limit"); nm[k] = tx[k]; }
        if (choice_row_ex(1723, px, y, pw, 88, "CPU highest", "Below the limit to run cooler and quieter", nm, PFP_NV(perf_armmax_vals), &i, 1)) { pset.arm_max = perf_armmax_vals[i]; perf_save(); }
        y += 88 + rg;
        i = pset_index(perf_v3dmin_vals, PFP_NV(perf_v3dmin_vals), pset.v3d_min);
        if (i < 0) i = 2;
        for (int k = 0; k < PFP_NV(perf_v3dmin_vals); k++) { snprintf(tx[k], 24, "%d MHz", perf_v3dmin_vals[k]); nm[k] = tx[k]; }
        if (choice_row_ex(1724, px, y, pw, 88, "GPU lowest", 0, nm, PFP_NV(perf_v3dmin_vals), &i, 1)) { pset.v3d_min = perf_v3dmin_vals[i]; perf_save(); }
        y += 88 + rg;
        i = pset_index(perf_v3dmax_vals, PFP_NV(perf_v3dmax_vals), pset.v3d_max);
        if (i < 0) i = 0;
        for (int k = 0; k < PFP_NV(perf_v3dmax_vals); k++) { if (perf_v3dmax_vals[k]) snprintf(tx[k], 24, "%d MHz", perf_v3dmax_vals[k]); else snprintf(tx[k], 24, "The limit"); nm[k] = tx[k]; }
        if (choice_row_ex(1725, px, y, pw, 88, "GPU highest", 0, nm, PFP_NV(perf_v3dmax_vals), &i, 1)) { pset.v3d_max = perf_v3dmax_vals[i]; perf_save(); }
        y += 88 + rg;
    }

    ugfx_text_wrap(UI_FONT_META, px, y, MUTED,
                   "If new limits stop the console starting, it goes back to the old ones by itself. Last resort: on a PC, delete the lines between the \xE2\x80\x9Cpinstant perf\xE2\x80\x9D markers in config.txt on the system drive.",
                   pw, 3);
}
