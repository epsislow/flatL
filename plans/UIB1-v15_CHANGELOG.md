# UIB1-v15 — Output batching foundation

## Added
- Per-terminal-session raw-byte output queue in `uibash_output.c`.
- 1 MiB pending-output limit; overflow is rejected without modifying queued data.
- Append, pending-byte count, clear, and flush operations for internal C callers.
- POSIX terminal write primitive that checks `POLLOUT` without waiting and writes at most 4 KiB per call; each flush call is additionally capped at
  16 KiB to bound scheduler time. The acquired terminal descriptor is temporarily set `O_NONBLOCK` (shared with its duplicate descriptors) and its original file status flags are restored on release, preventing a full TTY output queue from blocking a scheduler worker.
- Flush retains any unwritten suffix so a later runtime/UI pump can continue.
- PTY regression test #16 for ordered batching, flush, and queue bounds.

## Not included
- No public FlatL `uibash.write()` or drawing API.
- No automatic output flush scheduling.
- No ANSI layout/diff renderer or redraw timer.
- No xterm.js host output adapter yet; non-POSIX terminal writes remain unsupported stubs.

## Validation
- `make flc -j2 uibash=1`: PASS
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0`: PASS
- `bin/run_tests uibash -v -o`: 16/16 PASS
- `make flc -j2 uibash=0 BINDIR=/tmp/uibash-v15-off`: PASS
- `make flvm -j2 uibash=0 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0 BINDIR=/tmp/uibash-v15-off`: PASS
- WASM-stub compilation of `uibash_terminal.c` and `uibash_output.c`: PASS
- `make test-uibash-output TEST_BIN=/tmp/uibash-output-target` and execution: PASS
