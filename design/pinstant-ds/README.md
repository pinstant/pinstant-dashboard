# pinstant

**Instant play. Pure performance.**

This is the design language for pinstant, a bare-metal, open-source games console OS for the Raspberry Pi. It is built to remove everything between switching on and playing. Retro, indie and homebrew games run from swappable game cards on a TV. The brand should feel like a commercial games platform, not a Linux distribution or a developer tool. On screen, **the game art is the star and the raspberry focus is the second star**. Everything else stays dark, quiet and large.

## Brand personality

- **Fast:** immediate, responsive and purposeful. Focus moves quickly and screens appear with no splash between them.
- **Powerful:** maximum performance, minimal overhead. Specific numbers, no filler.
- **Approachable:** built for players, not just programmers. Rounded shapes and friendly words.
- **Open:** community-driven, accessible and unrestricted. Show licences and source links with pride.

## Principles

1. **Readable from the sofa.** Design at 1920×1080 for a viewer 2–3 m away. The smallest text is `caption` (18px). Every screen keeps the TV safe margins `safe-x` (96px) and `safe-y` (54px). Art may bleed to the edge; text and controls never do.
2. **Focus is never in doubt.** There is no pointer. Exactly one thing is focused at any time. It gets `shadow-focus` (a void gap, a `raspberry-light` ring and a raspberry glow) and scales by `focus-scale` (1.06), or `focus-scale-row` (1.02) for full-width rows.
3. **Raspberry means identity, focus and interaction.** Use it for the logo, the focus ring, primary buttons, the selected tab, progress and toggles. Nothing else. Keep the brand guide's balance: about **75% dark neutrals, 15% surfaces, 10% raspberry**. A raspberry interface would compete with the games.
4. **Never colour alone.** Every badge and status carries an icon *and* a word: "Update", "New", "Suspended", "PEGI 16". Status icons change shape, not just colour (cloud-check, cloud-sync, cloud-off).
5. **Art first, chrome second.** Panels over art are `glass` with `blur-glass`. Text over art always sits on the `ps-art-fade` gradient or a glass panel.
6. **Sharp energy, soft edges.** The logo pairs a sharp, directional bolt with a rounded enclosure. The UI does the same: rounded containers (`radius-lg` tiles, `radius-xl` dialogs, `radius-pill` chips) with bold, quick motion inside them.

## Logo

The logo is a lightning bolt that also reads as a stylised P, inside a rounded square filled with the raspberry gradient. **The supplied artwork is the master. Never redraw it.** Use the files in Assets › Logos.

| File | Use |
|---|---|
| `pinstant-icon.png` | Primary: the gradient icon. Top bar, store, app icons. |
| `pinstant-icon-flat.png` | Flat `raspberry-core`: low-cost rendering and small icons. |
| `pinstant-symbol-white.png` | Standalone symbol: boot screen, overlays, and reversed on `raspberry-core`. |
| `pinstant-symbol-mono.png` | Monochrome dark symbol: documentation and print on white. |

- **Lockup:** the icon, then the wordmark "pinstant", always lowercase, in Plus Jakarta Sans italic 800 at −0.06em tracking (`wordmark` style). The tagline "Instant play. Pure performance." goes under it in the eyebrow style when there is room.
- **Clear space:** at least 20% of the icon's width on every side.
- **Minimum sizes:** 24×24px for the full icon, 16×16px for the standalone symbol, 120px wide for the complete wordmark lockup. In the TV top bar, the icon is 44px.
- **Never** stretch, rotate, outline, add a drop shadow to or recolour the logo. Never put the focus glow on it.

## Colour

**Signature gradient:** `raspberry-light` #c55a81 → `raspberry-core` #a32258 → `raspberry-deep` #691536, running vertically as on the logo. It fills primary buttons and progress bars (horizontally, deep to light), and may fill promo art and the boot screen. Don't use it on large UI panels.

**Interface neutrals (subtly warm):** `void` #0d0b10 for the main background, `carbon` #17141c for panels, `graphite` #25212b for cards and controls, `slate` #39333f for borders and tracks, `mist` #b8b2c0 for secondary text, and `white` for primary text.

**Functional colours:** `success` #48c78e (synced, installed, New, Ready), `warning` #f2b84b (almost full, caution), `error` #f06464 (removed, erase, format) and `info` #65a9ef (Update available, tips). Fills of these colours always take `on-status` (void) text. All pass 6.5:1 or better.

**Contrast:** `white` text on `raspberry-core` is 7.8:1, and on the light top of the gradient 4.4:1, so button labels on the gradient are 24px bold. The focus ring (`raspberry-light`) is 4.4:1 on void, with a void gap so it also shows on bright art.

## Content fundamentals

