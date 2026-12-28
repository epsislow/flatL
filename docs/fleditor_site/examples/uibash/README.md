# UIBASH examples (FLEditor terminal)

These samples drive the in-page **xterm.js** terminal (`use native uibash`). They work in browser WASM, including mobile, after a build that includes `uibash=1` in `Makefile.wasm`.

| File | Purpose |
|------|---------|
| `wasm_input_keys.fl` | Minimal key echo; good first test for WASM input |
| `024_input_during_draw.fl` | Copy of `test/cases/uibash/024_input_during_draw` — `d` starts draw, `q` quits |
| `025_menu_redraw.fl` | Copy of `test/cases/uibash/025_menu_redraw` — menu with `w`/`s`/`enter`/`q` |

Open a file from the project tree under `examples/uibash/`, set it as the run entry if needed, tap **Run**, then focus the terminal panel to type.

Key handlers must drain `uibash.nextKey()` using the same guard pattern as `025_menu_redraw.fl` (`key != null` block for an empty FIFO).