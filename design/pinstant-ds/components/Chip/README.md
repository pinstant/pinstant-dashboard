# Chip

Pill-shaped filters and sort options (Recent · A–Z · Category · Size, the store categories), plus the top-bar tabs.

- The selected chip is `ps-chip--on`: a `white` fill with `void` text. Selection is shown by fill, focus by the raspberry ring, so the two never get confused.
- Tabs (`ps-tab`) sit in a `glass` pill in the top bar. The current tab gets `ps-tab--on`: a lit pill (`raspberry-lit` with a 1px `glass-rim`), no underline. On the light theme the pill is the accent's core, solid, with white text. The bumpers (LB/RB) or Q/E switch tabs.
- Chips are 52px tall and `space-2` apart. The consumer provides the label and an optional icon.