- **Voice:** fast, warm and plain, for players, not programmers. Short sentences. Sentence case everywhere, including buttons ("Browse the store", not "Browse The Store").
- **Buttons are verbs:** Play, Resume, Install, Update, Erase card. A destructive button names exactly what it destroys.
- **Say what happens next:** "Suspend & go home (keeps your place)", "Use this card (keeps your files, adds a games folder)".
- **Reassure on errors:** "The game card was removed. Your progress up to the last save is safe."
- **Numbers are specific:** "14 MB of 38 MB · 12 s left", "Saves synced 5 min ago".
- **Name:** always "pinstant", lowercase, even at the start of a sentence.
- **Words for things:** an SD card is a **game card**. The home screen is the **dashboard**. Alternative home screens are **Dashboards** in the store.
- Separators are a middle dot with spaces: `Enter Select · Esc Back`.

## Visual foundations

**Layers.** Dark theme only for now (living rooms). Layers go `void` → `carbon` → `graphite` → `slate`, each a step lighter. Text is `ink` (white), and secondary text is `ink-muted` (mist). A light theme is a future option. Add it as a second theme in tokens.json, not as separate tokens.

**Type.** One family, Plus Jakarta Sans (hosted on Google Fonts). The UI uses two weights, 500 and 700: titles are 700, and body and metadata are 500. Italic 800 is reserved for the wordmark and big brand moments (the boot screen, store promos), echoing the brand guide's italic headline. Load `https://fonts.googleapis.com/css2?family=Plus+Jakarta+Sans:ital,wght@0,500;0,700;1,800`. The scale is `display` 80 · `title-1` 56 · `title-2` 40 · `title-3` 30 · `body-lg` 26 · `label` 24 · `body` 22 · `caption` 18. Use tabular figures for the clock and progress numbers.

**Space.** The base unit is 8px: `space-1` 8, `space-2` 16, `space-3` 24, `space-4` 32, `space-6` 48, `space-8` 64. Tiles on a shelf are `space-3` apart, shelves are `space-6` apart, and the hero sits `space-8` above the first shelf.

**Depth.** Soft, deep shadows: `shadow-tile` for resting tiles, `shadow-panel` for dialogs and toasts. Modals sit over `scrim` with a slight blur. On the Pi, `backdrop-filter` can be slow. If it is, use `carbon` at 94% opacity instead.

**Motion.** Focus moves are quick and springy, about 160–180 ms with `cubic-bezier(.2,.8,.2,1)`. The hero art crossfades over 300 ms when the shelf focus changes. Toasts slide in from the top right over 240 ms and stay for 4 s. Dialogs fade and rise 16px. The boot splash shows the standalone symbol on void and then the gradient icon, with a quick 400 ms flash along the bolt. It stays fast and never makes the player wait for it. Nothing loops while the player is idle except the download progress.

**Layout.** The screen has three bands: the top bar (96px high), the content, and the hint bar (72px high). The top bar has the logo lockup and player on the left, tabs in the middle in a glass pill, and status icons and the clock on the right. Shelves scroll horizontally, and the focused tile stays in a fixed column.

## Game artwork

Every game ships six images. The UI never puts text on top of them without a fade or a glass panel.

| Image | Shape | Used in |
|---|---|---|
| Icon | 1:1, rounded `radius-md` by the UI | lists, toasts, the in-game overlay |
| Hero | ~3:1, subject on the right | Home hero, details, store carousel, with the `ps-art-fade` on the left |
| Logo | transparent | over the left of the hero, max 640×220 |
| Card | 16:9 | game tiles, rounded `radius-lg` |
| Cover | 2:3 | the covers view in Games and Library |
| Screenshots | 16:9 | details strip |

In mockups, the classes `ps-art--embervale`, `--starlit`, `--mosslight`, `--circuit`, `--skymeadow`, `--fractal` and `--quake` stand in for real art. Swap them for `<img>` elements in the product.

## Iconography

24px grid, 2.4px stroke, round caps and joins, no fills except star and sparkle. Icons are drawn at 28px in the top bar, 18px in badges and 44–48px in dialogs. `components/bundle.js` holds the set (`Pinstant.icons`). Write `<i data-ic="name"></i>` and the bundle swaps in the SVG. Icons inherit `currentColor`.

The set covers playback (play, pause, power, moon), cards and network (card, card-missing, wired, offline), sync (cloud, cloud-check, cloud-sync, cloud-off), actions (download, update, trash, refresh, search, plus, camera, bug), people (user, users, user-plus, message), and info (info, alert, star, sparkle, check, ready, clock, globe, code, link, history, gear, home, tv, thermo, keyboard, gamepad, sliders, volume, chevron, folder-plus).

## Focus and input

- Arrows and the D-pad move focus. Enter or A selects. Esc or B goes back. Home or the guide button opens the in-game overlay.
- Focus starts on the most useful thing: Play/Resume on Home, **Cancel** on every destructive dialog.
- Always show the hint bar with the keys for the current screen. Show keyboard keys or gamepad glyphs, depending on the last device used.

## Using this system

Load `tokens.css`, Plus Jakarta Sans and `components/bundle.css`, then `components/bundle.js` for icons. All classes start with `ps-`. Add `ps-focus` to the focused element. The focus engine moves this one class.
