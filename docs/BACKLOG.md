# Dashboard backlog

Faults and wishes that wait for a later dashboard version. Nothing here is
fixed on the release branch. Add the newest section at the top; say how the
fault was seen so it can be reproduced.

## For the version after v29: faults seen with bridged games

Seen on a Pi 400 on 10 December 2026 while checking the folder bridge
(`org.pinstant.bridge.folder` 1, dashboard 28): a ROM placed in the bridge's
folder, installed from Settings > Stores, started, updated and removed.

1. **The in-game overlay and the quit dialog show the internal id, not the
   title.** A bridged game's overlay header and "Quit <name>?" read
   `tiles-test-e262a8` (the last part of `bridged.folder.tiles-test-e262a8`)
   where the library tile shows the title from the bridge's catalogue.
   Wanted: the same title everywhere, taken from the installed manifest.

2. **`<id>.origin.json` stays after an uninstall.** After removing the game,
   `card:pinstant/games/bridged.folder.tiles-test-e262a8.origin.json` was still
   on the card; the package folder was gone. The file is written by the
   install (`pinsys_install.c`, `pinsys_stores.c` `origin_path`). Either the
   uninstall (`pinsys_uninstall`, SDK) removes it or the dashboard does after
   a successful uninstall; decide which and note it in the SDK if it is the
   library. A leftover origin can make a later sideload of the same id look
   store-installed.

3. **`pinctl ui dashboard.settings.storage` opens Settings > System.** The
   cause is not found yet. The names in `ui_debug_navigate` (`src/ui/ui.c`,
   `sections[]`) are in the order of the `SET_*` enum, so the lookup itself
   looks right; the list on screen is drawn in another order (`ord[]` in the
   Settings screen), which is the first place to look. Check every
   `dashboard.settings.<name>` target against the section it opens and add a
   host test for the table (`test/ui_host/DEBUG-NAVIGATION.md` lists the
   targets).

   Checked 2026-12-11 on the host preview (branch `list-ui`): not reproduced.
   `debug_routes.tour` already asserts all eight `dashboard.settings.<name>`
   targets (section and focus id), and the route from Home, from Games and
   from another Settings section each open Storage with the focus on its
   row, also after two seconds. The request reaches `ui_debug_navigate` as
   the text pinctl sent (`src/main.c`, 40 characters, enough for every
   target). So it is not the table. Still to check on a console: whether
   something moves the focus after the route is taken (a mouse pointer
   resting over the System row is the first suspect: hover takes the focus),
   by reading the section straight after the command and again a second later.

4. **A game can be uninstalled only from Settings > Storage.** The dialog
   with "Uninstall" (`open_app_dlg`) opens from the Storage list alone. The
   game's details page and the library tile menu have no way to it. Wanted:
   "Uninstall" on the details page, with the same dialog.

   Done on branch `list-ui`: the installed game's page has "Manage", which
   opens that dialog (`list_tour.txt`).

5. **"Update" on a sideloaded package did nothing useful with "All stores"
   selected.** With more than one store on (a store and bridges count), the
   only answer was a "Choose a store" toast. Fixed on branch `list-ui`:
   `request_store_update` asks each store that is on (bridges left out) and
   attaches the package to the one that has it, newest version first; the
   confirm dialog names that store. When none has it the toast says so and
   points to Settings > Stores. Test: `test/ui_host/sideload_all_stores.tour`.

6. **`pinctl ui dashboard.details <engine id>` opens the Storage dialog with
   "Uninstall".** Not an off-by-one: it is what `ui_debug_navigate` is
   written and documented to do (`test/ui_host/DEBUG-NAVIGATION.md`,
   `debug_details.tour`): a game opens its page; an app, an engine, or a game
   whose engine is missing has no page of its own, so the route opens the
   "installed inspector", which was the Storage action dialog.

   Done on branch `list-ui` (user decision, 2026-12-11: a page of its own):
   engines, apps, screen savers and bridges have a page (`PG_ITEM`), reached
   from `dashboard.details`, the Storage list (the I key on a row, or
   "Details" in its menu), Settings > Engines (I on a row), a game page's
   "Runs on" row and "On this console" on the store page of something
   installed. Tour: `test/ui_host/item_tour.txt`.

7. **Every resume of Quake or Doom asked "Your saves changed since you
   suspended".** Kernel cause: the game held in RAM (a Home hold, or
   "Dashboard" in the mini-dash: `loader_request_suspend_ram`, no card
   write) is listed with the flag of its *card* entry.
   `applife_suspend_list` (kernel `src/kernel/applife.c`, the `ram_key`
   block) sets `in_ram`, `valid`, `reason` on the matching card entry but
   keeps its `saves_changed`, and `suspend_scan` (`src/kernel/suspend.c`,
   the `e->valid` block) computes that flag against the digest in the card
   snapshot's header, i.e. the older suspend the game was resumed from.
   Games write their settings as they stop (Doom: `M_SaveDefaults` on
   `PIN_EV_SUSPENDING`), so after one resume from the card the flag is set
   on every later Home press. Kernel fix: clear `saves_changed` in that
   block (the RAM copy is the newest state). Dashboard fix on `list-ui`:
   no question for an `in_ram` entry (`susp_saves_ask`, test
   `debug_resume.tour`).

8. **Remote keys sent right after `pinctl ui overlay.game` were dropped.**
   Kernel cause: `h_debug_navigate` opens the overlay at once
   (`sysui_overlay_open`), but the overlay reads keys only from its first
   frame in the program's pause loop (`abi.c`, `sysui_overlay_frame`).
   Until the program reaches it, its own `poll_input` drains the reports
   and skips pressed keys because the overlay is active; and that first
   frame ignores a key already down (`sysui_open` sets `held = ~0u`, "wait
   for a full release", meant for the opening Home press). pinctl fix (SDK
   branch `pinctl-overlay-wait`): `ui overlay.*` returns once the overlay's
   plane (HVS slot 3, drawn in that first frame) is up, or gone for
   `overlay.close`. A kernel fix would skip the release wait when the
   overlay is opened by a remote request.
