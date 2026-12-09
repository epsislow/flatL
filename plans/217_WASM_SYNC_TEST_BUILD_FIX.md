# 217 — WASM single-thread sync test build isolation

## Context

The Emscripten single-thread synchronization tests are compiled with the host C compiler and define `__EMSCRIPTEN__` only to select the runtime synchronization shim. They do not test JWT or the platform entropy adapter. Pulling `flat_jwt_crypto.c` and `flat_jwt_crypto_entropy.c` into these harnesses unnecessarily selects the Emscripten entropy implementation while compiling with the host compiler, and also requires the TF-PSA-Crypto archive.

## Changes

- Introduce `WASM_SYNC_TEST_VM_SRC` and `WASM_SYNC_TEST_LIBS` for the host-compiler synchronization-shim harnesses.
- Exclude JWT sources and TF-PSA-Crypto link dependencies from those harnesses, and compile them with `FLAT_WITH_JWT=0`.
- Apply the same isolation to the existing cooperative sync shim test, RWLock, Barrier, and the no-pthreads FLVM contract test.
- Set `FLAT_WITH_HTTP=0` in the standalone `flvm[15]` runtime lifecycle test. That test does not exercise WebSocket support, so this prevents the runtime's optional WebSocket client shutdown references from requiring the transport implementation.

No production JWT, RWLock, Barrier, or WebSocket behavior was changed.

## Focused validation

- `flvm[15]`: PASS — `runtime-lifecycle-ok`.
- `flvm[54]`: PASS — `emscripten-no-pthreads-ok sync=noop blocking=rejected worker-start=rejected runtime=clean`.
- `sync[16]`: PASS — `rwlock-wasm-cooperative-ok readers=12 writers=1 operations=13 workers=none teardown=pass`.
- `sync[32]`: PASS — `barrier-wasm-cooperative-ok participants=2 generations=2 arrivals=4 workers=none teardown=pass`.
- `flvm[234]`: PASS — `WSS_READER_CANCEL_OK clients=3 receive_events=60 socket_count=0 close_events=3 late_events=0`.

Only the affected focused tests were run; the full suite was not run.
