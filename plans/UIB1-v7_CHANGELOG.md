# UIB1-v7 — Native terminal input polling

## Changes

- Added `flat_uibash_terminal_poll()` as an internal POSIX backend operation.
- Uses `poll()` with a finite caller-provided timeout and returns raw bytes
  without interpreting escape sequences or assigning key names.
- Reports DATA, RESIZE, EOF and ERROR flags independently; includes current
  terminal rows and columns.
- Uses a duplicated descriptor and lease generation validation so terminal
  release/reacquisition cannot redirect an in-flight poll to a different
  session.
- Handles PTY master disappearance as EOF and clears a no-longer-restorable
  terminal lease on `EIO`/`ENOTTY`, avoiding a stale Core pointer at teardown.
- Added PTY test 008 for timeout, raw bytes, fragmented input, resize, EOF and
  terminal disappearance cleanup.
- Did not modify `bin/run_tests`; successful tests remain silent apart from
  the runner's normal progress markers.

## Validation

- `make run_tests -j2`: PASS.
- `make flc -j2 uibash=1`: PASS.
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0`: PASS.
- `bin/run_tests uibash`: 8/8 PASS; successful tests emit only runner progress.
- Disabled FLC build (`uibash=0`): PASS.
- Disabled FLVM build (`uibash=0`, reduced dependencies): PASS.
- WASM Makefile enabled/disabled dry-runs: PASS; POSIX input backend remains
  excluded from actual WASM behavior by its platform stub.
- `bin/run_tests` source and behavior were not modified.
- Full Emscripten/WASM link and Windows console backend were not tested.
