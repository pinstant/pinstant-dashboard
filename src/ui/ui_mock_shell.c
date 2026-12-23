// ui_mock_shell.c - mock implementation of the shell interface (pin_shell.h)
// for UI work and the host preview: a card with five games, a store with ten,
// an account that signs in nine seconds after the device code shows, fake
// downloads. Built only with -DUI_STUB_DATA=1. F6 cycles the card state.
// The mock art is generated here (original, procedural).
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors

#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "ui_shell_contract.h"
#ifdef PINSTANT_KERNEL_FALLBACK
#include "storage_migration_abi.h"
#else
#include <pinstant/pin_abi.h>
#endif
#ifndef UI_STUB_DATA
#define UI_STUB_DATA 0
#endif
#if UI_STUB_DATA
static struct pin_storage_migration mock_migration = { .size = sizeof mock_migration };
int pin_shell_migration_plan(uint32_t options, struct pin_storage_migration *out)
{
    if (!out || out->size < sizeof *out) return -1;
    memset(&mock_migration, 0, sizeof mock_migration); mock_migration.size = sizeof mock_migration;
    if (options != PIN_MIGRATION_CANCEL) {
        mock_migration.state = PIN_MIGRATION_READY; mock_migration.requested_flags = options;
        mock_migration.selected_flags = 1; mock_migration.confirm_token = 42;
        mock_migration.card_sectors = 64u << 20;
        mock_migration.games_total = 12;
        strcpy(mock_migration.message, "Saves kept; snapshots kept; games download again.");
    }
    *out = mock_migration; return 0;
}
int pin_shell_migration_start(uint64_t token, uint32_t flags)
{
    if (token != mock_migration.confirm_token || flags != mock_migration.selected_flags) return -1;
    mock_migration.confirm_token = 0; mock_migration.state = PIN_MIGRATION_DONE; mock_migration.progress = 1000;
    strcpy(mock_migration.message, "System and saved data copied. Power off before unplugging the USB key.");
    return 0;
}
int pin_shell_migration_status(struct pin_storage_migration *out)
{ if (!out || out->size < sizeof *out) return -1; *out = mock_migration; return 0; }

long ui_time_ms(void);                    // ui.c: ms since the UI started

typedef struct {
    const char *id, *title, *creator_id, *creator, *category;
    int age, version, installed, owned, rating_x10, rating_count, size_mb;
    long last_played;
    unsigned c0, c1;               // art colours
    const char *desc;
    const char *type, *format;     // engines (6d): NULL = "game", native
    const char *tags;              // 6e, comma-separated
    int store;                     // 7a: 0 = the default store, 1 = the second (once added)
} mock_t;

static const mock_t mock[] = {
    { "com.idsoftware.quake", "Quake", "id-software", "id Software", "Shooter", 16, 3, 1, 1, 46, 128, 22, 1764900000,
      0x6B3A1E, 0x1A0E08,
      "The original 1996 first-person shooter, running on the GPU through pgl. "
      "Fight through the shareware episode with keyboard controls (WASD + arrows). "
      "Source code released by id Software under the GPL.", 0, 0, "classic,fps" },
    { "dev.pinstant.blockdrop", "Block Drop", "pinstant-labs", "Pinstant Labs", "Puzzle", 3, 7, 1, 1, 41, 56, 3, 1764980000,
      0x7A3DFF, 0x1B1050,
      "Stack falling blocks, clear lines, chase the high score. Sixty levels, a relaxed mode and a daily challenge.", 0, 0, "relaxed" },
    { "dev.lumen.neondrift", "Neon Drift", "lumen-works", "Lumen Works", "Racing", 7, 12, 1, 1, 44, 87, 48, 1764700000,
      0x00C2A8, 0x062A33,
      "Arcade racing through a city of light. Drift to charge your boost, unlock twelve cars and race your own ghost.", 0, 0, "arcade,multiplayer" },
    { "dev.pinstant.tinydungeon", "Tiny Dungeon", "pinstant-labs", "Pinstant Labs", "RPG", 12, 4, 1, 1, 38, 31, 12, 0,
      0xE43B6B, 0x3A0B1E,
      "A pocket-sized roguelike: every run is a new dungeon of five floors. Find gear, recruit a friend, and don't wake the dragon." },
    { "com.orbit.starminer", "Star Miner", "orbit-games", "Orbit Games", "Action", 7, 2, 1, 1, 0, 0, 9, 0,
      0xF2A93B, 0x3A2408,
      "Pilot a mining ship through asteroid fields. Upgrade your drill, dodge pirates, sell ore at the station." },
    // engines (6d): two NES engines installed, a NES game that runs on them
    { "dev.retro.nesbox", "NESbox", "retro-collective", "Retro Collective", "Engines", 3, 4, 1, 1, 45, 310, 2, 0,
      0xD0353C, 0x2A0A0C,
      "Runs NES games: accurate audio, save states, rewind.", "engine", "nes" },
    { "dev.retro.famique", "Famique", "retro-collective", "Retro Collective", "Engines", 3, 2, 1, 1, 41, 88, 1, 0,
      0x8C8C9C, 0x1C1C24,
      "A small, fast NES engine with CRT filters.", "engine", "nes" },
    { "dev.homebrew.lunarlander", "Lunar Lander", "homebrew-hut", "Homebrew Hut", "Action", 3, 1, 1, 1, 39, 22, 1, 1764800000,
      0x3B6BE4, 0x0A1233,
      "Land on the moon before the fuel runs out. A new homebrew game for the NES.", "game", "nes", "homebrew,arcade" },
    // a second system: an Atari 2600 engine and a homebrew game for it
    { "dev.retro.vcsbox", "VCSbox", "retro-collective", "Retro Collective", "Engines", 3, 5, 1, 1, 43, 64, 1, 0,
      0xC8732E, 0x2A1406,
      "Runs Atari 2600 games with paddle and driving controller support.", "engine", "a2600" },
    { "dev.homebrew.spacelanes", "Space Lanes", "homebrew-hut", "Homebrew Hut", "Action", 3, 2, 1, 1, 37, 9, 1, 1764600000,
      0xE0A030, 0x301804,
      "Weave through five lanes of asteroids. A new homebrew game for the Atari 2600.", "game", "a2600", "homebrew,arcade" },
    // apps ("type": "app"), installed: two utilities (modal), media, a screen saver and a music visualiser (Settings only)
    { "dev.pinstant.calculator", "Calculator", "pinstant-labs", "Pinstant Labs", "Utilities", 0, 1, 1, 1, 0, 0, 1, 0,
      0x2F7A6B, 0x0B201C, "A calculator that opens over the dashboard.", "app", 0, "" },
    { "dev.pinstant.timer", "Timer", "pinstant-labs", "Pinstant Labs", "Utilities", 0, 1, 1, 1, 0, 0, 1, 0,
      0x6B4FD8, 0x150F33, "Countdowns and a stopwatch.", "app", 0, "" },
    { "dev.lumen.photoframe", "Photo Frame", "lumen-works", "Lumen Works", "Media", 0, 2, 1, 1, 42, 12, 3, 0,
      0xD87A4F, 0x33170B, "Your photos as a slideshow.", "app", 0, "" },
    { "dev.pinstant.starfield", "Starfield", "pinstant-labs", "Pinstant Labs", "Screen savers", 0, 1, 1, 1, 0, 0, 1, 0,
      0x1E2A6B, 0x05081A, "Stars drifting by.", "app", 0, "" },
    { "dev.pinstant.shader.led-spectrum", "LED Spectrum Analyser", "pinstant", "Pinstant", "Screen savers", 0, 1, 1, 1, 0, 0, 1, 0,
      0x30D0FF, 0x081830, "A music visualiser (Settings > Shaders > Add to audio rotation).", "app", "shadertoy", "shader,music,visualiser" },
    { "dev.lumen.pixelgarden", "Pixel Garden", "lumen-works", "Lumen Works", "Casual", 3, 5, 0, 1, 47, 203, 6, 0,
      0x5BC85B, 0x0F2E12,
      "Grow a garden one pixel at a time. Calm music, no timers, no fail states." },
    { "com.orbit.echocaves", "Echo Caves", "orbit-games", "Orbit Games", "Adventure", 12, 9, 0, 0, 43, 64, 140, 0,
      0x5B8CFF, 0x0B1A40,
      "Explore caves by sound alone: every echo paints the walls for a moment. A short, atmospheric adventure." },
    { "dev.pinstant.rally400", "Rally 400", "pinstant-labs", "Pinstant Labs", "Racing", 3, 3, 0, 0, 35, 12, 30, 0,
      0xFF7FA6, 0x401020,
      "Top-down rally racing on gravel, snow and tarmac. Split-screen for two on one keyboard." },
    { "com.orbit.moongolf", "Moon Golf", "orbit-games", "Orbit Games", "Sports", 3, 1, 0, 0, 0, 0, 4, 0,
      0xB0B0C8, 0x202030,
      "Mini golf in low gravity. Eighteen holes across three moons." },
    // a Z-machine game the player owns, and the engine the store offers for it (not installed)
    { "dev.ifarchive.hollowmanor", "Hollow Manor", "homebrew-hut", "Homebrew Hut", "Adventure", 7, 1, 0, 1, 42, 15, 1, 0,
      0x6E4B8C, 0x1A1024,
      "A text adventure in a house that rearranges itself at night.\n\n"
      "Every evening the halls of Hollow Manor shift: the library you mapped this morning is a conservatory by dusk, "
      "and the staircase that led to the attic now ends in a wall of portraits whose eyes follow your lantern. "
      "Keep a journal, trust nothing you drew, and listen to the house: it hums when a room is about to move.\n\n"
      "Inside: more than sixty rooms, a dozen characters who remember what you told them, three endings and a "
      "secret fourth for players who finish the manor's own story. Written for the Z-machine (version 5), it plays "
      "on any Z-machine engine and saves anywhere.\n\n"
      "Long description for the text box tours: it does not fit the store page's four lines.", "game", "zmachine" },
    { "dev.retro.zplay", "ZPlay", "retro-collective", "Retro Collective", "Engines", 3, 3, 0, 0, 44, 41, 1, 0,
      0x4BAA8C, 0x0C2018,
      "Plays Z-machine text adventures, versions 1 to 8.", "engine", "zmachine" },
    { "dev.lumen.circuitrunner", "Circuit Runner", "lumen-works", "Lumen Works", "Platformer", 7, 6, 0, 0, 40, 77, 18, 0,
      0x2E9E8F, 0x0A2420,
      "Run, jump and wall-slide across a living circuit board. 80 levels and a level editor." },
    // 7a: games of a second store (listed once it is added and on)
    { "net.retrocorner.pocketkart", "Pocket Kart", "retro-corner", "Retro Corner", "Racing", 3, 2, 0, 0, 39, 18, 5, 0,
      0xFF5A36, 0x3A0E06,
      "Eight karts, twelve tracks, one keyboard. A community-made racer.", 0, 0, "multiplayer", 1 },
    { "net.retrocorner.duskpatrol", "Dusk Patrol", "retro-corner", "Retro Corner", "Shooter", 12, 1, 0, 0, 36, 7, 11, 0,
      0x7A4CFF, 0x160A33,
      "A side-scrolling shooter at sunset. Five stages, three ships.", 0, 0, "arcade", 1 },
    { "dev.lumen.radiowaves", "Radio Waves", "lumen-works", "Lumen Works", "Media", 0, 1, 0, 0, 44, 30, 2, 0,
      0x4FA8D8, 0x0B2233, "Internet radio stations from around the world.", "app", 0, "" },
    { "dev.pinstant.saver.aurora", "Aurora", "pinstant-labs", "Pinstant Labs", "Screen savers", 0, 1, 0, 0, 0, 0, 1, 0,
      0x2FD8A0, 0x062A20, "Northern lights (a screen saver: not on the Apps tab).", "app", 0, "" },
};
#define NMOCK ((int)(sizeof mock / sizeof mock[0]))
static int mock_linked[NMOCK],mock_version[NMOCK],mock_adopt_queued,mock_adopt_fault;
void ui_mock_adopt_fault(int fault){mock_adopt_fault=fault;}
int ui_mock_adopt_queued(void){return mock_adopt_queued;}
int ui_mock_adopt_linked(void){for(int i=0;i<NMOCK;i++)if(!strcmp(mock[i].id,"com.orbit.starminer"))return mock_linked[i];return 0;}
#define MAXST 8
static struct pin_store_info mstores[MAXST];     // 7a, set up with the stores below

// ---------------------------------------------------------------- art
// One art set per game in the PLATFORM_PLAN 4a sizes. Even-numbered games
// get a logo (blocky pixel-font title, transparent), odd ones a cover; the
// others exercise the shell's fallbacks (text title, card instead of cover).
static uint32_t *art_px[NMOCK][PIN_ART_KINDS], *shots[NMOCK][3];
static int art_w[NMOCK][PIN_ART_KINDS], art_h[NMOCK][PIN_ART_KINDS];

static uint32_t lerpc(unsigned a, unsigned b, int t, int n)
{
    uint32_t r = 0;
    for (int s = 0; s < 24; s += 8) {
        int ca = (a >> s) & 255, cb = (b >> s) & 255;
        r |= (uint32_t)(ca + (cb - ca) * t / n) << s;
    }
    return r | 0xFF000000u;
}

// Gradient + a few soft circles + light streaks; seeded per game. right:
// keep the circles in the right two-thirds (hero rule).
static uint32_t *make_art(int k, int w, int h, int variant, int right)
{
    uint32_t *p = malloc((size_t)w * h * 4);
    if (!p) return 0;
    const mock_t *m = &mock[k];
    unsigned seed = 2166136261u;
    for (const char *s = m->id; *s; s++) { seed ^= (unsigned char)*s; seed *= 16777619u; }
    seed += (unsigned)variant * 7919u;
    int cx[3], cy[3], cr[3], mn = w < h ? w : h;
    for (int i = 0; i < 3; i++) {
        seed = seed * 1103515245u + 12345u; cx[i] = right ? w / 3 + (int)(seed >> 8) % (w * 2 / 3) : (int)(seed >> 8) % w;
        seed = seed * 1103515245u + 12345u; cy[i] = (int)(seed >> 8) % h;
        seed = seed * 1103515245u + 12345u; cr[i] = mn / 5 + (int)(seed >> 8) % (mn / 3);
    }
    int band = mn / 9 + 1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t c = lerpc(m->c1, m->c0, right ? x : x + y, right ? w : w + h);
            for (int i = 0; i < 3; i++) {
                long dx = x - cx[i], dy = y - cy[i];
                long d2 = dx * dx + dy * dy, r2 = (long)cr[i] * cr[i];
                if (d2 < r2) {
                    int t = (int)(256 - d2 * 256 / r2);
                    unsigned hi = i == 1 ? 0xFFFFFF : m->c0;
                    c = lerpc(c, hi, t * (i == 1 ? 60 : 140) / 256, 256);
                }
            }
            if (((x + 2 * y) / band) % 7 == 0) c = lerpc(c, 0xFFFFFF, 18, 256);
            p[y * w + x] = c;
        }
    return p;
}

// 5x7 pixel font (A-Z, 0-9), rows top to bottom, '1' = lit. Original.
static const char *const font57[36] = {
    "01110100011000111111100011000110001", "11110100011000111110100011000111110",
    "01110100011000010000100001000101110", "11110100011000110001100011000111110",
    "11111100001000011110100001000011111", "11111100001000011110100001000010000",
    "01110100011000010111100011000101111", "10001100011000111111100011000110001",
    "01110001000010000100001000010001110", "00111000100001000010000101001001100",
    "10001100101010011000101001001010001", "10000100001000010000100001000011111",
    "10001110111010110101100011000110001", "10001110011010110011100011000110001",
    "01110100011000110001100011000101110", "11110100011000111110100001000010000",
    "01110100011000110001101011001001101", "11110100011000111110101001001010001",
    "01111100001000001110000010000111110", "11111001000010000100001000010000100",
    "10001100011000110001100011000101110", "10001100011000110001100010101000100",
    "10001100011000110101101011010101010", "10001100010101000100010101000110001",
    "10001100010101000100001000010000100", "11111000010001000100010001000011111",
    "01110100011001110101110011000101110", "00100011000010000100001000010001110",
    "01110100010000100010001000100011111", "11110000010000101110000010000111110",
    "00010001100101010010111110001000010", "11111100001111000001000011000101110",
    "00110010001000011110100011000101110", "11111000010001000100010000100001000",
    "01110100011000101110100011000101110", "01110100011000101111000010001001100",
};

