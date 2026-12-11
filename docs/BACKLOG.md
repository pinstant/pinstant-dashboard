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

4. **A game can be uninstalled only from Settings > Storage.** The dialog
   with "Uninstall" (`open_app_dlg`) opens from the Storage list alone. The
   game's details page and the library tile menu have no way to it. Wanted:
   "Uninstall" on the details page, with the same dialog.
