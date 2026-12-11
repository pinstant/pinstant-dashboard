# Badge

Small status labels on tiles, store tiles and detail pages. Each one pairs an icon with a word.

| Variant | Meaning |
|---|---|
| `--update` | an update is available (`info`) |
| `--new` | new to the store or newly installed (`success`) |
| `--suspended` | the game is suspended and can resume (glass, pause icon) |
| `--free` | price tag in the store |
| `--installed` | already on this card |
| `--age` | age rating, e.g. PEGI 16 |
| default | neutral info, e.g. "Downloading 42%" |
| `--danger` | a problem, e.g. "Card not inserted" |

Badges are 34px tall with 18px bold text, the minimum `caption` size. Put at most two on a tile, in the top-left corner.
