// A WFI1 provider with asynchronous scan, a failed saved key and DHCP.
// Run with UI_HOST_WIFI=1 in the normal ui_host harness.
#include <assert.h>
static int wf_state, wf_scans, wf_joins, wf_keyboard, wf_leaves;
static int mock_status(struct pin_wifi_status *o)
{
    *o = (struct pin_wifi_status){ .state = wf_state, .count = 6 };
    if (wf_state == PIN_WFI_UP) {
        strcpy(o->ssid, "Test network");
        strcpy(o->address, "192.0.2.10");
        o->rssi = -51;
    }
    return 0;
}
static int mock_scan(void) { ++wf_scans; wf_state = PIN_WFI_SCANNING; return 0; }
static int mock_ap(uint32_t i, struct pin_wifi_ap *a)
{
    if (i >= 6) return -1;
    *a = (struct pin_wifi_ap){ .rssi = -45 - 5*(int)i, .security = i ? PIN_WFI_PSK : PIN_WFI_UNSUPPORTED, .saved = i == 2 };
    snprintf(a->ssid, sizeof a->ssid, "Test network %u", i);
    return 0;
}
static int mock_join(const char *name, const char *pass)
{
    assert(!strcmp(name, "Test network 2"));
    if (!wf_joins) assert(!pass);
    else assert(pass && strlen(pass) == 8);
    ++wf_joins;
    wf_state = PIN_WFI_JOINING;
    return 0;
}
static int mock_leave(void) { ++wf_leaves; wf_state = PIN_WFI_IDLE; return 0; }
static int mock_key_open(int kind, const char *title, const char *text, int len)
{
    assert(kind == UI_OSK_PASSWORD && title && !*text && len == 63);
    ++wf_keyboard;
    return 0;
}
static int mock_key_poll(int *type, char *text, int cap)
{
    *type = wf_keyboard == 1 ? UI_OSK_EV_CANCEL : UI_OSK_EV_DONE;
    snprintf(text, cap, "%s", wf_keyboard == 2 ? "short" : "testonly");
    return 1;
}
static int wifi_test_run(void)
{
    static const struct pin_wifi_api api = {
        PIN_WIFI_ABI, 0, sizeof api, 0, mock_status, mock_scan, mock_ap, mock_join, mock_leave
    };
    cur_pad = 1;
    ui_osk_open = mock_key_open;
    ui_osk_poll = mock_key_poll;
    ui_wifi_bind(&api);
    settle(300);
    assert(!ui_open_net_settings());
    key(UIK_OK); // opening press must not carry through
    assert(wf_scans == 1);
    wf_state = PIN_WFI_IDLE;
    settle(100);
    key(UIK_OK);
    assert(!wf_keyboard && !wf_joins);
    key(UIK_DOWN);
    dump("wifilist");
    key(UIK_OK);
    key(UIK_OK);
    assert(wf_keyboard == 2 && !wf_joins);
    key(UIK_DOWN);
    key(UIK_OK);
    assert(wf_joins == 1);
    wf_state = PIN_WFI_IDLE;
    settle(500);
    assert(wf_keyboard == 3 && wf_joins == 2);
    wf_state = PIN_WFI_UP;
    settle(200);
    dump("wifilink");
    key(UIK_DOWN);
    key(UIK_OK);
    assert(wf_leaves == 1 && wf_scans == 2);
    key(UIK_BACK);
    assert(!ui_wifi_active());
    puts("WFI1 controller tests passed");
    return 0;
}
