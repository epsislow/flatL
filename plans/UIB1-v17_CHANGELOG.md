# UIB1-v17 — Per-session dirty/coalesced redraw scheduler foundation

## Changes

- Added `flat_uibash_redraw.h` / `uibash_redraw.c` with per-session interval,
  invalidation generation, draw claim, finish, and cancel primitives.
- Multiple invalidations before a frame coalesce into one generation.
- First dirty frame is immediately eligible; later frames respect the explicitly
  configured positive interval from the previous completed frame.
- Invalidation during an active draw remains pending after that draw completes.
- A cancelled/failed draw does not consume dirty state.
- Terminal `enter` starts a fresh redraw epoch while preserving the configured
  interval.
- Added `018_redraw_scheduler` deterministic Core regression test.
- Updated native and WASM source lists and the roadmap.

## Deliberately not included

- No public `redrawInterval` option or `setRedrawInterval()` API is declared;
  their exact public contract is still unresolved.
- No default interval or zero-interval semantics are invented.
- No runtime render-manager integration, draw callbacks, widget rendering, or
  automatic output flush is added. Output flush belongs inside the eventual
  redraw cycle, not an independent periodic timer.
- Input polling and UDE delivery are unchanged.

## Validation

- `make test-uibash-redraw TEST_BIN=/tmp/uibash_redraw_scheduler uibash=1` — PASS.
- `bin/run_tests uibash -v -o` — 18/18 PASS.
- Additional build/patch/archive checks: pending.
