# Icon

The pinstant icon set lives in `components/bundle.js` as `Pinstant.icons`: 24px grid, 2.4px round stroke, `currentColor`.

Write `<i data-ic="cloud-check"></i>`. `Pinstant.hydrate()` replaces it with the SVG and keeps its classes and style. You can also call `Pinstant.icon(name)` for an SVG string. Use the sizes from the README: 28px in the top bar, 18px in badges and 44–48px in dialogs.
