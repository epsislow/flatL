# UIB1-v5 — Session lifecycle transitions

## Changes

- Added `FlatUibashTerm.entered` state to the runtime-owned Core registry.
- Added internal `flat_uibash_term_enter()` and `flat_uibash_term_exit()` transitions.
- Added public native APIs `uibash.enter(termId)` and `uibash.exit(termId)`.
- Successful transitions return `true`; unknown IDs and duplicate/invalid transitions return `false`.
- Operations use the runtime scheduler mutex, consistent with the existing session API.
- Added `test/cases/uibash/006_lifecycle_api`, executed in single-threaded and four-worker VM modes.
- Updated roadmap and test documentation.

## Explicitly not included

No TTY acquisition, termios/raw mode, input polling, key decoding, terminal output, redraw, or terminal restoration is implemented in this iteration. The lifecycle state is host-neutral groundwork; OS terminal resource ownership remains the next backend milestone.

## Validation

- `make flc -j2 uibash=1` — PASS.
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0` — PASS.
- `bin/run_tests uibash` — 6/6 PASS.
- `make BINDIR=/tmp/uib1v5-off-bin flc uibash=0 -j2` — PASS.
- `make BINDIR=/tmp/uib1v5-off-bin flvm uibash=0 -j2 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0` — PASS.
- `git diff --check` — PASS.

The full WASM build was not run in this iteration.