// Title as a transparent pixel-font logo, at most 1280x400.
static uint32_t *make_logo(const char *title, unsigned color, int *ow, int *oh)
{
    int n = (int)strlen(title);
    int s = 1240 / (n * 6);
    if (s > 44) s = 44;
    int sh = s / 4 + 2;                             // drop shadow
    int w = n * 6 * s - s + sh + 8, h = 7 * s + sh + 8;
    uint32_t *p = calloc((size_t)w * h, 4);
    if (!p) return 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++) {
            int c = title[i];
            if (c >= 'a' && c <= 'z') c -= 32;
            int gi = c >= 'A' && c <= 'Z' ? c - 'A' : c >= '0' && c <= '9' ? 26 + c - '0' : -1;
            if (gi < 0) continue;
            for (int r = 0; r < 7; r++)
                for (int q = 0; q < 5; q++) {
                    if (font57[gi][r * 5 + q] != '1') continue;
                    int x0 = 4 + (i * 6 + q) * s + (pass ? 0 : sh), y0 = 4 + r * s + (pass ? 0 : sh);
                    for (int y = y0; y < y0 + s - 1; y++)
                        for (int x = x0; x < x0 + s - 1; x++)
                            p[y * w + x] = pass ? lerpc(0xFFFFFF, color, y, h) : 0xB0000000u;
                }
        }
    *ow = w; *oh = h;
    return p;
}

// UI_MOCK_NO_ART="3,5": those games have no card, cover or hero art (the
// console keeps a screenshot for them: m_live_art).
static int mock_no_art(int k)
{
    const char *s = getenv("UI_MOCK_NO_ART");
    for (; s && *s; s++) {
        if (atoi(s) == k && (s[0] >= '0' && s[0] <= '9')) return 1;
        while (*s && *s != ',') s++;
        if (!*s) break;
    }
    return 0;
}
static struct pin_image mock_art(int k, int kind)
{
    struct pin_image g = { 0, 0, 0 };
    if (k < 0 || k >= NMOCK || kind < 0 || kind >= PIN_ART_KINDS) return g;
    if ((kind == PIN_ART_CARD || kind == PIN_ART_COVER || kind == PIN_ART_HERO) && mock_no_art(k)) return g;
    if (!art_px[k][kind]) {
        int w = 0, h = 0;
        uint32_t *px = 0;
        const char *adir = getenv("UI_MOCK_ART_DIR");      // previews with real pictures: <k>_<kind>.bin = w, h, ARGB
        if (adir && kind != PIN_ART_LOGO) {
            char fn[512]; int hd[2];
            snprintf(fn, sizeof fn, "%s/%d_%d.bin", adir, k, kind);
            FILE *af = fopen(fn, "rb");
            if (af && fread(hd, 4, 2, af) == 2 && (px = malloc((size_t)hd[0] * hd[1] * 4)) && fread(px, 4, (size_t)hd[0] * hd[1], af) == (size_t)hd[0] * hd[1]) { w = hd[0]; h = hd[1]; }
            else { free(px); px = 0; }
            if (af) fclose(af);
        }
        if (!px) switch (kind) {
        case PIN_ART_ICON:  w = h = 512; px = make_art(k, w, h, 0, 0); break;
        case PIN_ART_HERO:  w = 1920; h = 620; px = make_art(k, w, h, 5, 1); break;
        case PIN_ART_CARD:  w = 1280; h = 720; px = make_art(k, w, h, 1, 0); break;
        case PIN_ART_COVER: if (k & 1) { w = 600; h = 900; px = make_art(k, w, h, 6, 0); } break;
        case PIN_ART_LOGO:  if (!(k & 1)) px = make_logo(mock[k].title, mock[k].c0, &w, &h); break;
        }
        if (!px) return g;
        art_px[k][kind] = px; art_w[k][kind] = w; art_h[k][kind] = h;
    }
    g.pixels = art_px[k][kind]; g.w = art_w[k][kind]; g.h = art_h[k][kind];
    return g;
}

// ---------------------------------------------------------------- card
static int card = PIN_CARD_READY;
static int mock_susp = 1;          // Neon Drift starts suspended
static int mock_card_susp = 1;     // and Tiny Dungeon has a snapshot on the card
static int mock_ll_susp;           // Lunar Lander's, once it came down from the cloud (Z:cloud)
static int mock_cloud_on;          // tour Z:cloud: Tiny Dungeon's saves changed, and it is suspended on "Bedroom" too
void ui_mock_cloud(int on) { mock_cloud_on = on; }
static uint32_t card_gen = 1, games_gen = 1;
static int job = 0;                    // 0 none, 1 format, 2 adopt
static long job_t0;
#define NINSTALLED 15                  // mock[0..14] are on the card (10 games and engines, 5 apps: one a music visualiser)
static int ngames_installed = NINSTALLED;   // format clears it

void ui_stub_cycle_card(void)
{
    static const int order[] = { PIN_CARD_NONE, PIN_CARD_FOREIGN, PIN_CARD_UNREADABLE, PIN_CARD_NEWER, PIN_CARD_ERROR, PIN_CARD_READY };
    static int i;
    card = order[i++ % 6];
    if (card == PIN_CARD_READY) ngames_installed = NINSTALLED;
    card_gen++;
    games_gen++;
}

int64_t pin_shell_time(void) { return 1796499720 + ui_time_ms() / 1000; }   /* 2026-12-05 19:42 UTC */

static void mock_adopt_tick(void);
void pin_shell_poll(void)
{
    mock_adopt_tick();
    if (job && ui_time_ms() - job_t0 > 3500) {
        if (job == 1) ngames_installed = 0;
        job = 0;
        card = PIN_CARD_READY;
        card_gen++; games_gen++;
    }
}
static int mock_inbox;                   // packages waiting in the card's inbox folder (ui_mock_inbox)
void ui_mock_inbox(int n) { mock_inbox = n; card_gen++; }
static int mock_card_state(void) { return job ? PIN_CARD_BUSY : card; }
void pin_shell_card_info(struct pin_shell_card_info *o)
{
    memset(o, 0, sizeof *o);
    o->state = mock_card_state();
    if (card == PIN_CARD_NONE) return;
    o->fs = card == PIN_CARD_UNREADABLE ? PIN_FS_NONE : PIN_FS_FAT32;
    o->size_bytes = 31914983424ull;
    o->free_bytes = card == PIN_CARD_READY ? 24100000000ull : 0;
    strcpy(o->label, card == PIN_CARD_READY ? "PINSTANT" : "NO NAME");
    if (card == PIN_CARD_READY || card == PIN_CARD_NEWER) { strcpy(o->volume_id, "6f1c2a7e-5b1d-4e0a-9a51-3d2f0c8b7e11"); o->format = card == PIN_CARD_NEWER ? 3 : 1; }
    o->read_only = card == PIN_CARD_NEWER;
    if (card == PIN_CARD_ERROR) strcpy(o->error, "Card stopped answering (CMD18 timeout)");
    if (card == PIN_CARD_UNREADABLE) strcpy(o->error, "No FAT32 or exFAT volume found");
    if (job) strcpy(o->busy_text, job == 1 ? "Formatting card..." : "Setting up card...");
    if (card == PIN_CARD_READY && !job) o->inbox_count = mock_inbox;
}
uint32_t pin_shell_card_generation(void) { return card_gen + (job ? 1000 : 0); }
int pin_shell_card_format(void)
{
    if (card == PIN_CARD_NONE || job) return -1;
    job = 1; job_t0 = ui_time_ms(); card_gen++;
    return 0;
}
int pin_shell_card_adopt(void)
{
    if (card != PIN_CARD_FOREIGN || job) return -1;
    job = 2; job_t0 = ui_time_ms(); card_gen++;
    return 0;
}
int pin_shell_job_progress(void)
{
    if (!job) return -1;
    long d = ui_time_ms() - job_t0;
    return d >= 3500 ? 1000 : (int)(d * 1000 / 3500);
}
void pin_shell_set_busy_hook(void (*hook)(void)) { (void)hook; }

static int installed_n(void)
{
    return (card == PIN_CARD_READY || card == PIN_CARD_NEWER) && !job ? ngames_installed : 0;
}
static int extra_library(void)
{
    // Host-only stress fixture; no impact on normal preview/firmware builds.
    #ifdef PINSTANT_KERNEL_FALLBACK
    return 0;
#else
    const char *v=getenv("PINSTANT_UI_LARGE_LIBRARY");
    int n=v ? atoi(v) : 0;
    return n>0 && n<=10000 && installed_n() ? n : 0;
#endif
}
// Microapp tabs (tour Z:tabs,...): three microapps with a tab of their own,
// after everything else on the card (so no other tour's indices move).
// Social on "Social", Jellyfin and DLNA sharing "Media"; Z:tabs,many adds
// five more tabs (the top bar's overflow), Z:tabs,rm,<id> uninstalls one.
static const struct { const char *id, *title, *creator, *desc, *colours, *manifest; } mtab[] = {
    { "org.pinstant.micro.social", "Social", "Pinstant", "Your friends from the store: who is online and what they are playing, friend requests and chat.",
      "dev.pinstant.timer", "{\"id\": \"org.pinstant.micro.social\", \"title\": \"Social\", \"presentation\": \"micro\", "
      "\"tab\": {\"id\": \"social\", \"title\": \"Social\", \"icon\": \"users\"}, \"hide_from_apps\": true}" },
    { "org.pinstant.jellyfin", "Jellyfin Music", "madninja", "Listen to the music on your Jellyfin server, and keep listening in the background.",
      "dev.lumen.photoframe", "{\"id\": \"org.pinstant.jellyfin\", \"description\": \"a \\\"tab\\\": {\\\"id\\\": \\\"nope\\\"} in a string\", "
      "\"tab\": {\"id\": \"media\", \"title\": \"Media\", \"icon\": \"play\"}, \"hide_from_apps\": true, \"tags\": [\"music\", {\"x\": [1, 2.5e3, null]}]}" },
    { "org.pinstant.dlna", "DLNA Music", "madninja", "Browse music on your LAN's DLNA / UPnP servers and keep listening in the background.",
      "dev.lumen.radiowaves", "{\"id\": \"org.pinstant.dlna\", \"tab\": {\"id\": \"media\", \"title\": \"Music & video\", \"icon\": \"play\"}, \"hide_from_apps\": true}" },
    // Z:tabs,many
    { "dev.test.weather", "Weather", "Test", "Forecasts.", "dev.pinstant.calculator", "{\"tab\": {\"id\": \"weather\", \"title\": \"Weather\"}}" },
    { "dev.test.news", "Newsroom", "Test", "Headlines.", "dev.pinstant.calculator", "{\"tab\": {\"id\": \"news\", \"title\": \"News\"}, \"hide_from_apps\": true}" },
    { "dev.test.podcasts", "Podcasts", "Test", "Shows.", "dev.pinstant.calculator", "{\"tab\": {\"id\": \"podcasts\", \"title\": \"Podcasts\"}, \"hide_from_apps\": true}" },
    { "dev.test.clocks", "World Clocks", "Test", "Time zones.", "dev.pinstant.calculator", "{\"tab\": {\"id\": \"clocks\", \"title\": \"Clocks\", \"icon\": \"clock\"}, \"hide_from_apps\": true}" },
    { "dev.test.photos", "Photos", "Test", "Albums.", "dev.pinstant.calculator", "{\"tab\": {\"id\": \"photos\", \"title\": \"Photos\", \"icon\": \"camera\"}, \"hide_from_apps\": true}" },
    { "dev.test.broken", "Broken Tab", "Test", "A tab id that isn't allowed: no tab, stays on Apps.", "dev.pinstant.calculator", "{\"tab\": {\"id\": \"Bad Id!\"}, \"hide_from_apps\": true}" },
};
#define NMTAB ((int)(sizeof mtab / sizeof mtab[0]))
static int find(const char *id);
static int mini_only;
static unsigned mtab_on;                    // bit k: mtab[k] installed
static int mtab_n(void) { int n = 0; if (installed_n()) for (int k = 0; k < NMTAB; k++) n += (mtab_on >> k) & 1; return n; }
static int mtab_at(int i)                   // app index -> mtab[], -1 not one
{
    i -= installed_n() + extra_library();
    if (i < 0 || !installed_n()) return -1;
    for (int k = 0; k < NMTAB; k++) if (((mtab_on >> k) & 1) && i-- == 0) return k;
    return -1;
}
static int mtab_find(const char *id)
{
    for (int k = 0; k < NMTAB; k++) if (((mtab_on >> k) & 1) && !strcmp(mtab[k].id, id)) return k;
    return -1;
}
void ui_mock_tabs(const char *cmd)
{
    if (!strcmp(cmd, "mini")) { mini_only = 1; mtab_on = 7u; }
    else if (!strcmp(cmd, "on")) mtab_on |= 7u;
    else if (!strcmp(cmd, "off")) { mini_only = 0; mtab_on = 0; }
    else if (!strcmp(cmd, "many")) mtab_on = (1u << NMTAB) - 1;
    else if (!strncmp(cmd, "rm,", 3)) { int k = mtab_find(cmd + 3); if (k >= 0) mtab_on &= ~(1u << k); }
    games_gen++;
}
int pin_shell_app_count(void) { return installed_n()+extra_library()+mtab_n(); }

