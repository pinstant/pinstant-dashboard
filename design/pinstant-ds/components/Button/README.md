# Button

Big, verb-labelled buttons for the main action on a screen, 72px tall so they read from the sofa.

- `ps-btn--primary` (the vertical raspberry gradient, `white` text): the one main action, such as Play, Resume, Get or Install. Use at most one per screen area.
- `ps-btn--glass`: secondary actions over art (the hero's Details).
- `ps-btn` (default, `surface-2`): secondary actions on surfaces.
- `ps-btn--danger` (`error` fill, `on-status` text): only for Erase or Format, and only inside a confirming dialog.
- `ps-btn--ghost`: low-emphasis actions, such as Cancel beside a big choice.
- `ps-btn--sm` (56px) for rows and dialogs, `ps-btn--icon` for square icon buttons.

Focus adds `ps-focus`: the raspberry focus ring (`shadow-focus`), glow and 1.06 scale. A danger button gets the same focus ring, so focus always looks the same. The consumer provides the label (a verb, sentence case) and an optional leading icon.
