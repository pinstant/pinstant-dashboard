# GameTile

The 16:9 card-art tile used on shelves and in grids. The focused tile grows by `focus-scale` and glows.

- **Art:** the game's Card image (16:9), rounded `radius-lg`. The `ps-tile-shade` gradient is added under any title text.
- **States:** focused (`ps-focus`); Suspended badge; `ps-tile--off` for games that aren't on the inserted card (greyscale art plus a "Card not inserted" note); store tiles with a Free, Installed, Update or Downloading badge and a meta block underneath (title, creator, stars, age rating, size).
- **Sizes:** 384px wide on Home shelves, 448px in the Games grid. Use `ps-cover` (2:3) for the covers view and `ps-icon` (1:1) in lists.
- The consumer provides the art, the title, and up to two badges.