static const struct { const char *f, *name, *lname, *maker, *desc; int kind, year, gen; } mfmt[] = {
    { "nes", "NES", "Nintendo Entertainment System", "Nintendo", "The 8-bit home console that brought arcade games home.", PIN_FORMAT_SYSTEM, 1983, 3 },
    { "a2600", "Atari 2600", "Atari 2600", "Atari", "The cartridge console that started home video gaming.", PIN_FORMAT_SYSTEM, 1977, 2 },
    { "zmachine", "Z-machine", "Z-machine", "", "Interactive fiction: text adventures.", PIN_FORMAT_RUNTIME, 0, 0 },
};
#define NMFMT 3
static int mfmt_i(const char *f) { for (int i = 0; i < NMFMT; i++) if (f && !strcmp(mfmt[i].f, f)) return i; return -1; }
static const char *fmt_name(const char *f) { int i = mfmt_i(f); return i >= 0 ? mfmt[i].name : f ? f : ""; }
static int is_engine(int k) { return mock[k].type && !strcmp(mock[k].type, "engine"); }
static int fmt_default[NMFMT];        // per mfmt[]: index among the installed engines
static int fmt_slot(const char *f) { int i = mfmt_i(f); return i < 0 ? 0 : i; }
// Installed engines for format f, in mock order; returns the count.
static char mock_engine_gone[33];       // ui_mock_engine_gone(format): no engine for it is installed
void ui_mock_engine_gone(const char *f) { snprintf(mock_engine_gone, sizeof mock_engine_gone, "%s", f); games_gen++; }
static int engines_for(const char *f, int *ks)
{
    int n = 0;
    if (mock_engine_gone[0] && !strcmp(mock_engine_gone, f)) return 0;
    for (int k = 0; k < installed_n(); k++)
        if (is_engine(k) && !strcmp(mock[k].format, f)) ks[n++] = k;
    return n;
}
static const char *default_engine_name(const char *f)
{
    int ks[8], n = engines_for(f, ks);
    if (!n) return "";
    int d = fmt_default[fmt_slot(f)];
    return mock[ks[d < n ? d : 0]].title;
}
int pin_shell_format_count(void)
{
    int ks[8], n = 0;
    for (int j = 0; j < NMFMT; j++) n += engines_for(mfmt[j].f, ks) > 0;
    return n;
}
int pin_shell_format_get(int i, struct pin_format_info *o)
{
    for (int j = 0; j < NMFMT; j++) {
        int ks[8], n = engines_for(mfmt[j].f, ks);
        if (!n || i-- > 0) continue;
        memset(o, 0, sizeof *o);
        strcpy(o->format, mfmt[j].f);
        strcpy(o->name, mfmt[j].name);
        o->n_engines = n;
        for (int e = 0; e < n; e++) {
            strcpy(o->engines[e].id, mock[ks[e]].id);
            strcpy(o->engines[e].name, mock[ks[e]].title);
            snprintf(o->engines[e].version_name, sizeof o->engines[e].version_name, "1.%d", mock[ks[e]].version);
        }
        o->default_engine = fmt_default[j] < n ? fmt_default[j] : 0;
        return 0;
    }
    return -1;
}
static char pinned_cart[65], pinned_engine[65];
int pin_shell_game_set_engine(const char *id, const char *engine)
{
    snprintf(pinned_cart, sizeof pinned_cart, "%s", id);
    snprintf(pinned_engine, sizeof pinned_engine, "%s", engine);
    games_gen++;
    return 0;
}
static void mock_engine(struct pin_app_info *o)
{
    int ks[8], n = engines_for(o->format, ks);
    if (!n) return;
    int d = fmt_default[fmt_slot(o->format)];
    if (d >= n) d = 0;
    if (!strcmp(o->id, pinned_cart))
        for (int i = 0; i < n; i++) if (!strcmp(mock[ks[i]].id, pinned_engine)) {
            d = i; o->engine_pinned = 1;
        }
    strcpy(o->engine_id, mock[ks[d]].id);
    strcpy(o->engine_name, mock[ks[d]].title);
}
int pin_shell_format_set_default(const char *f, const char *engine_id)
{
    int ks[8], n = engines_for(f, ks);
    for (int e = 0; e < n; e++)
        if (!strcmp(mock[ks[e]].id, engine_id)) { fmt_default[fmt_slot(f)] = e; games_gen++; return 0; }
    return -1;
}
// ---- systems + tags (0.5)
static int sys_list(int *js)
{
    int n = 0, ks[8];
    for (int j = 0; j < NMFMT; j++) if (mfmt[j].kind == PIN_FORMAT_SYSTEM && engines_for(mfmt[j].f, ks)) js[n++] = j;
    return n;
}
int pin_shell_system_count(void) { int js[NMFMT]; return sys_list(js); }
static int installed_game(int k)     // an installed game the dashboard may show (engine present)
{
    if (k < 0 || k >= installed_n() || is_engine(k)) return 0;
    int ks[8];
    return !mock[k].format || engines_for(mock[k].format, ks) > 0;
}
int pin_shell_system_get(int i, struct pin_system_info *o)
{
    int js[NMFMT], n = sys_list(js);
    if (i < 0 || i >= n) return -1;
    int j = js[i];
    memset(o, 0, sizeof *o);
    strcpy(o->format, mfmt[j].f);
    strcpy(o->name, mfmt[j].lname);
    strcpy(o->short_name, mfmt[j].name);
    strcpy(o->maker, mfmt[j].maker);
    o->year = mfmt[j].year;
    o->generation = mfmt[j].gen;
    strcpy(o->description, mfmt[j].desc);
    strcpy(o->engine_name, default_engine_name(mfmt[j].f));
    for (int k = 0; k < installed_n(); k++) o->n_games += installed_game(k) && mock[k].format && !strcmp(mock[k].format, mfmt[j].f);
    return 0;
}
// System art comes from the default engine's package: here, the first engine's mock art.
#ifdef UI_MOCK_ICON_DIR
// Host preview only: a system's icon is the design system's flat master
// (design/pinstant-ds/system-icons), as an engine package ships it; the
// unknown-system cartridge for a system without its own.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO_FAILURE_STRINGS
#include "../lib/stb_image.h"
static struct pin_image mock_sys_icon(const char *f)
{
    static struct { char f[16]; struct pin_image im; } c[8];
    static int n;
    for (int i = 0; i < n; i++) if (!strcmp(c[i].f, f)) return c[i].im;
    const char *nm = !strcmp(f, "a2600") ? "atari2600" : !strcmp(f, "gb") ? "gb" : !strcmp(f, "gbc") ? "gbc" : "unknown";
    char p[512];
    snprintf(p, sizeof p, "%s/%s.png", UI_MOCK_ICON_DIR, nm);
    int w, h, ch;
    unsigned char *d = stbi_load(p, &w, &h, &ch, 4);
    struct pin_image im = { 0, 0, 0 };
    if (d) {
        uint32_t *px = malloc((size_t)w * h * 4);
        for (int k = 0; px && k < w * h; k++)
            px[k] = (uint32_t)d[4*k+3] << 24 | (uint32_t)d[4*k] << 16 | (uint32_t)d[4*k+1] << 8 | d[4*k+2];
        stbi_image_free(d);
        if (px) { im.pixels = px; im.w = w; im.h = h; }
    }
    if (n < 8) { snprintf(c[n].f, sizeof c[n].f, "%s", f); c[n++].im = im; }
    return im;
}
#endif
struct pin_image pin_shell_provider_art(const char *format, const char *engine, int kind)
{
    (void)format; (void)engine; (void)kind;
    return (struct pin_image){ 0, 0, 0 };
}
struct pin_image pin_shell_system_art(int i, int kind)
{
    int js[NMFMT], n = sys_list(js), ks[8];
    struct pin_image g = { 0, 0, 0 };
    if (i < 0 || i >= n || !engines_for(mfmt[js[i]].f, ks)) return g;
    if (kind == PIN_ART_LOGO) {
        static struct pin_image logos[NMFMT];
        struct pin_image *logo = &logos[js[i]];
        if (!logo->pixels) logo->pixels = make_logo(mfmt[js[i]].name, 0xFFFFFF, &logo->w, &logo->h);
        return *logo;
    }
#ifdef UI_MOCK_ICON_DIR
    if (kind == PIN_ART_ICON) return mock_sys_icon(mfmt[js[i]].f);
#endif
    return mock_art(ks[0], kind);
}
int pin_shell_app_tags(int i, char (*t)[33], int max)
{
    if (i < 0 || i >= installed_n()) return 0;
    const mock_t *m = &mock[i];
    int n = 0;
    for (const char *p = m->tags; p && *p; ) {
        const char *e = strchr(p, ',');
        int l = e ? (int)(e - p) : (int)strlen(p);
        if (n < max) snprintf(t[n], 33, "%.*s", l, p);
        n++;
        p = e ? e + 1 : 0;
    }
    int emu = m->format && mfmt[fmt_slot(m->format)].kind == PIN_FORMAT_SYSTEM;
    if (!m->format || emu) { if (n < max) strcpy(t[n], emu ? "emulated" : "native"); n++; }
    return n;
}
int pin_shell_app_has_tag(int i, const char *tag)
{
    char t[16][33];
    int n = pin_shell_app_tags(i, t, 16);
    for (int k = 0; k < n && k < 16; k++) if (!strcmp(t[k], tag)) return 1;
    return 0;
}
static int all_tags(char (*out)[33], int max)
{
    int n = 0;
    for (int k = 0; k < installed_n(); k++) {
        if (!installed_game(k)) continue;
        char t[16][33];
        int c = pin_shell_app_tags(k, t, 16);
        for (int a = 0; a < c && a < 16; a++) {
            int dup = 0;
            for (int b = 0; b < n; b++) if (!strcmp(out[b], t[a])) dup = 1;
            if (!dup && n < max) strcpy(out[n++], t[a]);
        }
    }
    for (int a = 1; a < n; a++)                   // sorted
        for (int b = a; b > 0 && strcmp(out[b], out[b - 1]) < 0; b--) {
            char x[33]; strcpy(x, out[b]); strcpy(out[b], out[b - 1]); strcpy(out[b - 1], x);
        }
    return n;
}
int pin_shell_tag_count(void) { char t[32][33]; return all_tags(t, 32); }
int pin_shell_tag_get(int i, char *tag, int n)
{
    char t[32][33];
    int c = all_tags(t, 32);
    if (i < 0 || i >= c) return -1;
    snprintf(tag, (size_t)n, "%s", t[i]);
    return 0;
}
int pin_shell_apps_filter(const char *sf, const char *tag, int *idx, int max)
{
    int n = 0;
    for (int k = 0; k < installed_n(); k++) {
        if (!installed_game(k)) continue;
        if (sf && sf[0] && (!mock[k].format || strcmp(mock[k].format, sf))) continue;
        if (tag && tag[0] && !pin_shell_app_has_tag(k, tag)) continue;
        if (n < max) idx[n] = k;
        n++;
    }
    return n;
}
// ui_mock_engine_delay(ms): the store takes this long to answer the first
// question about a format (1 = loading meanwhile), as the real lookup does.
static int eng_delay_ms;
static long eng_asked_t = -1;
void ui_mock_engine_delay(int ms) { eng_delay_ms = ms; eng_asked_t = -1; }
int pin_shell_store_engine_for(const char *f, char *id, int n)
{
    if (eng_delay_ms) {
        if (eng_asked_t < 0) eng_asked_t = ui_time_ms();
        if (ui_time_ms() - eng_asked_t < eng_delay_ms) { if (n > 0) id[0] = 0; return 1; }
    }
    for (int k = 0; k < NMOCK; k++)
        if (is_engine(k) && !strcmp(mock[k].format, f)) { snprintf(id, (size_t)n, "%s", mock[k].id); return 0; }
    if (n > 0) id[0] = 0;
    return -1;
}
int pin_shell_app_get(int i, struct pin_app_info *o)
{
    int mk = mtab_at(i);
    if (mk >= 0) {
        memset(o, 0, sizeof *o);
        strcpy(o->id, mtab[mk].id); strcpy(o->title, mtab[mk].title); strcpy(o->type, "app");
        strcpy(o->creator_id, "test"); strcpy(o->creator_name, mtab[mk].creator);
        strcpy(o->category, "Utilities"); strcpy(o->version_name, "1.0.0");
        snprintf(o->description, sizeof o->description, "%s", mtab[mk].desc);
        o->version = 1; o->playable = 1; o->sdk_api = 1; o->size_bytes = 3u << 20;
        return 0;
    }
    if (i >= installed_n() && i < installed_n() + extra_library()) {
        memset(o,0,sizeof *o);
        snprintf(o->id,sizeof o->id,"test.library.game%05d",i);
        snprintf(o->title,sizeof o->title,"Library test %05d",i);
        strcpy(o->type,"game"); strcpy(o->category,"Arcade");
        o->version=1; o->playable=1; o->sdk_api=1;
        if (getenv("PINSTANT_UI_MOCK_CARTS")) {   // the library's extra entries as carts (Carts rows, a system's page)
            static const char *w1[] = { "Moon", "Pixel", "Turbo", "Castle", "Neon", "Rocket", "Shadow", "Crystal" };
            static const char *w2[] = { "Quest", "Racer", "Blaster", "Escape", "Garden", "Drift", "Tower" };
            static const char *cat[] = { "Arcade", "Puzzle", "Platformer" };
            int k = i - installed_n(), f = k % 2;
            strcpy(o->format, f ? "a2600" : "nes");
            strcpy(o->format_name, fmt_name(o->format));
            mock_engine(o);
            snprintf(o->title, sizeof o->title, "%s %s %d", w1[(k * 5) % 8], w2[(k * 3) % 7], k + 1);
            strcpy(o->category, cat[k % 3]);
            o->size_bytes = (uint64_t)(64 + (k * 37) % 512) * 1024;
            o->last_played = k % 3 == 0 ? 1765000000 + k * 3600 : 0;
        }
        return 0;
    }
    if (i < 0 || i >= installed_n()) return -1;
    const mock_t *m = &mock[i];
    memset(o, 0, sizeof *o);
    strcpy(o->id, m->id);
    strcpy(o->title, m->title);
    strcpy(o->type, m->type ? m->type : "game");
    if (m->format && !is_engine(i)) {
        strcpy(o->format, m->format);
        strcpy(o->format_name, fmt_name(m->format));
        mock_engine(o);
    }
    if (is_engine(i)) snprintf(o->provides, sizeof o->provides, "%s", m->format);
    o->version = mock_version[i]?mock_version[i]:m->version;
    snprintf(o->version_name, sizeof o->version_name, "1.%d", m->version);
    strcpy(o->creator_id, m->creator_id);
    strcpy(o->creator_name, m->creator);
    strcpy(o->category, m->category);
    strcpy(o->age_system, "PEGI");
    o->age_value = m->age;
    strncpy(o->description, m->desc, sizeof o->description - 1);
    o->n_links = 1;
    strcpy(o->links[0].type, "source");
    snprintf(o->links[0].url, sizeof o->links[0].url, "https://github.com/example/%s", m->creator_id);
    o->size_bytes = (uint64_t)m->size_mb << 20;
    o->last_played = m->last_played;
    o->duo = !strcmp(m->id, "com.idsoftware.quake") || !strcmp(m->id, "dev.homebrew.lunarlander");
    o->sdk_api = 1;
    o->playable = 1;
    return 0;
}
uint64_t pin_shell_app_art_revision(int i, int kind)
{
    struct pin_app_info a;
    if (pin_shell_app_get(i,&a)) return 0;
    return ((uint64_t)(uint32_t)a.version << 32) | (uint32_t)(kind + 1);
}
struct pin_image pin_shell_app_art(int i, int kind)
{
    struct pin_image g = { 0, 0, 0 };
    if (mtab_at(i) >= 0) { int c = find(mtab[mtab_at(i)].colours); return mock_art(c >= 0 ? c : 0, kind); }
    return i < 0 || i >= pin_shell_app_count() ? g : mock_art(i<installed_n()?i:0, kind);
}
uint32_t pin_shell_apps_generation(void) { return games_gen; }
static char launch_err[64];
static int debug_launch_calls,debug_resume_calls,debug_quit_calls;
static char debug_last_id[65];
void ui_mock_debug_calls(int *launch,int *resume,int *quit,char id[65]){*launch=debug_launch_calls;*resume=debug_resume_calls;*quit=debug_quit_calls;snprintf(id,65,"%s",debug_last_id);}

extern int ui_stay;                      // ui.h (included further down)
extern void (*ui_stay_returned)(void);
void ui_live_returned(const char *id);
static char mock_stay_id[65];
static void mock_stay_back(void) { if (mock_stay_id[0]) ui_live_returned(mock_stay_id); }
void ui_mock_stay(int on) { ui_stay = on; ui_stay_returned = on ? mock_stay_back : 0; }
int pin_shell_launch(const char *id)
{
    debug_launch_calls++;snprintf(debug_last_id,sizeof debug_last_id,"%s",id);
    if (mock_susp && !strcmp(id, "dev.pinstant.blockdrop")) return -24;   // Neon Drift can't be suspended
    for (int i = 0; i < installed_n(); i++)          // apps: a modal app ran and was closed
        if (!strcmp(mock[i].id, id) && mock[i].type && !strcmp(mock[i].type, "app")) return 0;
    if (mtab_find(id) >= 0) return 0;                // a tab's microapp: it ran over the dashboard and was closed
    if (ui_stay) {                                   // resident: the game "ran" and was put away; we are still here
        snprintf(mock_stay_id, sizeof mock_stay_id, "%s", id);
        return 1;
    }
    snprintf(launch_err, sizeof launch_err, "Mock data: %s can't really start", id);
    return -1;
}
const char *pin_shell_launch_error(void) { return launch_err; }

// ---------------------------------------------------------------- storage (rc7 apps.manage), for ui_storage
// Card and system key; only the card takes installs (as on the console
// today). Uninstalling the suspended game or an engine a game uses is refused,
// with the kernel's kind of reason.
#include "ui.h"
#include "ui_gfx.h"

