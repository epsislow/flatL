# UIB1-v16 — public output and ANSI positioning API

## Changes

- Added `uibash.write(termId, text)` to append text at the current cursor.
- Added `uibash.writeAt(termId, x, y, text)` to append a cursor move and text
  atomically. Coordinates are 1-based column/row and validated against the
  active terminal lease dimensions.
- Added `uibash.moveCursor(termId, x, y)`.
- Added `uibash.clearLine(termId, y)` and `uibash.clearScreen(termId)`.
- Added `uibash.cursor(termId, visible)`.
- Added `uibash.flush(termId)`, returning the number of bytes accepted by the
  nonblocking terminal backend. Pending bytes remain queued for later flushes.
- Added a terminal-lease size accessor used for coordinate validation.
- Added PTY integration case #17 to verify the exact emitted ANSI byte stream.

## Validation

- Pending until the full UIBASH suite and build matrix complete.

Validation completed:

- `make flc -j2 uibash=1` — PASS.
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0` — PASS.
- `bin/run_tests uibash -v -o` — 17/17 PASS.
- FLC and FLVM builds with `uibash=0` and reduced optional dependencies — PASS.
- POSIX-disabled terminal backend and UIBASH module compile with `FLAT_WASM_BUILD=1` — PASS (stub compilation only; not a full Emscripten build).
- Patch application and archive integrity checks — pending packaging.
