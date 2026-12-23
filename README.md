# Pinstant Dashboard

The official installable Pinstant shell, app ID `org.pinstant.dashboard`. It is a standalone SDK application with its own source, design system, artwork and tests. It owns Home, Games, Emulated, Apps, Store, Settings, collection artwork, shell policy and navigation. It asks the kernel to perform privileged operations using the public SDK shell contract.

## UI scale

Use Settings > Theme > UI scale to change the full dashboard in 25%
steps from 100% to 200%. The default is 100% except on PS101 (200%).
The dashboard stores `ui_scale` separately from `text_scale` in theme.json.
Embedded builds can use the load and save hooks in ui.h. The dashboard
keeps the physical output size and maps pointer positions and clipping
to the scaled layout. Games retain their own video settings.

Run the regression tour after building the host preview.

```sh
UI_HOST_THEME='{"ui_scale":200,"glass":"off"}' /tmp/uih/ui_host /tmp/uih/out test/ui_host/ui_scale.tour
```

## Shared dashboard library

Both Store shells link the same static SDK path library, `pindash` in
[lib.json](lib.json). The standard [entry point](main.c) requests the
full layout. [Minimal Dash](minimal/main.c) registers a four-card shelf
and draws its own headings. Both share the catalogue, art cache, focus
and hints, game and Duo launch, resume, details pages, app tabs, Store,
Settings, dialogs and updates. No shared library has to be installed on
the console. An update to shared code takes effect in a shell when it
is rebuilt and published.

The Pi 400, PC64, R40 and PS101 use the same screen and navigation code.
Embedded hosts call `ui_bind_services` before `ui_init` to describe their
Store access, delivery method, network and update services. The 4:3 host
uses a 1920 by 1440 logical canvas. At 200% this becomes 960 by 720.
The full and minimal Store packages target the Pi 400.

Run the host preview with `UI_HOST_SERVICES=1` to check an offline
controller profile and reject incomplete service tables. Use
`UI_HOST_WIFI=1` to exercise the network page with a simulated radio.

## Build

Use the sibling SDK with dashboard selection support. Run these from
the platform checkout. Each project has a separate manifest and lock.

```sh
python sdk/tools/pin.py package dashboard --locked
python sdk/tools/pin.py package dashboard/minimal --locked
```

Install Minimal Dash from the system Store with a game card present
for the download cache. **Apps > Installed dashboards** lists the local
dashboards and their versions, including the current one. Open a card
with A or X. On systems that support **Open once**, that action opens
the chosen shell for one session. Restarting returns to the saved dashboard,
including its version pin. For a permanent switch choose **Make default**. Confirm to open it immediately
and at startup. You can also switch in **Settings > System**. Both
packages stay on the system drive.

Press **X** (keyboard **I**) on an app, native game or cart for Details.
**Y** (keyboard **R**) opens Play Duo for supported games. A still opens
apps and plays games. Wi-Fi keeps X for rescanning.

To add a layout, point a new shell project's `pindash` dependency at
this directory. See [pindash.h](src/ui/pindash.h) and the Minimal Dash
entry point. Keep each shell ID and version sequence independent.

## Source layout

- `src/main.c` connects OS services and input to the library.
- `src/ui/` holds screens, focus handling, artwork and the TV renderer.
- `art/make_media.py` and `art/minimal.py` generate the Store assets.
- `test/ui_host` uses the host renderer and a mock shell.

## Test

On a Linux/WSL host, with a sibling SDK or PINSTANT_SDK set to an absolute SDK path:

```sh
bash test/ui_host/build.sh
MINIMAL_DASH=1 OUT=/tmp/compact bash test/ui_host/build.sh
/tmp/compact/ui_host /tmp/compact/out test/ui_host/minimal.tour
/tmp/compact/ui_host /tmp/compact/out test/ui_host/switch_dashboard.tour
/tmp/uih/ui_host /tmp/uih/out
python test/ui/test_system_cache.py
python test/ui/test_group_headers.py
python test/ui/test_art_budget.py
UI_HOST=/tmp/uih/ui_host python test/ui/test_look.py
```