static int m_app_tab(const char *id, ui_app_tab_t *out)
{
    int k = installed_n() ? mtab_find(id) : -1;
    if (k < 0) { memset(out, 0, sizeof *out); return 0; }
    if (mini_only) {
        const char *mini = "{\"presentation\":\"micro\",\"minidash_tab\":{\"id\":\"media\",\"compact\":true},\"hide_from_apps\":true}";
        return ui_app_tab_parse(mini, strlen(mini), out);
    }
    return ui_app_tab_parse(mtab[k].manifest, strlen(mtab[k].manifest), out);
}
static long sto_t0 = -1;
static int sto_state;
static char sto_text[48], sto_err[64];
static int m_device(int i, ui_storage_dev_t *o)
{
    if (i > 1) return -1;
    memset(o, 0, sizeof *o);
    o->kind = i; o->present = 1; o->can_install = i == 0;
    o->size_bytes = i ? 31914983424ull : 31890452480ull;
    o->free_bytes = i ? 30064771072ull : 24051816857ull;
    snprintf(o->label, sizeof o->label, i ? "System key" : "Game card");
    return 0;
}
static int m_slot(const char *id) { for (int i = 0; i < installed_n(); i++) if (!strcmp(mock[i].id, id)) return i; return -1; }
static int m_usage(const char *id, ui_app_usage_t *u)
{
    int i = m_slot(id);
    if (i < 0) return -1;
    memset(u, 0, sizeof *u);
    u->app_bytes = (unsigned long long)mock[i].size_mb << 20;
    if (!mock[i].type || !strcmp(mock[i].type, "game")) u->save_bytes = 96ull << 10;
    if (i == 2 && mock_susp) u->suspend_bytes = 41ull << 20;
    return 0;
}
static int m_job_start(const char *what, const char *id)
{
    if (sto_state == 1) { snprintf(sto_err, sizeof sto_err, "Another job is running"); return -1; }
    int i = m_slot(id);
    snprintf(sto_text, sizeof sto_text, "%s %s", what, i >= 0 ? mock[i].title : id);
    sto_err[0] = 0; sto_state = 1; sto_t0 = ui_time_ms();
    return 0;
}
static int m_uninstall(const char *id, int keep)
{
    (void)keep;
    int i = m_slot(id);
    if (i < 0) return -1;
    if (i == 2 && mock_susp) { sto_state = 3; snprintf(sto_err, sizeof sto_err, "%s is suspended", mock[i].title); return -1; }
    if (mock[i].type && !strcmp(mock[i].type, "engine"))
        for (int g = 0; g < installed_n(); g++)
            if (mock[g].format && !is_engine(g) && strstr(mock[i].format, mock[g].format)) {
                sto_state = 3; snprintf(sto_err, sizeof sto_err, "%s uses this engine", mock[g].title); return -1;
            }
    return m_job_start("Uninstalling", id);
}
static int m_move(const char *id, int d) { (void)id; (void)d; return -1; }
static int m_clear_saves(const char *id) { int i = m_slot(id); return i == 2 && mock_susp ? -1 : 0; }
static int m_clear_suspend(const char *id) { int i = m_slot(id); if (i == 2 && mock_susp) { mock_susp = 0; return 0; } if (!strcmp(id, "dev.pinstant.tinydungeon") && mock_card_susp) { mock_card_susp = 0; return 0; } return -1; }
static int m_job(ui_job_t *o)
{
    memset(o, 0, sizeof *o);
    if (sto_state == 1 && ui_time_ms() - sto_t0 >= 1500) sto_state = 2;
    o->state = sto_state;
    o->progress = sto_state == 1 ? (int)((ui_time_ms() - sto_t0) * 1000 / 1500) : sto_state == 2 ? 1000 : -1;
    snprintf(o->text, sizeof o->text, "%s", sto_text);
    snprintf(o->error, sizeof o->error, "%s", sto_err);
    return 0;
}
static const ui_storage_t m_storage = { m_device, m_usage, m_uninstall, m_move, m_clear_saves, m_clear_suspend, m_job };
static int m_quit_ok(const char *id) { snprintf(launch_err, sizeof launch_err, "Mock data: %s can't really start", id); return -1; }
// Suspended games: mock[2] held in RAM (it can't go to the card), Tiny
// Dungeon on the card. Continuing Tiny Dungeon asks to quit mock[2] first.

static int mock_live;               // Z:live: 0 off, 1 stills, 2 stills + the frozen game's frame as a plane
// How often the UI read the two lists the kernel and the library take from
// the card (a dropped frame each on hardware): ui_mock_scans().
static int mock_scans[2];
void ui_mock_scans(int *susp, int *conflicts) { *susp = mock_scans[0]; *conflicts = mock_scans[1]; }
// A lazy shell (UI_HOST_CLOUD_LAZY, default on): the conflicts' card read is a
// worker's (mock_worker_reads), answered 120 ms later; conflicts then reads memory.
static int mock_cl_lazy = -1, mock_worker_reads;
static long mock_rescan_t;
static unsigned mock_scan_gen;
static int cl_lazy(void) { if (mock_cl_lazy < 0) { const char *e = getenv("UI_HOST_CLOUD_LAZY"); mock_cl_lazy = !e || atoi(e); } return mock_cl_lazy; }
void ui_mock_worker_reads(int *n) { *n = mock_worker_reads; }
static int mock_ram_saves_changed;
void ui_mock_ram_saves_changed(int on) { mock_ram_saves_changed = on; }
static int m_susp_list_raw(ui_susp_t *o, int max);
static int m_susp_list(ui_susp_t *o, int max)
{
    mock_scans[0]++;
    int n = m_susp_list_raw(o, max);
    for (int i = 0; i < n; i++) o[i].has_still = mock_live != 0;
    return n;
}
static int m_susp_list_raw(ui_susp_t *o, int max)
{
    int n = 0;
    if (mock_susp && n < max) { memset(&o[n], 0, sizeof o[n]); strcpy(o[n].id, mock[2].id); o[n].in_ram = 1; o[n].created_us = 1765000000000000LL;
                                o[n].saves_changed = mock_ram_saves_changed; n++; }   // as the kernel reports it after a resume from the card
    if (mock_card_susp && n < max) { memset(&o[n], 0, sizeof o[n]); strcpy(o[n].id, "dev.pinstant.tinydungeon"); o[n].bytes = 12ull << 20; o[n].created_us = 1764990000000000LL;
                                     o[n].saves_changed = mock_cloud_on; n++; }   // Z:cloud: its saves changed since (played elsewhere)
    if (mock_ll_susp && n < max) { memset(&o[n], 0, sizeof o[n]); strcpy(o[n].id, "dev.homebrew.lunarlander"); o[n].bytes = 9ull << 20;
                                   o[n].created_us = 1796498200000000LL; n++; }
    return n;
}
static int m_resume_id(const char *id)
{
    debug_resume_calls++;snprintf(debug_last_id,sizeof debug_last_id,"%s",id);
    if (mock_susp && strcmp(id, mock[2].id)) return UI_E_NOSUSPEND;
    if (ui_stay && !strcmp(id, mock[2].id)) { snprintf(mock_stay_id, sizeof mock_stay_id, "%s", id); return 1; }   // resident: it ran, was put away again, and we are still here
    if (!strcmp(id, mock[2].id)) mock_susp = 0;
    else if (!strcmp(id, "dev.pinstant.tinydungeon")) mock_card_susp = 0;
    else if (!strcmp(id, "dev.homebrew.lunarlander") && mock_ll_susp) mock_ll_susp = 0;
    else return -1;
    return 0;                                       // (it "ran" and came back)
}
static int m_to_card(void) { return mock_susp ? UI_E_NOSUSPEND : -2; }
static int m_susp_del(const char *id)
{
    if (!strcmp(id, mock[2].id) && mock_susp) { mock_susp = 0; return 0; }
    if (!strcmp(id, "dev.pinstant.tinydungeon") && mock_card_susp) { mock_card_susp = 0; return 0; }
    return -4;
}
// The kernel's worker request (UI_HOST_CLOUD_LAZY on, as the cloud's): the
// list is read by a "worker" (counted apart from the frame's reads).
static int m_susp_list_worker(ui_susp_t *o, int max)
{
    if (!cl_lazy()) return UI_E_NOWORKER;
    mock_worker_reads++;
    int n = m_susp_list_raw(o, max);
    for (int i = 0; i < n; i++) o[i].has_still = mock_live != 0;
    return n;
}
static const ui_susp_calls_t m_susp = { m_susp_list, m_resume_id, m_to_card, m_susp_del, m_susp_list_worker };

// Cloud suspends: Tiny Dungeon was also suspended on "Bedroom" (a conflict);
// Lunar Lander was suspended on "Bedroom" 25 min ago (Home offers it), Space
// Lanes there with a newer version, Block Drop from this console. Each op
// takes about 1.5 s.
static int mock_conflict = 1;            // with Z:cloud
static long mock_cl_t;                   // op started (ms), 0 = none
static int mock_cl_op;
static char mock_cl_id[72];
static int mock_cl_keep;
static int mock_ll_cloud = 1;            // Lunar Lander's is in the cloud (and not on the card yet)
static char mock_name[64] = "Living room";
static int m_cloud_conflicts(ui_cloud_conflict_t *o, int max)
{
    if (!cl_lazy()) mock_scans[1]++;
    if (!mock_cloud_on || !mock_conflict || !mock_card_susp || max < 1) return 0;
    memset(o, 0, sizeof *o);
    strcpy(o->id, "dev.pinstant.tinydungeon"); strcpy(o->title, "Tiny Dungeon");
    o->here_created = 1764990000; snprintf(o->here_name, sizeof o->here_name, "%s", mock_name);
    o->cloud_created = 1796490000; strcpy(o->cloud_name, "Bedroom");
    return 1;
}
static int m_cloud_start(int op, const char *id)
{
    if (mock_cl_t && ui_time_ms() - mock_cl_t < 1500) return -1;
    mock_cl_t = ui_time_ms() | 1; mock_cl_op = op;
    snprintf(mock_cl_id, sizeof mock_cl_id, "%s", id);
    return 0;
}
static int m_cloud_resolve(const char *id, int keep)
{
    if (strcmp(id, "dev.pinstant.tinydungeon")) return -1;
    mock_cl_keep = keep;
    return m_cloud_start(keep == UI_CLOUD_KEEP_HERE ? UI_CLOUD_OP_UPLOAD : UI_CLOUD_OP_DOWNLOAD, id);
}
static void m_cloud_info(ui_cloud_info_t *o)
{
    memset(o, 0, sizeof *o);
    if (!mock_cl_t) return;
    snprintf(o->id, sizeof o->id, "%s", mock_cl_id);
    o->op = mock_cl_op;
    long el = ui_time_ms() - mock_cl_t;
    if (el < 1500) {
        o->state = UI_CLOUD_BUSY; o->progress = (int)(el * 1000 / 1500);
        o->saves = mock_cl_op == UI_CLOUD_OP_DOWNLOAD && el < 500;           // the saves sync first
        return;
    }
    o->state = UI_CLOUD_DONE; o->progress = 1000;
    if (!strcmp(mock_cl_id, "dev.pinstant.tinydungeon")) mock_conflict = 0;
    if (!strcmp(mock_cl_id, "dev.homebrew.lunarlander") && mock_ll_cloud) {
        mock_ll_cloud = 0;
        if (mock_cl_op == UI_CLOUD_OP_DOWNLOAD) mock_ll_susp = 1;      // on the card now
    }
}
static int m_cloud_refresh(void) { return mock_cloud_on ? m_cloud_start(UI_CLOUD_OP_LIST, "") : -1; }
static int m_cloud_list(ui_cloud_entry_t *o, int max)
{
    if (!mock_cloud_on) return -1;
    int n = 0;
    if (mock_ll_cloud && n < max) {
        memset(&o[n], 0, sizeof o[n]);
        strcpy(o[n].id, "dev.homebrew.lunarlander"); strcpy(o[n].title, "Lunar Lander"); strcpy(o[n].device, "Bedroom");
        o[n].created = 1796498200; o[n].game_version = 1; o[n].same_kernel = 1; n++;
    }
    if (n < max) {
        memset(&o[n], 0, sizeof o[n]);
        strcpy(o[n].id, "dev.homebrew.spacelanes"); strcpy(o[n].title, "Space Lanes"); strcpy(o[n].device, "Bedroom");
        o[n].created = 1796400000; o[n].game_version = 3; o[n].same_kernel = -1; n++;   // this card has version 2
    }
    if (n < max) {
        memset(&o[n], 0, sizeof o[n]);
        strcpy(o[n].id, "dev.pinstant.blockdrop"); strcpy(o[n].title, "Block Drop"); snprintf(o[n].device, sizeof o[n].device, "%s", mock_name);
        o[n].created = 1796300000; o[n].game_version = 3; o[n].same_kernel = 1; o[n].from_here = 1; o[n].synced = 1; n++;
    }
    return n;
}
static int m_cloud_download(const char *id) { return strcmp(id, "dev.homebrew.lunarlander") ? -1 : m_cloud_start(UI_CLOUD_OP_DOWNLOAD, id); }
static int m_cloud_remove(const char *id) { return strcmp(id, "dev.homebrew.lunarlander") ? -1 : m_cloud_start(UI_CLOUD_OP_DELETE, id); }
static void m_cloud_cancel(void) { mock_cl_t = 0; }
static const char *m_cloud_name(void) { return mock_name; }
static int m_cloud_set_name(const char *nm) { if (!nm[0] || strlen(nm) >= sizeof mock_name) return -1; snprintf(mock_name, sizeof mock_name, "%s", nm); return 0; }
static void m_cloud_auto(int on) { (void)on; }
static int m_cloud_rescan(void)
{
    if (!cl_lazy()) return 0;
    if (!mock_rescan_t) { mock_rescan_t = ui_time_ms() | 1; mock_worker_reads++; }
    return 1;
}
static unsigned m_cloud_scan_gen(void)
{
    if (mock_rescan_t && ui_time_ms() - mock_rescan_t >= 120) { mock_rescan_t = 0; mock_scan_gen++; }
    return mock_scan_gen;
}
static const ui_cloud_t m_cloud = { m_cloud_conflicts, m_cloud_resolve, m_cloud_info, m_cloud_refresh, m_cloud_list,
                                    m_cloud_download, m_cloud_remove, m_cloud_cancel, m_cloud_name, m_cloud_set_name, m_cloud_auto,
                                    m_cloud_rescan, m_cloud_scan_gen };
