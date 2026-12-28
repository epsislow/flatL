# UIBASH examples (FLEditor terminal)

These samples drive the in-page **xterm.js** terminal (`use native uibash`). They work in browser WASM, including mobile, after a build that includes `uibash=1` in `Makefile.wasm`.

| File | Purpose |
|------|---------|
| `wasm_input_keys.fl` | Minimal key echo; good first test for WASM input |
| `024_input_during_draw.fl` | Based on test `024` — `d` starts draw, `q` quits; `wait`/`stop` + 025-style key drain for WASM |
| `025_menu_redraw.fl` | Copy of `test/cases/uibash/025_menu_redraw` — menu with `w`/`s`/`enter`/`q` |

Open a file from the project tree under `examples/uibash/`, set it as the run entry if needed, tap **Run**, then focus the terminal panel to type.

Key handlers must drain `uibash.nextKey()` using the same guard pattern as `025_menu_redraw.fl` (`key != null` block for an empty FIFO).

### Mobile keyboards (Gboard / IME)

On Android, the on-screen keyboard often keeps text in an **IME composition** until Enter. FLEditor forwards `compositionupdate` bytes to UIBASH while the terminal lease is active (see `uibash-input-active` in `fleditor.js`), so keys should work **without Enter** after `uibash.enter`. Hard-refresh the browser after upgrading `fleditor.js`.