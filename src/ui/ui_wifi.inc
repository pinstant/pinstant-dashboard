// The radio owns association and keys. This page owns selection, navigation
// and the transitions between scan, password entry and connection status.
static const struct pin_wifi_api *radio;
static int (*wifi_advanced)(void);
enum wifi_page { WF_CLOSED, WF_OPEN, WF_SCAN, WF_WAIT, WF_LIST, WF_KEY, WF_JOIN, WF_LINK };
static struct {
    enum wifi_page page;
    unsigned held;
    long repeat;
    int selected, count, dirty, retry;
    struct pin_wifi_ap ap[32];
    struct pin_wifi_status link;
    const char *note;
} wf;

int ui_wifi_active(void) { return wf.page != WF_CLOSED; }
int ui_wifi_open(void)
{
    if (!radio) return -1;
    if (!ui_wifi_active()) {
        memset(&wf, 0, sizeof wf);
        wf.page = WF_OPEN;
    }
    return 0;
}
void ui_wifi_bind(const struct pin_wifi_api *api)
{
    if (!api || api->major != PIN_WIFI_ABI || api->size < sizeof *api ||
        !api->scan || !api->status || !api->get || !api->join || !api->leave) return;
    radio = api;
    if (ui_open_net_settings != ui_wifi_open) wifi_advanced = ui_open_net_settings;
    ui_open_net_settings = ui_wifi_open;
}
static void wifi_busy(const char *msg)
{
    ui_wifi_begin("Wi-Fi", "");
    ui_wifi_list(NULL, 0, 0, msg);
    ui_wifi_end(UI_WIFI_BUSY);
}
static void wifi_results(const struct pin_wifi_status *s, const char *note)
{
    wf.count = wf.selected = wf.retry = 0;
    for (unsigned i = 0; i < s->count && i < 32; ++i) {
        struct pin_wifi_ap ap = {0};
        if (!radio->get(i, &ap) && ap.ssid[0]) {
            ap.ssid[32] = 0;
            wf.ap[wf.count++] = ap;
        }
    }
    wf.note = note;
    wf.page = WF_LIST;
    wf.dirty = 1;
}
static void wifi_draw_rows(void)
{
    ui_wifi_entry rows[34] = {0};
    int linked = wf.page == WF_LINK;
    int n = linked ? 1 : wf.count;
    char count[32];
    if (linked) {
        snprintf(rows[0].name, sizeof rows[0].name, "%s", wf.link.ssid);
        rows[0].rssi = wf.link.rssi;
        strcpy(rows[0].detail, wf.link.address[0] ? wf.link.address : "Getting IP address...");
        rows[1].icon = UI_ICON_POWER;
        strcpy(rows[1].name, "Disconnect");
    } else {
        for (int i = 0; i < n; ++i) {
            struct pin_wifi_ap *a = &wf.ap[i];
            strcpy(rows[i].name, a->ssid);
            rows[i].rssi = a->rssi;
            const char *sec = a->security == PIN_WFI_UNSUPPORTED ? "Unsupported" :
                a->saved ? "Saved" : a->security == PIN_WFI_OPEN ? "Open" : "WPA2";
            snprintf(rows[i].detail, sizeof rows[i].detail, "%s   %d dBm", sec, (int)a->rssi);
        }
        strcpy(rows[n].name, "Scan again");
        rows[n].icon = UI_ICON_REFRESH;
        if (!n && !wf.note) strcpy(rows[n].detail, "No networks found");
    }
    ++n;
    if (wifi_advanced) {
        rows[n].icon = UI_ICON_GEAR;
        strcpy(rows[n++].name, "Advanced Wi-Fi settings");
    }
    snprintf(count, sizeof count, "%d / %d", wf.selected+1, n);
    ui_wifi_begin("Wi-Fi", wf.note ? wf.note : linked ? "Connected" : count);
    ui_wifi_list(rows, n, wf.selected, NULL);
    ui_wifi_end(linked ? UI_WIFI_CONFIRM : UI_WIFI_LIST);
    wf.dirty = 0;
}
static void wifi_enter_key(void)
{
    if (ui_osk_open && ui_osk_poll &&
        !ui_osk_open(UI_OSK_PASSWORD, wf.ap[wf.selected].ssid, "", 63)) wf.page = WF_KEY;
    else { wf.note = "Keyboard unavailable"; wf.dirty = 1; }
}
static void wifi_connect(const char *pass)
{
    wifi_busy("Connecting...");
    wf.retry = !pass;
    wf.page = radio->join(wf.ap[wf.selected].ssid, pass) ? WF_LIST : WF_JOIN;
    wf.note = wf.page == WF_LIST ? "Could not connect" : NULL;
    wf.dirty = 1;
    if (wf.retry && wf.page == WF_LIST) wifi_enter_key();
}
static void wifi_close(unsigned held)
{
    memset(&wf, 0, sizeof wf);
    prev_held = held;
    rep_key = 0;
}
static void wifi_frame(const ui_input_t *in)
{
    unsigned held = in ? in->held : 0, edge = held & ~wf.held;
    if (in) { hint_pad = in->pad_last; hint_style = in->pad_style; hint_swap = in->pad_swapped; }
    if (held != wf.held) wf.repeat = now_ms + 400;
    else if (now_ms >= wf.repeat) { edge |= held & (UIK_UP | UIK_DOWN); wf.repeat = now_ms + 125; }
    wf.held = held;
    if (wf.page == WF_KEY) {
        char key[64] = {0};
        int type;
        if (ui_osk_poll(&type, key, sizeof key) == 1 && type != UI_OSK_EV_EDIT) {
            wf.page = WF_LIST;
            wf.note = NULL;
            wf.dirty = 1;
            if (type == UI_OSK_EV_DONE) {
                int valid = strlen(key) >= 8;
                for (int i = 0; key[i]; ++i) if ((unsigned char)key[i] < 32 || (unsigned char)key[i] > 126) valid = 0;
                if (valid) wifi_connect(key);
                else wf.note = "8-63 ASCII characters";
            }
        }
        volatile char *p = key;
        for (unsigned i = 0; i < sizeof key; ++i) p[i] = 0;
        return;
    }
    if (wf.page == WF_OPEN) edge = 0;
    if (edge & UIK_BACK) { wifi_close(held); return; }
    struct pin_wifi_status s = {0};
    if (radio->status(&s)) s.state = PIN_WFI_UNAVAILABLE;
    if (wf.page == WF_OPEN || wf.page == WF_WAIT || wf.page == WF_JOIN || wf.page == WF_LINK) {
        if (s.state == PIN_WFI_UP) {
            if (wf.page != WF_LINK || memcmp(&wf.link, &s, sizeof s)) {
                if (wf.page != WF_LINK) wf.selected = 0;
                wf.link = s;
                wf.page = WF_LINK;
                wf.note = NULL;
                wf.dirty = 1;
            }
        } else if (s.state == PIN_WFI_JOINING || s.state == PIN_WFI_SCANNING) {
            enum wifi_page next = s.state == PIN_WFI_JOINING ? WF_JOIN : WF_WAIT;
            if (wf.page != next) wifi_busy(next == WF_JOIN ? "Connecting..." : "Scanning...");
            wf.page = next;
            return;
        } else if (s.state == PIN_WFI_DISABLED || s.state == PIN_WFI_UNAVAILABLE) {
            s.count = 0;
            wifi_results(&s, s.state == PIN_WFI_DISABLED ? "Wi-Fi off" : "Wi-Fi unavailable");
        } else if (wf.page == WF_OPEN) wf.page = WF_SCAN;
        else if (wf.page == WF_JOIN && wf.retry) { wf.page = WF_LIST; wifi_enter_key(); return; }
        else wifi_results(&s, wf.page == WF_JOIN ? "Could not connect" : wf.page == WF_LINK ? "Disconnected" : NULL);
        if (wf.dirty) edge = 0;
    }
    int linked = wf.page == WF_LINK, action = linked ? 1 : wf.count;
    if (edge & (UIK_UP | UIK_DOWN)) {
        if ((edge & UIK_UP) && wf.selected) --wf.selected;
        if ((edge & UIK_DOWN) && wf.selected < action + !!wifi_advanced) ++wf.selected;
        wf.dirty = 1;
        wf.note = NULL;
    }
    if (wf.page == WF_SCAN || (!linked && ((edge & UIK_ALT) || ((edge & UIK_OK) && wf.selected == action)))) {
        wifi_busy("Scanning for networks...");
        wf.page = WF_WAIT;
        if (radio->scan()) { s.count = 0; wifi_results(&s, "Scan unavailable"); }
        return;
    }
    if (edge & UIK_OK) {
        if (wf.selected > action && wifi_advanced) {
            if (!wifi_advanced()) { wifi_close(held); return; }
            wf.note = "Settings unavailable";
        } else if (linked) {
            if (!wf.selected) { wifi_close(held); return; }
            if (!radio->leave()) { wf.page = WF_SCAN; return; }
            wf.note = "Disconnect failed";
        } else {
            struct pin_wifi_ap *a = &wf.ap[wf.selected];
            if (a->security == PIN_WFI_UNSUPPORTED) wf.note = "Unsupported security";
            else if (a->saved) { wifi_connect(NULL); return; }
            else if (a->security == PIN_WFI_OPEN) { wifi_connect(""); return; }
            else { wifi_enter_key(); return; }
        }
        wf.dirty = 1;
    }
    if (wf.dirty) wifi_draw_rows();
}