// Theme pictures: two made-up "photos" (soft colour blobs), as if sent from a phone.
extern int (*ui_bg_list)(char (*names)[48], int max);
extern uint32_t *(*ui_bg_load)(const char *name, int *w, int *h);
static int m_bg_list(char (*names)[48], int max)
{
    static const char *n[] = { "bg-aurora.jpg", "bg-dunes.jpg" };
    int k = 0;
    for (; k < 2 && k < max; k++) snprintf(names[k], 48, "%s", n[k]);
    return k;
}
static long long m_app_time(const char *id)             // installed: a made-up install time per game
{
    unsigned h = 2166136261u;
    for (const char *p = id; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    return 1764000000LL + (long long)(h % 2000000u);
}
static uint32_t *m_bg_load(const char *name, int *w, int *h)
{
#ifdef UI_MOCK_ICON_DIR
    if (!strcmp(name, UI_BG_BUILTIN)) {
        size_t bn = 0;
        const unsigned char *bd = ui_bg_builtin(&bn);
        int ch;
        unsigned char *d = stbi_load_from_memory(bd, (int)bn, w, h, &ch, 4);
        if (!d) return 0;
        uint32_t *px = malloc((size_t)*w * *h * 4);
        for (int k = 0; px && k < *w * *h; k++)
            px[k] = 0xFF000000u | (uint32_t)d[4*k] << 16 | (uint32_t)d[4*k+1] << 8 | d[4*k+2];
        stbi_image_free(d);
        return px;
    }
#endif
    int dunes = strstr(name, "dunes") != 0, W = 1600, H = 1000;   // not 16:9, so the crop shows
    uint32_t *p = malloc((size_t)W * H * 4);
    if (!p) return 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float fx = (float)x / W, fy = (float)y / H;
            float r, g, b;
            if (dunes) { float d = 0.5f + 0.5f * sinf(fx * 9 + sinf(fy * 5) * 2) ; r = 200 * (1 - fy) + 90 * d; g = 140 * (1 - fy) + 60 * d; b = 80 + 60 * fy; }
            else { float a = 0.5f + 0.5f * sinf(fx * 6 + fy * 3), c = 0.5f + 0.5f * cosf(fx * 3 - fy * 7); r = 20 + 60 * c; g = 60 + 170 * a * (1 - fy); b = 90 + 120 * c * fy; }
            if (((x / 40) + (y / 40)) % 9 == 0) { r += 40; g += 40; b += 40; }      // some detail for the blur to soften
            r = r > 255 ? 255 : r; g = g > 255 ? 255 : g; b = b > 255 ? 255 : b;
            p[(size_t)y * W + x] = 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
        }
    *w = W; *h = H;
    return p;
}
// Phone upload: a code after 1 s, the picture "arrives" 8 s later.
static long up_t0 = -1;
static int up_start(void) { up_t0 = ui_time_ms(); return 0; }
static void up_cancel(void) { up_t0 = -1; }
static int up_poll(ui_upload_t *o)
{
    memset(o, 0, sizeof *o);
    if (up_t0 < 0) return 0;
    long d = ui_time_ms() - up_t0;
    if (d < 1000) o->state = UI_UP_STARTING;
    else if (d < 9000) { o->state = UI_UP_WAITING; o->expires_s = 600 - (int)(d / 1000); snprintf(o->url, sizeof o->url, "http://store.local/u/K7Q2PX"); }
    else if (d < 10500) { o->state = UI_UP_RECEIVING; o->progress = (int)((d - 9000) * 1000 / 1500); }
    else { o->state = UI_UP_DONE; snprintf(o->name, sizeof o->name, "bg-dunes.jpg"); }
    return 0;
}
static const ui_phone_upload_t m_phone = { up_start, up_poll, up_cancel };
// Web store commands: the host queues them (ui_mock_web_push), reports print.
static int find(const char *id);
static ui_web_cmd_t mw_q[8];
static int mw_n, mw_seq;
void ui_mock_web_push(int action, const char *game, int version)
{
    if (mw_n >= 8) return;
    ui_web_cmd_t *c = &mw_q[mw_n++];
    memset(c, 0, sizeof *c);
    snprintf(c->id, sizeof c->id, "cmd-%d", ++mw_seq);
    c->action = action;
    snprintf(c->game, sizeof c->game, "%s", game);
    int k = find(game);
    snprintf(c->title, sizeof c->title, "%s", k >= 0 ? mock[k].title : "");
    c->version = version;
}
static int mw_next(ui_web_cmd_t *o)
{
    if (!mw_n) return 0;
    *o = mw_q[0];
    memmove(mw_q, mw_q + 1, sizeof mw_q[0] * (size_t)--mw_n);
    return 1;
}
static void mw_report(const char *id, int st, int pct, const char *detail)
{
    static const char *nm[] = { "?", "acknowledged", "downloading", "installed", "busy", "launched", "failed" };
    printf("WEB %s %s %d %s\n", id, st >= 1 && st <= 6 ? nm[st] : "?", pct, detail);
}
static int mw_cancelled(const char *id) { (void)id; return 0; }
static void mw_hello(void) { printf("WEB hello\n"); }
static const ui_web_t m_web = { mw_next, mw_report, mw_cancelled, mw_hello };
static int m_launch_check(const char *id) { return find(id) < 0 ? -4 : mock_susp && !strcmp(id, "dev.pinstant.blockdrop") ? -24 : 0; }   // as PIN_LAUNCH_F_CHECK
static int m_shader(const char *id, unsigned texture, float *u, float *v, ui_shader_size_t *sz)
{
    if (sz) { sz->w = 2; sz->h = 2; sz->dyn = 0; }
    static int live;
    if (!id) { live = 0; puts("MOCK wallpaper stopped"); return 0; }
    if (!live) {
        printf("MOCK wallpaper %s\n", id);
        if (getenv("UI_HOST_SHADER_FAIL")) return -1;
        uint32_t px[] = {0xff702444,0xff304073,0xff521050,0xff605124};
        ugfx_mock_texture(texture, px, 2, 2);
        live = 1;
    }
    *u = *v = 1;
    return 0;
}
static int m_saver_preview(const char *id) { printf("MOCK screensaver_run %s\n", id); return 0; }
static void m_saver_inhibit(int on) { printf("MOCK screensaver_inhibit %d\n", on); }
// Settings > <the platform> on the host: a PPS1 table shaped like a Pi on
// Mild, warm, the governor stepping down (UI_PSET_PENDING=1: restart needed).
static int32_t mps_v[4] = { 1, 1, 75, 0 };   // preset, governor, back-off, fan
static uint32_t mps_gen = 1;
static int mps_info(struct pin_pset_info *o)
{
    memset(o, 0, sizeof *o); o->size = sizeof *o;
    snprintf(o->title, sizeof o->title, "Raspberry Pi 400"); snprintf(o->subtitle, sizeof o->subtitle, "Clocks, temperature and overclocking");
    snprintf(o->note, sizeof o->note, "Mock platform settings (ui_mock_shell.c).");
    return 0;
}
static int mps_count(void) { return 5; }
static int mps_describe(uint32_t i, struct pin_pset_desc *d)
{
    if (i >= 5) return -4;
    memset(d, 0, sizeof *d); d->size = sizeof *d;
    int pend = getenv("UI_PSET_PENDING") != 0;
    switch (i) {
    case 0: snprintf(d->id, sizeof d->id, "pi.clock_preset"); d->type = PIN_PSET_ENUM; d->option_count = 4; d->value = mps_v[0];
        d->flags = PIN_PSET_F_REBOOT | PIN_PSET_F_CONFIRM | (pend ? PIN_PSET_F_PENDING : 0);
        snprintf(d->label, sizeof d->label, "Clock limits"); snprintf(d->group, sizeof d->group, "Overclock");
        snprintf(d->description, sizeof d->description, "CPU 2000 MHz \xC2\xB7 GPU 600 MHz \xC2\xB7 over_voltage 6"); snprintf(d->warning, sizeof d->warning, "Higher clocks make it hotter.");
        break;
    case 1: snprintf(d->id, sizeof d->id, "pi.restart"); d->type = PIN_PSET_ACTION; d->flags = pend ? 0 : PIN_PSET_F_HIDDEN;
        snprintf(d->label, sizeof d->label, "Restart to apply"); snprintf(d->group, sizeof d->group, "Overclock"); snprintf(d->unit, sizeof d->unit, "Restart now");
        break;
    case 2: snprintf(d->id, sizeof d->id, "pi.governor"); d->type = PIN_PSET_ENUM; d->option_count = 3; d->value = mps_v[1]; d->flags = PIN_PSET_F_LIVE;
        snprintf(d->label, sizeof d->label, "Clock governor"); snprintf(d->group, sizeof d->group, "When it\xE2\x80\x99s working hard");
        break;
    case 3: snprintf(d->id, sizeof d->id, "pi.back_off_c"); d->type = PIN_PSET_INT; d->min = 65; d->max = 80; d->step = 5; d->value = mps_v[2];
        d->flags = PIN_PSET_F_LIVE | (mps_v[1] ? 0 : PIN_PSET_F_HIDDEN); snprintf(d->unit, sizeof d->unit, "\xC2\xB0""C");
        snprintf(d->label, sizeof d->label, "Back off at"); snprintf(d->group, sizeof d->group, "When it\xE2\x80\x99s working hard");
        break;
    case 4: snprintf(d->id, sizeof d->id, "mock.fan"); d->type = PIN_PSET_BOOL; d->value = mps_v[3]; d->flags = PIN_PSET_F_LIVE;
        snprintf(d->label, sizeof d->label, "Case fan"); snprintf(d->group, sizeof d->group, "When it\xE2\x80\x99s working hard");
        break;
    }
    return 0;
}
static int mps_option(uint32_t i, uint32_t n, struct pin_pset_option *o)
{
    static const char *const pre[4] = { "Stock", "Mild", "High", "Custom" }, *const gov[3] = { "Off", "Protection", "Optimal" };
    memset(o, 0, sizeof *o);
    if (i == 0 && n < 4) { o->value = (int32_t)n; snprintf(o->label, sizeof o->label, "%s", pre[n]); return 0; }
    if (i == 2 && n < 3) { o->value = (int32_t)n; snprintf(o->label, sizeof o->label, "%s", gov[n]); return 0; }
    return -4;
}
static const char *const mps_ids[5] = { "pi.clock_preset", "pi.restart", "pi.governor", "pi.back_off_c", "mock.fan" };
static int mps_get(const char *id, int32_t *v) { for (int i = 0; i < 5; i++) if (!strcmp(id, mps_ids[i])) { *v = i == 0 ? mps_v[0] : i >= 2 ? mps_v[i - 1] : 0; return 0; } return -4; }
static int mps_set(const char *id, int32_t v)
{
    printf("MOCK platform setting %s = %d\n", id, (int)v);
    for (int i = 0; i < 5; i++) if (!strcmp(id, mps_ids[i])) { if (i == 0) mps_v[0] = v; else if (i >= 2) mps_v[i - 1] = v; mps_gen++; return 0; }
    return -4;
}
static int mps_apply(uint32_t *needs) { *needs = getenv("UI_PSET_PENDING") ? PIN_PSET_APPLY_REBOOT : 0; return 0; }
static uint32_t mps_generation(void) { return mps_gen; }
static int mps_stat_count(void) { return 4; }
static int mps_stat(uint32_t i, struct pin_pset_stat *o)
{
    if (i >= 4) return -4;
    memset(o, 0, sizeof *o); o->size = sizeof *o; o->raw = INT64_MIN;
    switch (i) {
    case 0: o->flags = PIN_PSET_STAT_F_HEADLINE; o->tone = PIN_PSET_TONE_WARNING;
        snprintf(o->value, sizeof o->value, "CPU 1900 MHz \xC2\xB7 GPU 550 MHz \xC2\xB7 75.4 \xC2\xB0""C");
        snprintf(o->detail, sizeof o->detail, "Warm: stepping down \xC2\xB7 limits 2000 / 600 MHz \xC2\xB7 over_voltage 6"); break;
    case 1: snprintf(o->label, sizeof o->label, "CPU clock"); snprintf(o->group, sizeof o->group, "Right now"); snprintf(o->value, sizeof o->value, "1900 MHz");
        snprintf(o->detail, sizeof o->detail, "Governor asks for 1900 \xC2\xB7 range 1200\xE2\x80\x93" "2000"); break;
    case 2: snprintf(o->label, sizeof o->label, "Temperature"); snprintf(o->group, sizeof o->group, "Right now"); snprintf(o->value, sizeof o->value, "75.4 \xC2\xB0""C"); break;
    case 3: snprintf(o->label, sizeof o->label, "Throttling"); snprintf(o->group, sizeof o->group, "Right now"); o->tone = PIN_PSET_TONE_WARNING;
        snprintf(o->value, sizeof o->value, "None now \xC2\xB7 throttled earlier since start-up"); break;
    }
    return 0;
}
static const struct pin_platform_settings_api m_pset = { PIN_PLATFORM_SETTINGS_ABI, 0, sizeof m_pset, 0, mps_info, mps_count, mps_describe, mps_option,
                                                         mps_get, mps_set, mps_apply, mps_generation, mps_stat_count, mps_stat };

void ui_mock_storage_install(void) { ui_storage = &m_storage; ui_launch_quit_ok = m_quit_ok; ui_bg_list = m_bg_list; ui_bg_load = m_bg_load; ui_app_time = m_app_time; ui_phone_upload = &m_phone; ui_saver_preview = m_saver_preview; ui_shader_frame = m_shader; ui_saver_inhibit = m_saver_inhibit; ui_web = &m_web; ui_launch_check = m_launch_check; ui_app_tab = m_app_tab; ui_susp_calls = &m_susp; ui_cloud = &m_cloud; ui_pset_bind(&m_pset); }

// Small packages: the library installs them inside one poll, so no frame
// ever sees the card busy. The generation moves (start, end), the state does not.
int pin_shell_install_inbox(void)
{
    if (!mock_inbox || job || card != PIN_CARD_READY) return -1;
    mock_inbox = 0;
    card_gen += 2; games_gen++;
    return 0;
}

// ---------------------------------------------------------------- network / account
int ui_mock_net_state = PIN_NET_ONLINE;     // ui_host x:offline
void pin_shell_net(struct pin_shell_net_info *o)
{
    memset(o, 0, sizeof *o);
    o->state = ui_mock_net_state;
    if (o->state == PIN_NET_ONLINE) strcpy(o->ip, "192.168.0.42");
    o->speed_mbps = 1000;
    strcpy(o->server, "store.local:8080");
    o->server_ok = o->state == PIN_NET_ONLINE;
}
static int acct = PIN_ACCT_SIGNED_OUT;
static long acct_t0;
static int acct_store;               // the store the mock account belongs to
void pin_shell_store_account(int s, struct pin_account *o);
void pin_shell_account(struct pin_account *o) { pin_shell_store_account(0, o); }
void pin_shell_store_account(int st, struct pin_account *o)
{
    memset(o, 0, sizeof *o);
    if (st != acct_store) { o->state = PIN_ACCT_SIGNED_OUT; return; }
    if ((acct == PIN_ACCT_STARTING && ui_time_ms() - acct_t0 > 800)) acct = PIN_ACCT_DEVICE_CODE;
    if (acct == PIN_ACCT_DEVICE_CODE && ui_time_ms() - acct_t0 > 9000) acct = PIN_ACCT_SIGNED_IN;
    o->state = acct;
    strcpy(o->user_name, "player1");
    strcpy(o->user_code, "WDJB-MJHT");
    strcpy(o->verify_url, "http://store.local:8080/link");
    o->expires_s = acct == PIN_ACCT_DEVICE_CODE ? 600 - (int)((ui_time_ms() - acct_t0) / 1000) : 0;
}
int pin_shell_store_sign_in(int st) { acct = PIN_ACCT_STARTING; acct_t0 = ui_time_ms(); acct_store = st; return 0; }
int pin_shell_sign_in(void) { return pin_shell_store_sign_in(0); }
int pin_shell_store_sign_out(int st) { if (st == acct_store) acct = PIN_ACCT_SIGNED_OUT; return 0; }
void pin_shell_sign_in_cancel(void) { acct = PIN_ACCT_SIGNED_OUT; }
int pin_shell_sign_out(void) { acct = PIN_ACCT_SIGNED_OUT; return 0; }

// ---------------------------------------------------------------- stores (7a)
static int nstores = 1, store_filter = -1, second_store = -1;
static uint32_t store_gen = 1;
static char store_err[96];
static struct { char url[128]; long t0; } probe;
static int mock_bridges, br_folder = -1, br_hub = -1;      // store bridges, below
#define BR_FOLDER_N 5
#define BR_HUB_N    230
static void stores_init(void)
{
    if (mstores[0].url[0]) return;
    strcpy(mstores[0].id, "4f1c2a9e-0d1b-4c55-9a51-6b0e2f7d1c01");
    strcpy(mstores[0].name, "pinstant");
    strcpy(mstores[0].url, "http://store.local:8095");
    mstores[0].enabled = mstores[0].is_default = 1;
}
int pin_shell_store_count(void) { stores_init(); return nstores; }
int pin_shell_store_info(int i, struct pin_store_info *o)
{
    stores_init();
    if (i < 0 || i >= nstores) return -1;
    *o = mstores[i];
    struct pin_account a;
    pin_shell_store_account(i, &a);
    o->signed_in = a.state == PIN_ACCT_SIGNED_IN;
    if (o->signed_in) snprintf(o->user_name, sizeof o->user_name, "%s", a.user_name);
    o->state = o->enabled ? PIN_STORE_READY : PIN_STORE_OFFLINE;
    if (o->enabled && i == br_hub && mock_bridges == 2) {
        o->state = PIN_STORE_ERROR;
        snprintf(o->error, sizeof o->error, "bridge script: bridge.lua:41: the catalogue answered in a form this bridge does not know");
    } else if (o->enabled && (i == br_folder || i == br_hub)) o->n_results = i == br_folder ? BR_FOLDER_N : BR_HUB_N;
    return 0;
}
static void full_url(char *o, int n, const char *u) { snprintf(o, (size_t)n, "%s%s", strncmp(u, "http", 4) ? "http://" : "", u); }
// Any address with "retro" in it is the mock's second store; others don't answer.
int pin_shell_store_identity(const char *url, struct pin_store_identity *o)
{
    memset(o, 0, sizeof *o);
    if (strcmp(probe.url, url)) { snprintf(probe.url, sizeof probe.url, "%s", url); probe.t0 = ui_time_ms(); }
    if (ui_time_ms() - probe.t0 < 700) return 1;
    if (!strstr(url, "retro")) { snprintf(store_err, sizeof store_err, "No pinstant store answered at that address."); return -1; }
    store_err[0] = 0;
    strcpy(o->store_id, "9b7e5d10-3c2a-4e8f-8d6b-2a1f0c9e7b02");
    strcpy(o->name, "Retro Corner");
    strcpy(o->description, "Community homebrew and remakes, curated by volunteers.");
    full_url(o->url, sizeof o->url, url);
    strcpy(o->operator_name, "Retro Corner Collective");
    strcpy(o->terms_url, "http://retrocorner.example/terms");
    o->api_version = 1;
    for (int i = 0; i < nstores; i++) if (!strcmp(mstores[i].id, o->store_id)) o->already_added = 1;
    return 0;
}
int pin_shell_store_add(const char *url, const char *name)
{
    struct pin_store_identity id;
    int r = pin_shell_store_identity(url, &id);
    if (r) return r;
    if (id.already_added || nstores >= MAXST) { snprintf(store_err, sizeof store_err, "That store is already on your list."); return -1; }
    struct pin_store_info *s = &mstores[nstores];
    memset(s, 0, sizeof *s);
    strcpy(s->id, id.store_id);
    snprintf(s->name, sizeof s->name, "%s", name && name[0] ? name : id.name);
    snprintf(s->url, sizeof s->url, "%s", id.url);
    s->enabled = 1;
    second_store = nstores++;
    store_gen++;
    return 0;
}
int pin_shell_store_remove(int i)
{
    if (i <= 0 || i >= nstores) return -1;
    memmove(&mstores[i], &mstores[i + 1], sizeof mstores[0] * (size_t)(nstores - i - 1));
    nstores--;
    if (second_store == i) second_store = -1;
    if (acct_store == i) { acct_store = 0; acct = PIN_ACCT_SIGNED_OUT; }
    store_gen++;
    return 0;
}
int pin_shell_store_set_enabled(int i, int on) { if (i < 0 || i >= nstores) return -1; mstores[i].enabled = !!on; store_gen++; return 0; }
int pin_shell_store_rename(int i, const char *n)
{
    if (i < 0 || i >= nstores || !n || !n[0]) return -1;
    snprintf(mstores[i].name, sizeof mstores[i].name, "%s", n);
    store_gen++;
    return 0;
}
static int mstore_index(int k) { return mock[k].store ? second_store : 0; }
static const char *const br_pkg_id[2] = { "org.pinstant.bridge.folder", "org.pinstant.bridge.homebrew-hub" };
static int mock_bridge_art;              // ui_mock_bridge_art(1): the bridge packages have icons
void ui_mock_bridge_art(int on) { mock_bridge_art = on; }

