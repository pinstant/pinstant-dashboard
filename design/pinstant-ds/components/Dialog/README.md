# Dialog

A modal panel over a dimmed dashboard (`scrim` plus a slight blur). Use it for anything that needs a decision or an acknowledgement.

- **Acrylic body:** the panel is `glass` (translucent carbon) with `blur-glass` and a light saturate, so the dimmed dashboard shows through softly. 960px wide, `radius-xl`, 56px of padding, and body text in `ink-muted`.
- **Header:** `ps-dialog-head` puts a 64px icon square and the title (48px) on one line, so the icon never takes a row of its own. An optional badge (such as "Step 2 of 2") can sit at the end of the line.
- **Button footer:** `ps-dialog-actions` is a separate band across the bottom of the dialog, in the darker `glass-deep`, with a hairline above it and 56px of space between it and the body text. Danger dialogs tint the band slightly red. Use `ps-dialog-actions--split` to push the safe and risky buttons to opposite ends.
- **Spacing:** buttons in `ps-dialog-actions` sit `space-6` (48px) apart and are at least 240px wide, so a player can't hop onto the wrong one by accident. Choice blocks sit `space-4` (32px) apart in `ps-dialog-choices`.
- **Choices:** for two real options (Use this card / Format card), use large `ps-choice` blocks with a one-line explanation under each.
- **Danger:** `ps-dialog--danger` adds an `error` outline and a red icon. **Cancel is focused by default.** The destructive button names what it destroys. Format is a two-step flow: choose, confirm, then a progress screen.
- **Notices** (save conflict, card from a newer system) have a single OK button.