The host harness generates capture files and can replay test/ui_host/*.tour scripts, using mock data rather than real devices or stores. The package is independently validated by pin check during packaging. On-console testing and publishing are separate steps.

## License

Dashboard code is GPL-2.0-or-later (it links no GPL-2.0-only code; the console OS image that bundles it is GPL-2.0-only as a whole, because of parts of the kernel). See LICENSE and src/ui/fonts/OFL.txt. Third-party files retain their original notices. The original UI history and wrapper history have both been imported as Git ancestry, not flattened.

## Large libraries and artwork streaming

The catalog and focus lists grow with installed software, rather than truncating after 64 entries. The kernel's registry and SDK's paginated scan also grow, so items beyond 256 can be launched on the matching firmware.

Installed artwork cache keys include a content identity derived from the package's file SHA-256 (legacy packages fall back to path/version). Version-only updates preserve unchanged artwork. Thumbnail preparation fits the long side before choosing power-of-two sizes; a typical 600x900 cover uses 256x512 instead of 512x512. Prepared RGBA tiles stay in a bounded CPU LRU and are quickly reuploaded after GPU eviction. Grid tiles use bilinear filtering without generating new mip levels. The graphics backend still reserves a full mip chain, which is included in the GPU budget. Visible art has precedence; the nearest offscreen row is prefetched cooperatively after a frame if no visible upload was needed.

The texture budget scales with the viewport and heap, up to 64 MiB on the normal console; the prepared CPU cache is capped at 96 MiB and adjusted for heap capacity. These are bounds, not a promise that every title's texture stays resident. GPU-compressed textures are not currently supported end-to-end by PGL: the front end converts every texture to RGBA32, although the V3D register definitions include compressed formats. A future compressed texture implementation needs a format-aware uploader, tiling/sampling support and quality/performance tests.

Live view (stills of suspended games and the card-to-screen morph, `src/ui/ui_morph.h`): `cc -O2 -o /tmp/morph_test test/ui_host/morph_test.c -lm && /tmp/morph_test`, then `/tmp/uih/ui_host /tmp/uih/out test/ui_host/live_tour.txt` (the frozen game's picture under a hole in the dashboard's plane) and `test/ui_host/live_still_tour.txt` (stills only, the kernel refusing the plane, reduce motion). Both print `MORPH ... PASS` lines and write the frames as PPM. Host-tested only. Two host checks fail the same way without the live view changes (on `82a2b11`): `nav_tour.txt` (`PAGES FAIL: 0 open, want 1` after `system_page`) and `glow_tour.txt` (`GLOW FAIL: item 1205 not drawn`).

Live view and Store Bridge together (`test/ui_host/seam_*_tour.txt`): the live-view mock and the bridge mock in one run, each feature's own tour replayed after the other's state is set up (`seam_live_then_bridge`, `seam_bridge_then_live`, `seam_live_then_chips`, `seam_still_then_susp`). They must print no `FAIL` line. Host-tested only.

Regression: `python test/ui/test_thumbnail_streaming.py`, `python test/ui/test_art_budget.py`, and `PINSTANT_UI_LARGE_LIBRARY=1200 /tmp/uih/ui_host /tmp/uih/out test/ui_host/large_library.tour`.

## Lists

`src/ui/ui_list.h` is the dashboard's list: many rows of one layout in a scrolling panel, for what used to be a stack of row buttons down a page. It lives in the dashboard, not the SDK: the SDK's shell library (`libpinshell`) carries data, not widgets, and the list is built from this UI's own pieces (focus items, the ring, surfaces, type styles).

- **Row:** picture or icon, title, a second line, an optional pill, a right-aligned value, a chevron when OK opens something. The owner fills a row in `get()`, which is called only for rows on screen.
- **Virtualised:** a frame lays out the rows in the viewport plus two each side (and the focused row's neighbours). With 19 rows or 1 219 the Storage list lays out 8 to 12 rows a frame (`list_stress.tour`).
- **Keys:** Up/Down as everywhere (rows are ordinary focus items, so the ring and the mouse work); PgUp/PgDn or the triggers move a page; Home/End; holding Up/Down speeds up to 2, 4, then 8 rows a step. The focused row is kept in view with the usual smooth scroll; a jump scrolls at most two viewports.
- **Sections:** `header(i)` names a section starting at row i; the current one stays at the top while its rows scroll. A scrollbar shows when there is more than a viewport. Loading (`count < 0`), error and empty states are drawn by the list.
- **Sorting and filtering** are the owner's: an order array over its data, built again only when something changed (`version`), never per frame. Nothing in the list reads the card; a row's picture comes from the texture cache, and a moving list asks for no new ones.
- **Row actions:** OK on a row. For an installed thing that opens the menu it always had (Uninstall, Uninstall and delete its saves, Clear saves, Delete the suspended game, Move); `ulist()` also reports the extra-action key (pad X, keyboard R) for an owner that wants a second action.

Used by Settings > Storage (everything installed, sort by size, name, kind or last played, filter by kind, then the card's actions and the other devices), Settings > Stores, and the links and third-party parts of the "Licence & links" page. An installed game's page has a "Manage" button that opens the same menu. Tours: `test/ui_host/list_tour.txt`, and `list_stress.tour` with `PINSTANT_UI_LARGE_LIBRARY=1200` (its `u:` steps assert how many rows a frame lays out and where the focus is, and time frames on the host).

**Pages of installed things.** A game has its page; an engine, app, screen saver or store bridge has one too (`draw_item_page`): what it is, where it came from (a store, or sideloaded), version, size, licence and links, "Manage" for the action menu, and for an engine the systems it plays and a list of the installed games that run on it, each opening its page; where a system has several engines, a row leads to each of the others. Ways in: the I key on a Storage row or "Details" in its menu, I on a row of Settings > Engines, "Runs on" on a game's page, "On this console" on the store page of something installed, and `pinctl ui dashboard.details <id>`. Tour: `test/ui_host/item_tour.txt`.

Not converted: Settings > Engines (each row is a Left/Right choice, which the list's rows are not; it still stops at the bottom of the screen), the dashboard version dialog (a short list inside a dialog), the screen saver chooser (a grid of previews).

## Carts, a system's page and the hero background

**Hero background.** Whenever the focused item is a game, cart or app with art (or a system's tile on Carts), its hero fills the screen as the page's background on Home, Games, Carts, a system's page, Apps, the Store, the library and every detail page: 16:9, cover-scaled with the top right kept (`ugfx_image_cover_at`, as the SDK hero art guide says), darkened from the left and the bottom (`hero_scrim`), crossfading over `motion-hero` (`bg_hero` in `src/ui/ui.c`). It is the frame's first draw and opaque, so the background is not drawn under it. Without art the normal background shows. The old top bands (Home 700 px, detail pages 600 px) are gone; the Store's featured banner stays a panel. Store screenshots fill their 16:9 thumbnails and the 1600x900 viewer, cropped the same way (top right kept), never stretched.

**Carts** groups carts by system. Each shelf has a full-width wordmark banner above it showing the current engine and cart count. Select the banner with OK or I to open the system page. Down moves into the shelf, Left and Right browse its carts, and Up returns to the banner. "Jump to system" focuses the chosen banner.

**A system's page** (`PG_SYSTEM`): all its carts in the games grid under a toolbar: the engine that runs them (OK opens a list of the installed engines that can, to switch the system's default engine with `pin_shell_format_set_default`, as Settings > Engines does; with one engine OK opens its page, with none it looks for one in the store), the order (name A to Z, Z to A, recently played, recently added, largest), a search field (the keyboard or the OS keyboard) and filter chips (played, not played yet, suspended, and the carts' categories). The list is rebuilt only when one of these or the library changes. Back returns to Carts with the system's banner focused. Tour: `PINSTANT_UI_LARGE_LIBRARY=30 PINSTANT_UI_MOCK_CARTS=1 ui_host out test/ui_host/carts_systems.tour` (the mock's extra library entries become NES and Atari 2600 carts); `test/ui_host/carts_perf.tour` with `UI_HOST_STATS=1` for the predicted GPU cost per screen.

## Microapp tabs

An app's manifest can give it a tab of its own: `"tab": {"id": "media", "title": "Media", "icon": "play"}`. Apps that use the same id share the tab. With `"hide_from_apps": true` the app also leaves the Apps tab (the SDK's `docs/microapp-tabs.md` has the full rules). The shell reads the two fields from each installed `manifest.json` when the apps change (`ui_app_tab` in `src/main.c`, the parser is `ui_app_tab_parse` in `ui.c`).

- **Order.** App tabs appear between Store and Settings, sorted by title. Known ids have built-in names (`media`, `social`, `music`, `video`).
- **Icons.** The top bar shows each tab's icon and the active tab's title. A tab without a known icon gets an initial badge.
- **Overflow.** The bar holds up to six app tabs. With more than six, the first five get individual tabs and the rest share **More**. The bar shifts left if needed to clear the status icons and clock.
- **One app.** The tab is that app: its picture, what it is, Open and Details. OK opens it over the dashboard, as from Apps.
- **Several apps.** A row of chips. The focused chip picks the app shown, and the choice is remembered in `tabs.json` in the dashboard's folder, written 2 s after the last change.
- **Uninstall.** Uninstalling a tab's last app removes the tab. If it was on screen, Home takes its place.
- **Controls.** Back, the bumpers and the hints work as on every tab.
- **Debug route.** `dashboard.tab.<id>`.

Tour: `test/ui_host/microapp_tabs_tour.txt`. It uses the mock's `Z:tabs,on|many|rm,<id>|off`, and asserts with `Z:tabs-want,<titles>` and `Z:tabs-apps,<id>,<0|1>`.

## Look: glass and the focus highlight
Glass blur adjusts in 1% steps. The dashboard saves the exact percentage as `glass_blur_pct` and keeps `glass_blur` rounded to the mini-dash scale.
At zero, glass uses tint alone. Card glass uses a 480×270 worker-filtered
picture. Changing the slider leaves the main wallpaper texture in place.

For live glass, build with SDK branch `glass-fine-7.2` (74d46c0) or later
with PGL_FX_FINE_BLUR. The dashboard uses two filter passes at 1/8 resolution.
The top bar copies just the top 160 pixels unless a toast or dialog needs a
full backdrop. Older SDKs use the original spread range. Run
`UI_HOST=/tmp/uih/ui_host python3 test/ui/test_glass_precision.py` to check
legacy values and a saved 1% adjustment. Run the glass_blur_tour.txt host
tour for captures at 0%, 50% and 100%.


Settings > Theme > Style. Saved in `theme.json` as `"glass"` (`off`, `simple`, `blur`), `"highlight"` (`outline`, `smoke`) and `"effects"` (`balanced`, `high`); the kernel's parser ignores these keys.

- The selected tab and the selected settings section are a lit pill (`raspberry-lit`), never an underline.
- **Glass: Simple** is a see-through tint with a 1 px rim and edge on the tab bar, the status pill, buttons, chips, the search field, dialogs and toasts; panels and rows get the tint at `glass-panel` strength. No GPU effect is involved. **Off** is the flat look.
- **Glass: Blurred** (default) and **Highlight: Smoke ring** (default) are drawn by pgl's effect programs (`<pgl/pgl_fx.h>`). They are offered only when the SDK the dashboard was built with has them and the GPU has not failed them in this run. Blur is only ever on the small surfaces; with it, lists scroll on under the top bar. The ring glides to a near neighbour (`motion-ring-travel`) and thins out and gathers again on a long jump or a change of screen (`motion-ring-reform`). Reduce motion keeps the ring still and skips both moves.
- **The light theme's ring** is the outline's accent rim, solid, with a short soft smoke round it; the dark theme's is the glowing "portal".
- **Defaults**: Blurred glass, the smoke ring, High (the user's choice on 2026-12-10 after seeing them on a Pi 400; before that Simple glass and Balanced). A `theme.json` without the keys gets these; a file that names a choice keeps it. Measured on a Pi 400 with the SDK's `samples/fillcost` (2026-12-10): the ring costs 7.2 ms of GPU time per million pixels of its band, 0.5 to 2.3 ms a frame at full size depending on what is focused, on frames that take 5 to 9 ms today; each blurred copy of the screen costs about 1.5 ms and a frame needs two to four, which is the cost of the Blurred default. If effects cannot be used (an SDK without them, or a GPU fault in this run) the dashboard shows Simple glass and the outline.
- **The tab bar and status pill** keep less of what is behind them than other glass (`glass-keep-bar`, 18%) so their labels read over any artwork: worst label contrast over white, black, checker, stripes and noise artwork is 4.6:1 or better in both themes (it was 1.2:1).
- **Copies of the screen** for blurred glass: one for glass in the content, one for the bar; dialogs and toasts reuse the bar's copy and add the dialog's shade themselves (`ugfx_backdrop_dim`). A dialog's glass therefore does not show its own shadow or anything drawn after the bar.
- **Effect quality**: Balanced redraws each off-screen pass every second frame, taking turns so no frame carries them all, and draws the ring at half size; High does everything every frame at full size.

All drawing is in `src/ui/ui_gfx.c` (`ugfx_surface`, `ugfx_smoke_ring`); `ui.c` names what each surface is and sets the look once a frame (`look_apply`).

**Restarts.** A GPU fault restarts the console and the dashboard gets no error, so effects are on trial for their first 300 frames after a start: the file `fx_trial` (beside `theme.json`) holds `1` during the trial. A dashboard that starts and finds `1` falls back to Simple glass and the outline, saves that and shows a toast. If pgl itself reports a failed GPU job or allocation, effects stop for the rest of the run and Settings says so. Known gap: switching the console off inside the trial's first seconds reads as a fault at the next start.

**Host preview.** `test/support/pgl` carries pgl's front-end and effect programs in C (copied from the SDK by `tools/sync_pgl_host.py`; `--check` compares), and `pgl_soft.c` runs the same passes at the same sizes as the GPU back-end. `UI_HOST_THEME='{"mode": "dark", "glass": "blur", "highlight": "smoke"}' ui_host out tour.txt` renders with them. What a preview cannot show is the GPU's rounding, its texture filtering and its speed. Test: `UI_HOST=/tmp/uih/ui_host python test/ui/test_look.py`.

**Drawing cost.** `src/ui/ui_gfx.c` leaves out what cannot be seen: the full-screen background in the clear colour, the part of a tile's shadow under its opaque artwork, the texture on large flat fills; and blurred copies are kept while what is behind them is unchanged (`PGL_FX_IF_SAME`, SDK). `ugfx_test_cuts(0)` (preview: `UI_HOST_NOCUTS=1`) draws everything the long way, to compare: frames differ by at most a few pixels by one level in a shadow's edge. `python test/ui_host/fill_table.py <ui_host>` prints, per screen and look, the pixels shaded per category of drawing and the GPU time they predict at the rates measured on a Pi 400. `test/pi_bench` is the same drawing code with the mock shell's data as an ordinary app that times the GPU per screen and look on the console and writes `DASHBENCH` lines to the log (build steps in its `src/main.c`); it reads and writes nothing of the console's. Measured 2026-12-10 on a Pi 400: Home 9.7 ms before the cuts and 6.0 ms after with the plain look; 14.0 and 7.0 ms with smoke ring and blurred glass at High; worst frame while scrolling 10.4 ms; no late frame in 9 554.

Ring audit (`test/ui_host/ring_audit_tour.txt`, steps `f:`, `w:` and `l:` of the harness): walks Home, the tabs, the grids, a game page and Settings and, for every focused item, compares the frame with the highlight against the same frame without it (`ui_test_hide_focus`). The highlight must be there on all four sides, centred on the item within 2 px, hug its edge, and not move between two frames running, with the smoke ring (Balanced and High, simple and blurred glass) and with the outline. `/tmp/uih/ui_host /tmp/uih/out test/ui_host/ring_audit_tour.txt` ends with `0 nav failure(s)` when all pass. The host draws with a software back-end, so this covers the dashboard's own placement; what the console's GPU back-end does with a half-size layer is checked in the SDK (`tests/host/run_pgl_fx_tests.py`, the viewport offsets).