static char f_query[64], f_cat[32], f_creator[48];
static int f_cat_set(void);
static int ci_contains(const char *h, const char *n);
// ---------------------------------------------------------------- store bridges
// ui_mock_bridges(mode): 1 = two bridges are installed (a folder of the game
// card with a few games, a homebrew catalogue with enough for several pages),
// 2 = the catalogue one stopped working, 3 = none installed, the store offers
// both. Their games are made up on the fly: "bridged.<which>.<n>".
static const char *const br_pkg_title[2] = { "Game files folder", "Homebrew Hub" };
static struct { char id[65]; long t0; int active; } br_dl;
void ui_mock_bridges(int mode)
{
    stores_init();
    for (int i = nstores - 1; i > 0; i--)
        if (!strncmp(mstores[i].url, "bridge://", 9)) { memmove(&mstores[i], &mstores[i + 1], sizeof mstores[0] * (size_t)(nstores - i - 1)); nstores--; }
    br_folder = br_hub = -1;
    mock_bridges = mode;
    for (int b = 0; b < 2 && (mode == 1 || mode == 2) && nstores < MAXST; b++) {
        struct pin_store_info *st = &mstores[nstores];
        memset(st, 0, sizeof *st);
        snprintf(st->id, sizeof st->id, "488bd69d-43e0-56cd-8899-c00eb134df5%d", b);
        snprintf(st->name, sizeof st->name, "%s", br_pkg_title[b]);
        snprintf(st->url, sizeof st->url, "bridge://%s", br_pkg_id[b]);
        st->enabled = 1;
        if (b) br_hub = nstores; else br_folder = nstores;
        nstores++;
    }
    store_gen++;
}
static int br_on(int si) { return si > 0 && si < nstores && mstores[si].enabled && (store_filter < 0 || store_filter == si); }
static int br_count(int si)                        // games it lists now (no category / creator filters on a bridge)
{
    if (!br_on(si) || f_creator[0] || (si == br_hub && mock_bridges == 2)) return 0;
    if (f_cat[0] && si != br_hub) return 0;
    return si == br_folder ? BR_FOLDER_N : si == br_hub ? BR_HUB_N : 0;
}
static const char *br_plat(int n) { static const char *const p[] = { "Game Boy", "Game Boy Color", "Game Boy Advance", "NES" }; return p[(n * 7 + n / 5) & 3]; }
static void br_title(int si, int n, char *out, size_t cap)
{
    static const char *const a[] = { "Tiny", "Lost", "Night", "Pocket", "Star", "Robo", "Dungeon", "Sky", "Pixel", "Moon", "Turbo", "Mini" };
    static const char *const b[] = { "Quest", "Racer", "Garden", "Miner", "Tower", "Blocks", "Run", "Tales", "Patrol", "Golf", "Maze", "Dash" };
    static const char *const f[] = { "Cave Hopper", "Brick Fall (demo)", "Space Lanes v2", "Farm Day", "Night Shift" };
    if (si == br_folder) snprintf(out, cap, "%s", f[n % 5]);
    else if (n < 144) snprintf(out, cap, "%s %s", a[n % 12], b[(n / 12 + n) % 12]);
    else snprintf(out, cap, "%s %s %d", a[n % 12], b[(n / 12 + n) % 12], 2 + n / 144);
}
static int br_match(int si, int n)
{
    char t[64];
    br_title(si, n, t, sizeof t);
    if (f_cat[0] && strcmp(f_cat, si == br_hub ? br_plat(n) : "")) return 0;
    return ci_contains(t, f_query);
}
static int br_find(const char *id, int *si)        // "bridged.folder.<n>" / "bridged.hub.<n>" -> n
{
    if (!strncmp(id, "bridged.folder.", 15) && br_folder >= 0) { *si = br_folder; return atoi(id + 15); }
    if (!strncmp(id, "bridged.hub.", 12) && br_hub >= 0) { *si = br_hub; return atoi(id + 12); }
    return -1;
}
static void br_fill(int si, int n, struct pin_store_game *o)
{
    memset(o, 0, sizeof *o);
    snprintf(o->id, sizeof o->id, "bridged.%s.%d", si == br_folder ? "folder" : "hub", n);
    br_title(si, n, o->title, sizeof o->title);
    o->latest_version = 1;
    strcpy(o->version_name, "1");
    snprintf(o->category, sizeof o->category, "%s", si == br_folder ? "Game files" : br_plat(n));
    strcpy(o->creator_id, "");
    snprintf(o->creator_name, sizeof o->creator_name, "%s", si == br_folder ? "" : n % 3 ? "Ada Example" : "Sam Sample");
    o->size_bytes = (uint64_t)(24 + (n * 37) % 480) << 10;
    strcpy(o->type, "game");
    strcpy(o->format, "nes");
    strcpy(o->format_name, fmt_name("nes"));
    o->format_kind = mfmt[fmt_slot("nes")].kind;
    o->compatible = 1;
    o->abi_major = 1;
}
// the bridge packages themselves, as the default store lists them
static int br_offers(void) { return mock_bridges && mstores[0].enabled && (store_filter < 0 || store_filter == 0) && !f_query[0] && !f_cat_set() ? 2 : 0; }
static void br_offer_fill(int b, struct pin_store_game *o)
{
    memset(o, 0, sizeof *o);
    snprintf(o->id, sizeof o->id, "%s", br_pkg_id[b]);
    snprintf(o->title, sizeof o->title, "%s", br_pkg_title[b]);
    o->latest_version = 1;
    strcpy(o->version_name, "1.0.0");
    strcpy(o->category, "Store Bridge");
    strcpy(o->creator_id, "pinstant");
    strcpy(o->creator_name, "Pinstant");
    o->size_bytes = 4096;
    strcpy(o->type, "bridge");
    o->compatible = 1;
    o->abi_major = 1;
}
// result i beyond the ordinary ones: 0 = none, 1 = a bridged game (*si, *n), 2 = a bridge package (*n)
static int br_result(int i, int *si, int *n)
{
    for (int b = 0; b < br_offers(); b++) if (i-- == 0) { *n = b; return 2; }
    for (int s2 = 1; s2 < nstores; s2++) {
        int c = br_count(s2);
        for (int k = 0; k < c; k++) if (br_match(s2, k) && i-- == 0) { *si = s2; *n = k; return 1; }
    }
    return 0;
}
// Star Miner was copied onto the card by hand: sideloaded (no store)
int pin_shell_app_origin(int i)
{
    if (i < 0 || i >= installed_n()) return PIN_SHELL_ORIGIN_GONE;
    return !strcmp(mock[i].id, "com.orbit.starminer") && !mock_linked[i] ? PIN_SHELL_ORIGIN_SIDELOADED : 0;
}
int pin_shell_app_set_origin(int i, int s) { (void)i; (void)s; return -1; }

// ---------------------------------------------------------------- store
static int f_cat_set(void) { return f_cat[0] || f_creator[0]; }
static long browse_t0;
static int got[NMOCK];
static struct { int active; long t0; int update,adopt,target; } dl[NMOCK];

int pin_shell_store_state(void) { return ui_time_ms() < 1500 ? PIN_STORE_LOADING : PIN_STORE_READY; }
const char *pin_shell_store_error(void) { return store_err; }
uint32_t pin_shell_store_generation(void) { return store_gen; }

static int ci_contains(const char *h, const char *n)
{
    if (!n || !*n) return 1;
    for (; *h; h++) {
        int k = 0;
        while (n[k] && h[k]) {
            char a = h[k], b = n[k];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            k++;
        }
        if (!n[k]) return 1;
    }
    return 0;
}
static int match(int k)
{
    const mock_t *m = &mock[k];
    int si = mstore_index(k);
    if (si < 0 || !mstores[si].enabled || (store_filter >= 0 && store_filter != si)) return 0;
    if (f_cat[0] && strcmp(m->category, f_cat)) return 0;
    if (f_creator[0] && strcmp(m->creator_id, f_creator)) return 0;
    return ci_contains(m->title, f_query) || ci_contains(m->creator, f_query);
}
void pin_shell_store_browse(const char *q, const char *c, const char *cr);
void pin_shell_store_browse_in(int s, const char *q, const char *c, const char *cr)
{
    store_filter = s;
    pin_shell_store_browse(q, c, cr);
}
int pin_shell_store_result_store(int i)
{
    for (int k = 0; k < NMOCK; k++)
        if (match(k) && i-- == 0) return mstore_index(k);
    int si = 0, n = 0, r = br_result(i, &si, &n);
    return r == 1 ? si : r == 2 ? 0 : -1;
}
int pin_shell_library_store(int i) { (void)i; return 0; }
void pin_shell_store_browse(const char *q, const char *c, const char *cr)
{
    stores_init();
    strncpy(f_query, q ? q : "", sizeof f_query - 1);
    strncpy(f_cat, c ? c : "", sizeof f_cat - 1);
    strncpy(f_creator, cr ? cr : "", sizeof f_creator - 1);
    browse_t0 = ui_time_ms();
    store_gen++;
}
int pin_shell_store_result_count(void)
{
    if (ui_time_ms() - browse_t0 < 400) return -1;
    int n = 0;
    for (int k = 0; k < NMOCK; k++) n += match(k);
    n += br_offers();
    for (int s2 = 1; s2 < nstores; s2++) { int c = br_count(s2); for (int k = 0; k < c; k++) n += br_match(s2, k); }
    return n;
}
static int mock_dev_on(void);
static void fill(int k, struct pin_store_game *o)
{
    const mock_t *m = &mock[k];
    memset(o, 0, sizeof *o);
    strcpy(o->id, m->id);
    strcpy(o->title, m->title);
    o->latest_version = m->version + (k == 2 || !strcmp(m->id,"com.orbit.starminer") ? 1 : 0);     // Neon Drift has an update
    snprintf(o->version_name, sizeof o->version_name, "1.%d", o->latest_version);
    strcpy(o->category, m->category);
    strcpy(o->age_system, "PEGI");
    o->age_value = m->age;
    strcpy(o->creator_id, m->creator_id);
    strcpy(o->creator_name, m->creator);
    o->rating_x10 = m->rating_x10;
    o->rating_count = m->rating_count;
    o->size_bytes = (uint64_t)m->size_mb << 20;
    strcpy(o->type, m->type ? m->type : "game");
    if (m->format) { strcpy(o->format, m->format); strcpy(o->format_name, fmt_name(m->format)); o->format_kind = mfmt[fmt_slot(m->format)].kind; }
    if (m->tags) snprintf(o->tags, sizeof o->tags, "%s", m->tags);
    o->compatible = 1;
    o->abi_major = 1;
    if (!strcmp(m->id, "dev.homebrew.spacelanes")) o->pending = 1;          // the signed-in user's own, in review
    if (!strcmp(m->id, "dev.lumen.pixelgarden") && mock_dev_on()) o->dev = 1;   // a dev-channel build (developer mode)
}
#ifdef PIN_SHELL_HAS_WORK
// The shell's worker: the host has none, so jobs run at once (as on a
// console without one).
int pin_shell_work_submit(struct pin_shell_work *w) { w->fn(w->arg); w->done = 1; return 1; }
int pin_shell_work_done(const struct pin_shell_work *w) { return (int)w->done; }
void pin_shell_work_stop(void) {}
void pin_shell_work_stats(int *a, int *b) { if (a) *a = 0; if (b) *b = 0; }
int pin_shell_art_pending(void) { return 0; }
int pin_shell_art_waiting(void) { return 0; }
#ifdef PIN_SHELL_HAS_WORK2
int pin_shell_work_submit2(struct pin_shell_work *w, int prio) { (void)prio; return pin_shell_work_submit(w); }
void pin_shell_work_cancel(struct pin_shell_work *w) { (void)w; }
int pin_shell_work_io(void) { return 0; }
void *pin_shell_file_read(uint32_t root, const char *path, size_t *len) { (void)root; (void)path; (void)len; return 0; }
int pin_shell_file_write(uint32_t root, const char *path, const void *d, size_t len) { (void)root; (void)path; (void)d; (void)len; return -1; }
int pin_shell_file_mtime(uint32_t root, const char *path, int64_t *t) { (void)root; (void)path; (void)t; return -1; }
void pin_shell_lazy_apps(int on) { (void)on; }
struct pin_image pin_shell_image_decode(const void *d, size_t n) { (void)d; (void)n; struct pin_image im = { 0, 0, 0 }; return im; }   /* the host never decodes on a worker */
int pin_shell_apps_loading(void) { return 0; }
#endif
#endif
#ifdef PIN_SHELL_HAS_NEWEST
// The store's sort=updated list: the mock catalogue, last first (unfiltered).
int pin_shell_store_newest_count(void) { return ui_time_ms() - browse_t0 < 400 ? -1 : NMOCK; }
int pin_shell_store_newest(int i, struct pin_store_game *o)
{
    if (i < 0 || i >= NMOCK) return -1;
    fill(NMOCK - 1 - i, o);
    return 0;
}
void pin_shell_store_newest_refresh(void) {}
void pin_shell_store_open_bridges(void) {}
#endif
int pin_shell_store_result(int i, struct pin_store_game *o)
{
    for (int k = 0; k < NMOCK; k++)
        if (match(k)) { if (i == 0) { fill(k, o); return 0; } i--; }
    int si = 0, n = 0, r = br_result(i, &si, &n);
    if (r == 1) { br_fill(si, n, o); return 0; }
    if (r == 2) { br_offer_fill(n, o); return 0; }
    return -1;
}
static const char *cats[] = { "Action", "Adventure", "Casual", "Platformer", "Puzzle", "Racing", "RPG", "Shooter", "Sports", "Engines" };
// As the shell: the categories of the store being browsed. A bridge has its
// own sections (the catalogue one: its platforms; the folder one: none here).
static const char *const br_cats[] = { "Game Boy", "Game Boy Color", "Game Boy Advance", "NES" };
static const char *mock_cat(int i)
{
    if (store_filter >= 0 && store_filter == br_hub) return i >= 0 && i < 4 ? br_cats[i] : 0;
    if (store_filter >= 0 && store_filter == br_folder) return 0;
    if (i >= 0 && i < 10) return cats[i];
    if (store_filter < 0 && br_hub >= 0 && mstores[br_hub].enabled && i >= 10 && i < 14) return br_cats[i - 10];
    return 0;
}
int pin_shell_store_category_count(void) { int n = 0; while (mock_cat(n)) n++; return n; }
const char *pin_shell_store_category(int i) { const char *c = mock_cat(i); return c ? c : ""; }
int pin_shell_store_creator_name(const char *id, char *n, int sz)
{
    for (int k = 0; k < NMOCK; k++)
        if (!strcmp(mock[k].creator_id, id)) { snprintf(n, (size_t)sz, "%s", mock[k].creator); return 0; }
    if (sz) n[0] = 0;
    return -1;
}
static int find(const char *id);
// Store art "downloads" for 0.4 s after the first request.
struct pin_image pin_shell_store_art(const char *id, int kind)
{
    static long asked[NMOCK][PIN_ART_KINDS];
    struct pin_image g = { 0, 0, 0 };
    int k = find(id);
    for (int b = 0; b < 2 && k < 0 && mock_bridge_art; b++) if (!strcmp(id, br_pkg_id[b])) k = 3 + b;   // a bridge package's art (borrowed pictures)
    if (k < 0 || kind < 0 || kind >= PIN_ART_KINDS) return g;
    if (!asked[k][kind]) asked[k][kind] = ui_time_ms() + 1;
    if (ui_time_ms() - asked[k][kind] < 400) return g;
    return mock_art(k, kind);
}
static int find(const char *id)
{
    for (int k = 0; k < NMOCK; k++) if (!strcmp(mock[k].id, id)) return k;
    return -1;
}
int pin_shell_store_detail(const char *id, struct pin_store_detail *o)
{
    int k = find(id);
    {
        int si = 0, n = br_find(id, &si), b = !strcmp(id, br_pkg_id[0]) ? 0 : !strcmp(id, br_pkg_id[1]) ? 1 : -1;
        if (k < 0 && (n >= 0 || (b >= 0 && mock_bridges))) {
            memset(o, 0, sizeof *o);
            if (n >= 0) {
                br_fill(si, n, &o->s);
                snprintf(o->description, sizeof o->description, si == br_folder ?
                         "A game file in the folder this bridge reads on your game card. It installs for the engine that plays its format." :
                         "A homebrew game listed by Homebrew Hub. The bridge fetches it from there when you install it.");
            } else {
                br_offer_fill(b, &o->s);
                snprintf(o->description, sizeof o->description, b ?
                         "Shows the openly licensed homebrew games of Homebrew Hub as a section of the Store. Installing a game fetches it from hh3.gbdev.io, not from the Pinstant store." :
                         "Shows the game files in a folder of your game card as a section of the Store. Nothing leaves the console.");
            }
            return 0;
        }
    }
    if (k < 0) return -1;
    {   // like the real store: a new id loads for a moment (1 = loading)
        static char last[64];
        static long t_req;
        if (strcmp(last, id)) { snprintf(last, sizeof last, "%s", id); t_req = ui_time_ms(); }
        if (ui_time_ms() - t_req < 600) return 1;
    }
    memset(o, 0, sizeof *o);
    fill(k, &o->s);
    strncpy(o->description, mock[k].desc, sizeof o->description - 1);
    o->n_links = 2;
    strcpy(o->links[0].type, "source");
    snprintf(o->links[0].url, sizeof o->links[0].url, "https://github.com/example/%s", mock[k].creator_id);
    strcpy(o->links[1].type, "website");
    snprintf(o->links[1].url, sizeof o->links[1].url, "https://%s.example.org", mock[k].creator_id);
    for (int s = 0; s < 3; s++) {
        if (!shots[k][s]) shots[k][s] = make_art(k, 960, 540, 2 + s, 0);
        o->shots[s].pixels = shots[k][s]; o->shots[s].w = 960; o->shots[s].h = 540;
    }
    o->n_shots = 3;
    return 0;
}
int pin_shell_library_state(void) { return acct == PIN_ACCT_SIGNED_IN ? 2 : 0; }
int pin_shell_library_count(void)
{
    if (acct != PIN_ACCT_SIGNED_IN) return 0;
    int n = 0;
    for (int k = 0; k < NMOCK; k++) n += mock[k].owned || got[k];
    return n;
}
int pin_shell_library_get(int i, struct pin_store_game *o)
{
    for (int k = 0; k < NMOCK; k++)
        if ((mock[k].owned || got[k]) && i-- == 0) { fill(k, o); return 0; }
    return -1;
}
int pin_shell_library_owns(const char *id)
{
    int k = find(id);
    return k >= 0 && acct == PIN_ACCT_SIGNED_IN && (mock[k].owned || got[k]);
}
int pin_shell_store_get(const char *id)
{
    int k = find(id);
    {
        int si = 0;
        if (k < 0 && br_find(id, &si) >= 0) {           // a bridged game: prepared first, then downloaded
            snprintf(br_dl.id, sizeof br_dl.id, "%s", id);
            br_dl.t0 = ui_time_ms(); br_dl.active = 1;
            store_gen++;
            return 0;
        }
    }
    if (k < 0) return -1;
    got[k] = 1;
    dl[k].active = 1; dl[k].t0 = ui_time_ms(); dl[k].update = 0;
    store_gen++;
    return 0;
}
int pin_shell_store_detail_at(int s, const char *id, struct pin_store_detail *o) { (void)s; return pin_shell_store_detail(id, o); }
struct pin_image pin_shell_store_art_at(int s, const char *id, int kind) { (void)s; return pin_shell_store_art(id, kind); }
int pin_shell_store_get_from(int s, const char *id) { (void)s; return pin_shell_store_get(id); }
// The first update of Neon Drift fails with "HTTP 404" after 1.5 s (to show the
// error state); Try again works.
static int upd_fail_k = 2, upd_failing;
int pin_shell_store_update(const char *id)
{
    int k = find(id);
    if (k < 0) return -1;
    upd_failing = k == upd_fail_k;
    if (upd_failing) upd_fail_k = -1;
    dl[k].active = 1; dl[k].t0 = ui_time_ms(); dl[k].update = 1;
    return 0;
}
int pin_shell_store_adopt_update(int store,const char *sid,const char *id,int from,int to)
{
    int k=find(id);if(k<0||store<0||store>=nstores||strcmp(mstores[store].id,sid)||mock_linked[k]||
      from!=(mock_version[k]?mock_version[k]:mock[k].version)||to<=from)return -1;
    mock_adopt_queued++;dl[k].active=1;dl[k].t0=ui_time_ms();dl[k].update=1;dl[k].adopt=1;dl[k].target=to;return 0;
}
// The shell links an adopted game when its update lands, whether or not a page is
// showing its progress: so the mock's adopt jobs move on from the poll too
// (pin_shell_download_status below does the linking).
static void mock_adopt_tick(void)
{
    for (int k = 0; k < NMOCK; k++)
        if (dl[k].active && dl[k].adopt) { struct pin_dl_status st; pin_shell_download_status(mock[k].id, &st); }
}
void pin_shell_download_status(const char *id, struct pin_dl_status *o)
{
    memset(o, 0, sizeof *o);
    int k = find(id);
    if (k < 0 && br_dl.active && !strcmp(br_dl.id, id)) {
        long bd = ui_time_ms() - br_dl.t0;
        if (bd < 4000) { o->state = PIN_DL_DOWNLOADING; return; }                // total 0: the bridge is getting it ready
        o->total_bytes = 300u << 10;
        if (bd < 6000) { o->state = PIN_DL_DOWNLOADING; o->progress = (int)((bd - 4000) / 2); o->done_bytes = o->total_bytes * (uint64_t)o->progress / 1000; }
        else if (bd < 7000) { o->state = PIN_DL_INSTALLING; o->progress = (int)(bd - 6000); }
        else { o->state = PIN_DL_DONE; o->progress = 1000; }
        return;
    }
    if (k < 0 || !dl[k].active) return;
    long d = ui_time_ms() - dl[k].t0;
    if(dl[k].adopt&&mock_adopt_fault==1&&d>=1500){o->state=PIN_DL_FAILED;snprintf(o->error,sizeof o->error,"Package verification failed");return;}
    if(dl[k].adopt&&d>=8000){
        if(mock_version[k]!=dl[k].target){mock_version[k]=dl[k].target;games_gen++;}
        if(mock_adopt_fault==2){o->state=PIN_DL_FAILED;snprintf(o->error,sizeof o->error,"Update installed; store link could not be saved");return;}
        mock_linked[k]=1;
    }

    o->total_bytes = (uint64_t)mock[k].size_mb << 20;
    if (upd_failing && k == 2 && dl[k].update && d >= 1500) { o->state = PIN_DL_FAILED; snprintf(o->error, sizeof o->error, "HTTP 404"); return; }
    if (d < 6000) {
        o->state = PIN_DL_DOWNLOADING;
        o->progress = (int)(d * 1000 / 6000);
        o->done_bytes = o->total_bytes * (uint64_t)o->progress / 1000;
    } else if (d < 8000) {
        o->state = PIN_DL_INSTALLING;
        o->progress = (int)((d - 6000) * 1000 / 2000);
    } else {
        o->state = PIN_DL_DONE;
        o->progress = 1000;
    }
}

