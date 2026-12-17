// SPDX-License-Identifier: MIT
// The 4:3 Pocket runtime uses only the catalogue, renderer and launch route.
#define ROW_COUNT 3
static void handheld_frame(const ui_input_t *in)
{
    static int previous = -1, selected, details, tabs;
    static unsigned held;
    static long repeat;
    const char *names[] = {"Home","Games","Retro","Apps","Store","Settings"};
    const int sections[] = {SCR_HOME,SCR_GAMES,SCR_SYSTEMS,SCR_APPS,SCR_STORE,SCR_SETTINGS};
    unsigned k = in ? in->held : 0, press = k & ~held;
    if (held != k) repeat = now_ms + 400;
    else if (k && now_ms >= repeat) {
        press |= k & (UIK_LEFT|UIK_RIGHT);
        repeat = now_ms + 125;
    }
    held = k;
    int tab = 0;
    for (int j=0;j<6;j++) if (screen==sections[j]) tab=j;
    if (press & (UIK_UP|UIK_TAB)) tabs=1;
    if (press & UIK_DOWN) tabs=0;
    if (press & UIK_BACK) {
        if (details) details=0;
        else {tab=0; tabs=0;}
    }
    int dx = !!(press & UIK_RIGHT) - !!(press & UIK_LEFT);
    int move = !!(press & UIK_TAB_NEXT) - !!(press & UIK_TAB_PREV) + (tabs ? dx : 0);
    tab=(tab+6+move)%6;
    screen=sections[tab];
    if (previous!=tab) {previous=tab; selected=details=0;}
    int ids[128], count=0;
    if (tab<3) {
        for (int i=0;i<ngames && count<128;i++)
            if (!tab || (tab==2)==!!emulated(&games[i])) ids[count++]=i;
    } else if (tab==3) {
        for (int i=0;i<napps && count<128;i++) ids[count++]=i;
    }
    if (!tabs && !move) selected+=dx+ROW_COUNT*(!!(press&UIK_PAGE_DOWN)-!!(press&UIK_PAGE_UP));
    if (selected>=count) selected=count-1;
    if (selected<0) selected=0;
    int idx=count?ids[selected]:-1;
    struct pin_app_info *item=count?(tab==3?&apps[idx]:&games[idx]):NULL;
    if ((press&UIK_INFO) && item) details=!details;
    static long error_until;
    if (press&UIK_OK) {
        if (tabs) tabs=0;
        else if (item) {
            char id[65];
            snprintf(id,sizeof id,"%s",item->id);
            if (ui_debug_navigate("app",id)) error_until=now_ms+2000;
            return; // refresh_games can invalidate item
        }
    }
    uploads_left=5;
    ugfx_begin();
    ugfx_set_alpha(1);
    ugfx_rect(0,0,800,600,TK_VOID);
    const ucol pink=0xffff9ec4, muted=0xffd3cbd9;
    if (item && tab<3) {
        const tce_t *e=game_art(idx,PIN_ART_HERO);
        if (e) ugfx_image_cover(&e->t,0,68,800,228,e->aspect,TK_WHITE);
        else ugfx_rect_hgrad(0,68,800,228,TK_VOID,0xff40305b);
        ugfx_rect_hgrad(0,68,570,228,0xff0d0b10,0x000d0b10);
        ugfx_rect_grad(0,195,800,102,0x000d0b10,TK_VOID);
    }
    float tx=24;
    for (int i=0;i<6;i++) {
        float w=ugfx_text_w(UI_FONT_BODY_BOLD,names[i])+34;
        if (i==tab) {
            ugfx_rrect(tx,12,w,46,23,tabs?TK_RASPBERRY_CORE:0xff482337);
            if (tabs) ugfx_rrect_line(tx,12,w,46,23,3,pink);
        }
        ugfx_text(UI_FONT_BODY_BOLD,tx+17,18,i==tab?TK_WHITE:muted,names[i]);
        tx+=w+7;
    }
    ugfx_text(UI_FONT_META_BOLD,701,21,pink,"R40");
    if (item) {
        ugfx_text_fit(UI_FONT_TITLE_1,31,95,TK_WHITE,item->title,506);
        char meta[100];
        snprintf(meta,sizeof meta,"%s   /   %s",tab==3?"Utility":item->format[0]?item->format_name:"Native",
                 item->creator_name[0]?item->creator_name:"On card");
        ugfx_text_fit(UI_FONT_BODY,34,165,muted,meta,474);
        ugfx_rrect(32,216,160,50,25,TK_RASPBERRY_CORE);
        ugfx_text(UI_FONT_LABEL,53,225,TK_WHITE,tab==3?"A   Open":"A   Play");
        ugfx_text(UI_FONT_BODY_BOLD,221,223,TK_WHITE,details?"Y   Library":"Y   Details");
        if (details) {
            ugfx_text_wrap(UI_FONT_BODY,34,307,muted,item->description,732,6);
        } else {
            char page[40];snprintf(page,sizeof page,"%d / %d",selected+1,count);
            ugfx_text(UI_FONT_BODY_BOLD,32,293,TK_WHITE,tab==0?"Your games":names[tab]);
            ugfx_text(UI_FONT_META,766-ugfx_text_w(UI_FONT_META,page),297,muted,page);
            for (int i=selected/3*3;i<count && i<selected/3*3+3;i++) {
                int x=34+(i%3)*250, y=350;
                int active=i==selected && !tabs;
                struct pin_app_info *a=tab==3?&apps[ids[i]]:&games[ids[i]];
                const tce_t *e=tab==3?NULL:game_art(ids[i],PIN_ART_CARD);
                if (active) {
                    ugfx_glow(x,y,231,130,15,23,0x66ff76a6);
                    ugfx_rrect_line(x-7,y-7,245,144,19,4,pink);
                }
                if (e) ugfx_image(&e->t,x,y,231,130,TK_WHITE);
                else {
                    ugfx_rrect(x,y,231,130,12,0xff272135);
                    ugfx_glow(x+90,y+49,50,30,15,60,0x7743ebbb);
                    ugfx_text_fit(UI_FONT_TITLE_3,x+20,y+43,TK_WHITE,a->title,191);
                }
                ugfx_text_fit(UI_FONT_BODY_BOLD,x,494,active?pink:TK_WHITE,a->title,231);
            }
        }
    } else {
        ugfx_text(UI_FONT_TITLE_1,34,108,TK_WHITE,names[tab]);
        if (tab==5) {
            const char *tips[]={"R40    /    640 x 480    /    Offline","L1 + R1    Return from a game",
                                 "NES    X pauses, L2 saves, R2 loads","Select    Continue into goodluckOS"};
            for (int i=0;i<4;i++) {
                ugfx_rrect(32,200+78*i,736,67,14,TK_CARBON);
                ugfx_text(UI_FONT_BODY_LG,55,214+78*i,TK_WHITE,tips[i]);
            }
        } else {
            ugfx_text_wrap(UI_FONT_BODY_LG,36,208,muted,tab==4?
                "Offline on R40. Copy trusted .r40 games into HOME/pinstant and cartridges into HOME/roms/nes, gb, gbc, a26, md or sfc. Restart to refresh the library.":
                "No local titles in this section.",710,6);
        }
    }
    ugfx_rect(0,542,800,58,TK_CARBON);
    ugfx_text(UI_FONT_BODY_BOLD,32,553,muted,error_until>now_ms?"Unable to launch this title":
              tabs?"Left / Right   Tabs      A   Choose      B   Home":
              "L1 / R1   Tabs      B   Back      Select   goodluckOS");
    ugfx_end();
}
#undef ROW_COUNT
