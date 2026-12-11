# Stage 821 — DBSl WASM build and in-memory SQLite

## Goal

Enable the existing `dbsl` API in browser WASM builds without changing its FlatL
surface or the Native behavior. This stage targets `:memory:` databases only;
browser filesystem persistence is intentionally deferred.

## Decisions

- Reuse the bundled SQLite amalgamation at `external/sqlite/sqlite3.c`.
- Reuse `src/lib/flat_dbsl_runtime.c` and `src/lib/mod_dbsl.c`; do not fork the
  database API for WASM.
- `Makefile.wasm`: `dbsl=1` enables SQLite and `dbsl=0` omits it. Default is on,
  matching the native build default.
- Build SQLite for the single-threaded browser WASM runtime with
  `SQLITE_THREADSAFE=0`, loadable extensions disabled, and SQLite memory-status
  and shared-cache features omitted.
- On Emscripten, open connections without requesting `SQLITE_OPEN_FULLMUTEX`,
  because this build is deliberately compiled without SQLite mutex support.
- `dbsl.open(':memory:')` is the supported WASM storage mode for this stage.
  No IndexedDB persistence or filesystem-backed DB promise is made yet.
- Keep the same numeric connection/statement handles and all existing DBSl
  operations.

## Changes

- Added WASM build switches, SQLite amalgamation/runtime/module source inclusion,
  compile flags, and dependency tracking in `Makefile.wasm`.
- Added `FLAT_WITH_DBSL` default feature macro and exposed `dbsl` in the built
  native-module list when enabled.
- Added an in-memory SQL roundtrip test (`dbsl[18]`).
- Added `examples/wasm/dbsl_memory.fl`.
- Updated `doc_src/natives/dbsl.md` with Native/WASM availability and the current
  WASM storage boundary.

## Verification

- `make -f Makefile.wasm -n fleditor-wasm dbsl=1 jwt=0`: passed; dry-run includes
  the SQLite amalgamation and DBSl runtime/module sources.
- `make -B flc`: passed.
- FLC compilation of DBSl test 18: passed.
- FLC compilation of the WASM DBSl example: passed.
- Host C syntax checks for the DBSl runtime/module, VM, native dispatch/registry
  helpers, and SQLite amalgamation with the WASM feature defines: passed.
- Emscripten build/runtime execution: not verified in this environment because
  `emcc` is unavailable.
- Attempted native `flvm` rebuild for runtime execution; build exceeded the
  200-second execution limit and was terminated. No runtime test pass is claimed.


## Stage 822 follow-up fix

The first user-side run of `dbsl[18]` exited with status 1. Inspection showed
that the test and example passed multiple arguments to `io.outln`, whose native
contract accepts one expression. Both calls now build a single string with
`str.concat` before calling `io.outln`. The SQLite `unixBigLock` compiler warning
reported during the WASM build is unrelated and non-fatal.