// ---------------------------------------------------------------- dashboard versions (3a)
// As on the Pi: shells/<id>/6..1, every manifest "version_name" the same
// build date (the v7 bug: all listed as "2026.12.05"); 6 runs.
static struct { const char *v, *notes; int installed, in_store; int64_t rel; int mb; } mver[] = {
    { "6", "Storage, update errors", 1, 0, 1796480000, 4 },
    { "5", "Apps tab", 1, 0, 1796400000, 4 },
    { "4", "", 1, 0, 1796300000, 4 },
    { "3", "", 1, 0, 1796200000, 4 },
    { "2", "", 1, 0, 1796100000, 3 },
    { "1", "", 1, 0, 1796000000, 3 },
};
#define NVER 6
static int ver_running = 0, ver_active = 0, ver_pinned = -1, ver_latest = 1;
static long ver_dl_t0 = -1;
static uint32_t ver_gen = 1;
uint32_t pin_shell_versions_generation(void) { return ver_gen; }
int pin_shell_versions_state(void) { return PIN_STORE_READY; }
static int ver_removed[NVER];
static int ver_map(int i)                 // i-th listed (removed ones are gone) -> mver index
{
    for (int k = 0; k < NVER; k++) if (!ver_removed[k] && i-- == 0) return k;
    return -1;
}
int pin_shell_version_count(void) { int n = 0; for (int k = 0; k < NVER; k++) n += !ver_removed[k]; return n; }
int pin_shell_version_remove(const char *v)
{
    for (int k = 0; k < NVER; k++)
        if (!ver_removed[k] && !strcmp(mver[k].v, v)) {
            if (k == ver_running || k == ver_active || k == ver_pinned) return -1;
            ver_removed[k] = 1;
            ver_gen++;
            printf("MOCK version_remove %s\n", v);
            return 0;
        }
    return -1;
}
int pin_shell_version_progress(void)
{
    if (ver_dl_t0 < 0) return -1;
    long d = ui_time_ms() - ver_dl_t0;
    if (d >= 3000) { mver[ver_active].installed = 1; ver_dl_t0 = -1; ver_gen++; return -1; }
    return (int)(d * 1000 / 3000);
}
int pin_shell_version_get(int i, struct pin_shell_version *o)
{
    i = ver_map(i);
    if (i < 0) return -1;
    pin_shell_version_progress();
    memset(o, 0, sizeof *o);
    o->number = atol(mver[i].v);
    snprintf(o->name, sizeof o->name, "2026.12.05");
    snprintf(o->title, sizeof o->title, "Pinstant Dashboard");
    snprintf(o->version, sizeof o->version, "%s", mver[i].v);
    o->installed = mver[i].installed;
    o->in_store = mver[i].in_store;
    o->running = i == ver_running;
    o->active = i == ver_active;
    o->pinned = i == ver_pinned;
    o->released = mver[i].rel;
    o->size_bytes = (uint64_t)mver[i].mb << 20;
    snprintf(o->notes, sizeof o->notes, "%s", mver[i].notes);
    return 0;
}
int pin_shell_version_follow_latest(void) { return ver_latest; }
int pin_shell_version_set_follow_latest(int on)
{
    ver_latest = !!on;
    if (on) { ver_pinned = -1; ver_active = 0; if (!mver[0].installed) ver_dl_t0 = ui_time_ms(); }
    ver_gen++;
    return 0;
}
int pin_shell_version_pin(const char *v)
{
    for (int i = 0; i < NVER; i++) if (!ver_removed[i] && !strcmp(mver[i].v, v)) {
        ver_pinned = ver_active = i;
        ver_latest = 0;
        if (!mver[i].installed) ver_dl_t0 = ui_time_ms();
        ver_gen++;
        return 0;
    }
    return -1;
}
void pin_shell_restart_shell(void) { if (mver[ver_active].installed) ver_running = ver_active; ver_gen++; }

// ---------------------------------------------------------------- remote tools (3a)
static int remote_on;
static struct { const char *id, *name; int64_t paired, seen; int revoked; } mpc[] = {
    { "pc-7f3a", "study-desktop", 1796400000, 1796499000, 0 },
    { "pc-19c2", "build-laptop", 1796100000, 1796200000, 0 },
};
void pin_shell_remote(struct pin_remote_info *o)
{
    memset(o, 0, sizeof *o);
    o->enabled = remote_on;
    o->listening = remote_on;
    o->port = 7800;
    strcpy(o->ip, "192.168.0.60");
    if (remote_on) { strcpy(o->pairing_code, "482915"); o->code_expires_s = 300 - (int)(ui_time_ms() / 1000 % 300); }
    for (int i = 0; i < 2; i++) o->n_paired += !mpc[i].revoked;
}
int pin_shell_remote_set_enabled(int on) { remote_on = !!on; return 0; }
static int mock_dev_forced;              // tour Z:devforced: an empty system/devmode on the key
void ui_mock_devforced(int on) { mock_dev_forced = on; if (on) remote_on = 1; }
int pin_shell_devmode_forced(void) { return mock_dev_forced; }
static int mock_dev_on(void) { return remote_on; }
int pin_shell_remote_pc(int i, struct pin_remote_pc *o)
{
    for (int k = 0; k < 2; k++) {
        if (mpc[k].revoked || i-- != 0) continue;
        memset(o, 0, sizeof *o);
        snprintf(o->id, sizeof o->id, "%s", mpc[k].id);
        snprintf(o->name, sizeof o->name, "%s", mpc[k].name);
        o->paired = mpc[k].paired;
        o->last_seen = mpc[k].seen;
        return 0;
    }
    return -1;
}
int ui_mock_sounds[8];                                  // mock: silent, counted (ui_host Q:)
void pin_shell_ui_sound(int id) { if (id >= 0 && id < 8) ui_mock_sounds[id]++; }
void pin_shell_ui_sound_level(int p) { (void)p; }
int pin_shell_remote_revoke(const char *id)
{
    for (int k = 0; k < 2; k++) if (!strcmp(mpc[k].id, id)) { mpc[k].revoked = 1; return 0; }
    return -1;
}

void pin_shell_suspended(struct pin_suspended *o)
{
    memset(o, 0, sizeof *o);
    if (mock_susp) { o->present = 1; strcpy(o->id, mock[2].id); strcpy(o->title, mock[2].title); }
}
int pin_shell_resume(void) { mock_susp = 0; return 0; }
int pin_shell_quit_suspended(void) { debug_quit_calls++;mock_susp = 0; return 0; }
int pin_shell_last_run(char *id, int n, int *st) { (void)id; (void)n; (void)st; return -1; }

