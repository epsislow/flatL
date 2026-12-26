# UIB1-v6 — Native terminal ownership

## Changes

- Added `flat_uibash_terminal` backend with a process-wide exclusive lease.
- POSIX backend requires stdin and stdout to identify the same TTY and keeps a
  duplicate of the terminal descriptor for reliable restoration if stdio changes.
- `enter()` saves `termios` and enables raw mode; `exit()` restores it.
- Destroying an entered session restores terminal settings before removing the
  session record.
- Runtime teardown attempts to restore any lease owned by its Core.
- Added PTY tests for raw mode, exclusive ownership, release, and restoration.
- Added a PTY launcher for the public lifecycle API test so it runs without
  requiring an interactive user terminal.
- Windows and WASM currently use a stub backend; host-specific terminal support
  remains future work.

## Validation

- `make flc -j2 uibash=1`: PASS.
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0`: PASS.
- Core session C test: PASS.
- Optional-module-disabled C test: PASS.
- Compiler module import check: PASS.
- Runtime ownership integration target: PASS.
- Public session API test, one worker and four workers: PASS.
- Public lifecycle API under PTY, one worker and four workers: PASS.
- POSIX terminal ownership PTY test: PASS.
- Disabled FLC and FLVM builds: PASS.
- WASM Makefile enabled/disabled dry-runs: PASS.
- Full Emscripten/WASM link was not run in this environment.
- `bin/run_tests uibash`: 7/7 PASS; runner source was not modified.
- The complete Emscripten/WASM link was not run in this environment.
