# TopBar

The global top bar: 96px tall, inside the safe margins, on every dashboard screen.

- **Left:** the pinstant logo (the supplied gradient icon at 44px plus the italic wordmark), then the player's avatar and name, or a "Sign in" button.
- **Middle:** the tabs (Home · Games · Store · Library · Settings) in a `glass` pill.
- **Right:** status icons, then the clock. Card: `card` or `card-missing`. Network: `wired` or `offline`. Sync: `cloud-check`, `cloud-sync` (animated) or `cloud-off`. Downloads: a `download` icon with a count. Icons change shape between states, not just colour. A good state is `success`-tinted and a problem is `error`.
- Over hero art, the bar has no background. The tab pill is glass, and the fade behind the hero keeps the left side readable.