// ---------------------------------------------------------------- live view (ui_live)
// A made-up picture of each game "where it stopped", the same at any size
// (the 960x540 still is the 1920x1080 frame, smaller): a neon road for the
// game held in memory, a dungeon room for the one on the card.
static uint32_t lv_rgb(float r, float g, float b)
{
    r = r < 0 ? 0 : r > 1 ? 1 : r; g = g < 0 ? 0 : g > 1 ? 1 : g; b = b < 0 ? 0 : b > 1 ? 1 : b;
    return 0xFF000000u | (uint32_t)(r * 255) << 16 | (uint32_t)(g * 255) << 8 | (uint32_t)(b * 255);
}
static uint32_t lv_scene(int kind, float u, float v)        // u, v in 0..1
{
    float r, g, b;
    if (kind == 0) {                                       // neon road
        float hz = 0.46f;
        if (v < hz) {                                      // sky + sun
            float t = v / hz;
            r = 0.05f + 0.55f * t * t; g = 0.02f + 0.10f * t; b = 0.18f + 0.30f * t;
            float dx = (u - 0.5f) * 16 / 9, dy = v - 0.30f, d = sqrtf(dx * dx + dy * dy);
            if (d < 0.17f && ((int)(v * 60) % 3 || v < 0.27f)) { r = 1.0f; g = 0.62f - 0.9f * dy; b = 0.25f; }
            float m = 0.40f + 0.05f * sinf(u * 23) + 0.03f * sinf(u * 71);          // far hills
            if (v > m) { r = 0.07f; g = 0.03f; b = 0.16f; }
        } else {                                           // ground: a grid running to the horizon
            float z = 0.1f / (v - hz + 0.004f), x = (u - 0.5f) * z * 3.2f;
            float gx = fabsf(x - floorf(x + 0.5f)), gz = fabsf(z * 1.6f - floorf(z * 1.6f + 0.5f));
            float line = (gx < 0.035f * (1 + z * 0.2f) || gz < 0.05f) ? 1.0f : 0.0f;
            float fade = 1.0f / (1 + z * 0.25f);
            r = 0.04f + line * 0.15f * fade; g = 0.02f + line * 0.95f * fade; b = 0.10f + line * 0.80f * fade;
            if (fabsf(x) < 0.55f) { r += 0.10f; g += 0.02f; b += 0.14f; }           // the road
            if (fabsf(x) < 0.03f && ((int)(z * 3) & 1)) { r = g = b = 0.95f; }      // centre dashes
        }
        float cx = (u - 0.50f) / 0.085f, cy = (v - 0.80f) / 0.075f;                // the car
        if (fabsf(cx) < 1 && fabsf(cy) < 1) {
            r = 0.95f; g = 0.15f; b = 0.45f;
            if (cy < -0.35f && fabsf(cx) < 0.7f) { r = 0.10f; g = 0.85f; b = 0.95f; }
            if (cy > 0.55f && fabsf(cx) > 0.55f) { r = 1; g = 0.2f; b = 0.1f; }
        }
    } else {                                               // dungeon room
        float tx = u * 16, ty = v * 9;
        int ix = (int)tx, iy = (int)ty;
        float fx = tx - ix, fy = ty - iy;
        int wall = ix == 0 || ix == 15 || iy == 0 || iy == 8 || (ix == 6 && iy > 1 && iy < 6) || (iy == 5 && ix > 9 && ix < 14);
        if (wall) { float m = (fy < 0.08f || fx < 0.05f) ? 0.5f : 1; r = 0.30f * m; g = 0.24f * m; b = 0.34f * m; }
        else { float c = ((ix + iy) & 1) ? 0.20f : 0.16f; float e = (fx < 0.04f || fy < 0.04f) ? 0.7f : 1; r = c * e; g = c * 0.9f * e; b = c * 1.1f * e; }
        float lx = tx - 3.5f, ly = ty - 4.5f, d = sqrtf(lx * lx + ly * ly);          // torch light around the hero
        float lit = 0.35f + 1.3f / (1 + d * d * 0.35f);
        r *= lit * 1.25f; g *= lit; b *= lit * 0.8f;
        if (fabsf(lx) < 0.32f && fabsf(ly) < 0.42f) { r = 0.95f; g = 0.80f; b = 0.25f; if (ly < -0.12f) { r = 0.98f; g = 0.85f; b = 0.70f; } }
        float ex = tx - 11.5f, ey = ty - 2.5f;                                        // a slime
        if (ex * ex + ey * ey * 1.8f < 0.16f) { r = 0.25f; g = 0.90f; b = 0.35f; }
        float kx = tx - 12.5f, ky = ty - 6.6f;                                        // a chest
        if (fabsf(kx) < 0.36f && fabsf(ky) < 0.26f) { r = 0.75f; g = 0.50f; b = 0.15f; if (fabsf(ky) < 0.04f) { r = 0.95f; g = 0.85f; b = 0.30f; } }
    }
    // HUD: hearts top left, a bar top right
    for (int i = 0; i < 3; i++) {
        float hx = (u - (0.035f + i * 0.036f)) * 16 / 9, hy = v - 0.06f;
        if (hx * hx + hy * hy < 0.00042f) { r = 0.98f; g = 0.22f; b = 0.32f; }
    }
    if (u > 0.78f && u < 0.965f && v > 0.045f && v < 0.075f) { int in = u < 0.78f + 0.185f * 0.62f; r = in ? 0.98f : 0.15f; g = in ? 0.85f : 0.15f; b = in ? 0.30f : 0.18f; }
    return lv_rgb(r, g, b);
}
static int lv_kind(const char *id) { return id && !strcmp(id, mock[2].id) ? 0 : 1; }
static int lv_phase;
// The picture of `id` at w x h (2x2 samples per pixel).
void ui_mock_live_frame(const char *id, uint32_t *xrgb, int w, int h)
{
    int kind = lv_kind(id);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; k++) {
                uint32_t c = lv_scene(kind, (x + 0.25f + 0.5f * (k & 1)) / w, (y + 0.25f + 0.5f * (k >> 1)) / h);
                r += (c >> 16) & 255; g += (c >> 8) & 255; b += c & 255;
            }
            xrgb[y * w + x] = (r / 4) << 16 | (g / 4) << 8 | (b / 4);
        }
    if (lv_phase > 0 && kind == 0) {                    // the game that runs on: something in it moves
        int bw = w / 14, bh = h / 9, span = w - bw;
        int t = (lv_phase * w / 90) % (2 * span);
        int bx = t < span ? t : 2 * span - t, by = h / 2 - bh / 2;
        for (int y = by; y < by + bh; y++)
            for (int x = bx; x < bx + bw; x++) xrgb[y * w + x] = 0x00F2F2F2u;
    }
}
static int lv_place[4], lv_alpha, lv_place_calls, lv_fail_place, lv_run, lv_rest_calls, lv_rest[2];
static int m_live_still(const char *id, uint32_t *xrgb, int cap_px, ui_still_t *out)
{
    ui_susp_t l[8];
    int n = m_susp_list(l, 8), k = -1;
    for (int i = 0; i < n; i++) if (!strcmp(l[i].id, id)) k = i;
    if (k < 0) return -4;
    if (out) { out->w = 960; out->h = 540; out->created_us = l[k].created_us; }
    if (!xrgb) return 0;
    if (cap_px < 960 * 540) return -28;
    ui_mock_live_frame(id, xrgb, 960, 540);
    return 0;
}
static int m_live_view(const char *id, int *min_w, int *min_h)
{
    if (mock_live < 2 || !mock_susp || strcmp(id, mock[2].id)) return 0;
    *min_w = 151; *min_h = 86;                          // as the kernel: 1/16 of 1920x1080 and a margin
    return lv_run ? 2 : 1;
}
static int m_live_place(int x, int y, int w, int h, int rest)
{
    lv_place_calls++;
    if (w && rest) { lv_rest_calls++; lv_rest[0] = w; lv_rest[1] = h; }
    if (w && lv_fail_place) return -22;
    if (w && (x < 0 || y < 0 || x + w > 1920 || y + h > 1080 || w < 151 || h < 86)) { printf("LIVE PLACE FAIL: %d,%d %dx%d\n", x, y, w, h); return -22; }
    lv_place[0] = x; lv_place[1] = y; lv_place[2] = w; lv_place[3] = h;
    return 0;
}
static int m_live_alpha(int on) { lv_alpha = on; return 0; }
static int m_live_art(const char *id, uint32_t *xrgb, int cap_px, ui_still_t *out)
{
    int k = -1;
    for (int i = 0; i < NMOCK; i++) if (!strcmp(mock[i].id, id)) k = i;
    if (k < 0 || !mock_no_art(k)) return -4;
    if (cap_px < 960 * 540) return -28;
    for (int y = 0; y < 540; y++)
        for (int x = 0; x < 960; x++) xrgb[y * 960 + x] = lv_scene(1, (x + 0.5f) / 960, (y + 0.5f) / 540) & 0x00FFFFFFu;
    if (out) { out->w = 960; out->h = 540; out->created_us = 0; }
    return 0;
}
static int m_resolve(unsigned texture, unsigned w, unsigned h, unsigned radius, uint64_t *serial)
{
    if (!lv_run || w > 960 || h > 540 || radius > w/2 || radius > h/2) return -1;
    lv_place[2] = 0;
    if (*serial == (uint64_t)lv_phase+1) return 1;
    uint32_t *dst = malloc(w*h*sizeof *dst);
    if (!dst) return -1;
    ui_mock_live_frame(mock[2].id, dst, w, h);
    for (unsigned i=0; i<w*h; ++i)
        dst[i] = 0xff000000u | ((dst[i]&255)<<16) | (dst[i]&0xff00) | ((dst[i]>>16)&255);
    for (unsigned y = 0; y < radius; ++y) for (unsigned x = 0; x < radius; ++x) {
        float dx = radius - x - 0.5f, dy = radius - y - 0.5f;
        float a = radius + 0.5f - sqrtf(dx*dx + dy*dy);
        if (a >= 1) continue;
        uint32_t alpha = (uint32_t)(a <= 0 ? 0 : a*255 + 0.5f) << 24;
        for (int k = 0; k < 4; k++) {
            unsigned i = (k & 1 ? w-1-x : x) + (k & 2 ? h-1-y : y)*w;
            dst[i] = (dst[i] & 0xffffff) | alpha;
        }
    }
    ugfx_mock_texture(texture, dst, w, h);
    free(dst);
    *serial = (uint64_t)lv_phase+1;
    return 0;
}
static const ui_live_t m_live = { m_live_still, m_live_view, m_live_place, m_live_alpha, m_live_art, m_resolve };
// 0 off, 1 stills only (the morph draws the still), 2 the frozen game's frame
// is a plane under the dashboard, 3 as 2 but the kernel refuses to place it,
// 4 the game is still running under the dashboard (the plane is live).
void ui_mock_live(int mode)
{
    mock_live = mode > 2 ? 2 : mode; lv_fail_place = mode == 3; lv_run = mode == 4;
    if (!lv_run) lv_phase = 0;
    ui_live = mode ? &m_live : 0;
}
// The running game's clock (frames): > 0 moves something in its picture.
void ui_mock_live_tick(void) { if (lv_run) lv_phase++; }
// It ended by itself, or was frozen (mode 2 semantics from here on).
void ui_mock_live_end(void) { lv_run = 0; lv_phase = 0; }
// The size the "game" was last told to render at (a place with rest), and how often.
int ui_mock_live_rest(int wh[2]) { wh[0] = lv_rest[0]; wh[1] = lv_rest[1]; return lv_rest_calls; }
// What the "kernel" shows under the dashboard's plane: 1 and the rectangle
// when the plane is presented with per-pixel alpha and a view is placed.
int ui_mock_live_under(int rect[4], const char **id)
{
    for (int i = 0; i < 4; i++) rect[i] = lv_place[i];
    *id = mock[2].id;
    return lv_alpha ? (lv_place[2] ? 1 : 2) : 0;
}
#endif

// ---- licence and links (pin_shell.h PIN_SHELL_HAS_LICENCE): Quake is a full
// entry (a GPL port with parts and a long text), every fifth game says nothing
// (a package from before the fields), the rest are short MIT entries.
#ifdef PIN_SHELL_HAS_LICENCE
const char *pin_shell_link_label(const char *type)
{
    static const char *const k[][2] = {
        { "website", "Website" }, { "source", "Source code" }, { "license", "Licence text" }, { "author", "Author" },
        { "support", "Support" }, { "issues", "Report a problem" }, { "docs", "Documentation" },
        { "community", "Community" }, { "donate", "Donate" },
    };
    for (unsigned i = 0; type && i < sizeof k / sizeof k[0]; i++) if (!strcmp(type, k[i][0])) return k[i][1];
    return "Link";
}
static void lic_link(struct pin_licence *o, const char *type, const char *label, const char *url)
{
    struct pin_licence_link *l = &o->links[o->n_links++];
    snprintf(l->type, sizeof l->type, "%s", type);
    snprintf(l->label, sizeof l->label, "%s", label ? label : pin_shell_link_label(type));
    snprintf(l->url, sizeof l->url, "%s", url);
}
static void lic_part(struct pin_licence *o, const char *name, const char *ver, const char *lic, const char *who, const char *url)
{
    struct pin_licence_part *p = &o->parts[o->n_parts++];
    snprintf(p->name, sizeof p->name, "%s", name);
    snprintf(p->version, sizeof p->version, "%s", ver);
    snprintf(p->license, sizeof p->license, "%s", lic);
    snprintf(p->copyright, sizeof p->copyright, "%s", who);
    snprintf(p->url, sizeof p->url, "%s", url);
    o->parts_total = o->n_parts;
}
static int mock_lic_text(int k, char *buf, int cap)
{
    if (strcmp(mock[k].id, "com.idsoftware.quake")) return 0;
    int at = snprintf(buf, (size_t)cap, "EXAMPLE PUBLIC LICENCE\n                       Version 2 (preview text)\n\n"
                      "This is stand-in text of the length and shape of a real licence, so the reader can be tried: "
                      "long paragraphs, numbered sections, indented lines and a very long word.\n\n");
    for (int s = 1; s <= 60 && at < cap - 400; s++)
        at += snprintf(buf + at, (size_t)(cap - at), "  %d. You may copy and distribute verbatim copies of the Program\xE2\x80\x99s source code as you receive it, "
                       "in any medium, provided that you conspicuously and appropriately publish on each copy an appropriate "
                       "copyright notice and disclaimer of warranty; keep intact all the notices that refer to this Licence "
                       "and to the absence of any warranty.\n\n    a) Section %d, clause a.\n    b) Section %d, clause b: "
                       "https://example.org/a/very/long/address/that/does/not/have/any/space/in/it/section-%d/and/goes/on/for/a/while/yet\n\n", s, s, s, s);
    if (at > cap - 1) at = cap - 1;
    return at;
}
static int mock_licence(int k, struct pin_licence *o, int store)
{
    char u[200];
    memset(o, 0, sizeof *o);
    if (k % 5 == 4) return 0;                                  // an old package: nothing stated
    if (!strcmp(mock[k].id, "com.idsoftware.quake")) {
        snprintf(o->license, sizeof o->license, "GPL-2.0-only");
        snprintf(o->copyright, sizeof o->copyright, "(c) 1996-1997 id Software, Inc.");
        snprintf(o->note, sizeof o->note, "The engine is free software. The game data (pak0.pak) is id Software\xE2\x80\x99s shareware episode "
                 "under its own licence, and is not source code.");
        lic_link(o, "source", 0, "https://pinstant.ezmuze.co.uk/files/source/os-4-dashboard-28/SOURCE.md");
        lic_link(o, "website", "id Software", "https://www.idsoftware.com");
        lic_link(o, "license", 0, "https://www.gnu.org/licenses/old-licenses/gpl-2.0.txt");
        lic_link(o, "issues", 0, "https://example.org/pinstant/ports/issues/new?template=bug_report.md&labels=port%2Cquake&title=Quake%3A+");
        lic_part(o, "Quake engine", "1.09", "GPL-2.0-only", "id Software, Inc.", "https://github.com/id-Software/Quake");
        lic_part(o, "Pinstant SDK", "1.0.0", "MIT", "", "https://pinstant.ezmuze.co.uk/files/source/SOURCE.md");
        lic_part(o, "mbedTLS", "3.6.8", "Apache-2.0 OR GPL-2.0-or-later", "The Mbed TLS Contributors", "");
        lic_part(o, "stb_vorbis", "1.22", "MIT", "Sean Barrett", "");
        lic_part(o, "Shareware episode data", "1.06", "id Software shareware licence", "id Software, Inc.", "");
        o->text_size = 40000;
        static char tmp[64 * 1024];
        o->text_size = mock_lic_text(k, tmp, sizeof tmp);
        return 0;
    }
    snprintf(o->license, sizeof o->license, "MIT");
    snprintf(o->copyright, sizeof o->copyright, "(c) 2026 %s", mock[k].creator);
    snprintf(u, sizeof u, "https://github.com/example/%s", mock[k].creator_id);
    lic_link(o, "source", 0, u);
    if (store) {
        snprintf(u, sizeof u, "https://%s.example.org", mock[k].creator_id);
        lic_link(o, "website", 0, u);
    }
    lic_part(o, "Pinstant SDK", "1.0.0", "MIT", "", "");
    return 0;
}
int pin_shell_app_licence(int i, struct pin_licence *o)
{
    if (!o) return -1;
    if (i >= installed_n() && i < pin_shell_app_count()) { memset(o, 0, sizeof *o); return 0; }   // (the large library, the tab apps)
    if (i < 0 || i >= installed_n()) return -1;
    return mock_licence(i, o, 0);
}
int pin_shell_app_licence_text(int i, char *buf, int cap)
{
    if (!buf || cap < 2 || i < 0 || i >= installed_n()) return -1;
    buf[0] = 0;
    return mock_lic_text(i, buf, cap);
}
int pin_shell_store_licence(int s, const char *id, struct pin_licence *o)
{
    (void)s;
    static struct pin_store_detail d;
    int st = pin_shell_store_detail(id, &d), k = find(id);
    if (st) return st;
    if (k < 0) { memset(o, 0, sizeof *o); return 0; }         // a bridged entry: nothing stated
    return mock_licence(k, o, 1);
}
int pin_shell_store_licence_text(int s, const char *id, char *buf, int cap)
{
    (void)s;
    int k = find(id);
    if (!buf || cap < 2 || k < 0) return -1;
    buf[0] = 0;
    return mock_lic_text(k, buf, cap);
}
#endif

#ifdef PIN_SHELL_HAS_DASHBOARDS
#ifdef TEST_MINIMAL_DASH
static int selected_dashboard = 1;
#else
static int selected_dashboard;
#endif
int pin_shell_dashboard_count(void) { return 2; }
int pin_shell_dashboard_get(int i, struct pin_dashboard_info *out) {
    if (i < 0 || i > 1) return -1;
    *out = i ? (struct pin_dashboard_info){"org.pinstant.minimal-dash","Minimal Dash",1,selected_dashboard}
             : (struct pin_dashboard_info){"org.pinstant.dashboard","Pinstant Dashboard",51,!selected_dashboard};
    return 0;
}
int pin_shell_dashboard_install(const char *id) { (void)id; return -1; }
int pin_shell_dashboard_can_open_once(void) { return 1; }
int ui_mock_once_calls;
int pin_shell_dashboard_open_once(const char *id) {
    if (strcmp(id,selected_dashboard?"org.pinstant.dashboard":"org.pinstant.minimal-dash")) return -1;
    ui_mock_once_calls++;
    return 0;
}
int pin_shell_dashboard_select(const char *id) { selected_dashboard = !strcmp(id,"org.pinstant.minimal-dash"); return 0; }
#endif
