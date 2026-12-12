# Stage876 — DBLM explicit transactions

## Goal

Add explicit LMDB transaction handles to the existing `dblm` Native/WASM module while preserving the Stage875 convenience KV API. Keep the work bounded to transaction lifecycle and the build integration polish requested with this stage.

## Public API

- `dblm.begin(db, mode?) -> transaction`: starts a transaction. `mode` is `"write"` by default or `"read"` for a read-only snapshot.
- `dblm.commit(transaction) -> BOOL`: commits and releases the transaction.
- `dblm.abort(transaction) -> BOOL`: aborts and releases the transaction.
- Existing `dblm.get`, `set`, `del`, `has`, and `count` accept either a DB handle or a transaction handle as their first argument. With a DB handle, behavior remains the Stage875 implicit one-operation transaction. With a transaction handle, the operation participates in the caller's explicit transaction.

Transaction handles occupy the high-bit numeric handle range so they cannot collide with DB handles. They are scoped to the VM that created them and validated against the creating FlatL task ID and OS thread. Read-only transactions reject `set` and `del`. A transaction holds an additional process-wide environment reference, so closing the originating DB handle does not invalidate it.

## Lifecycle and concurrency

- Commit and abort release the LMDB transaction and its environment reference.
- VM teardown aborts every still-open transaction before closing DB handles. This covers normal completion, panic and task cancellation paths that destroy the VM.
- LMDB permits only one active write transaction per environment/thread. A second write transaction on the same environment and OS thread is rejected with `dblm.tx.write_active` instead of risking a self-deadlock. Writers on other threads continue to use LMDB's normal writer serialization.
- Keep write transactions short and do not yield/wait while holding one.
- LMDB's normal durability defaults remain unchanged; no `MDB_WRITEMAP` or `MDB_NOSYNC` flags are enabled.

## Build integration polish

- Add `dblm+` to the top-level `make rebuild` recipe display when `dblm=1`.
- Propagate `dblm` through recursive Native and WASM rebuild invocations.
- Suppress the upstream LMDB warning classes (`-Wsign-compare`, `-Wunused-parameter`) in the WASM build flags only; do not edit the vendored upstream `mdb.c` to silence compiler diagnostics.

## Tests added

- `dblm[9]`: write transaction commit and abort, KV reads/writes/count through the transaction handle.
- `dblm[10]`: stable read-only snapshot while a later write transaction commits.
- `dblm[11]`: active transaction retains its environment after the DB handle is closed.
- `dblm[12]`: VM teardown aborts an uncommitted write transaction; a second VM process verifies the key was not persisted.

## Validation

- Focused Native build: `make -j2 flvm flc jwt=0 tls=0`.
- Focused DBLM tests: `bin/run_tests 'dblm[1-5,7-12]' -v -e` (11/11 passed).
- Selected upstream LMDB probes: Stage870 WRITEMAP consecutive-commit probe, Stage872 standard/WRITEMAP clean-close recovery, and Stage874 standard/WRITEMAP transaction-phase crash recovery all passed in Native mode.
- Make recipe inspection: `make -n rebuild jwt=0 tls=0` must show `dblm+` and pass `dblm=1` to the recursive Native/WASM steps.
- Verify the warning-suppression flags against the vendored LMDB source with a host compiler.
- Actual Emscripten build is not validated in this work environment when `emcc` is unavailable; the user should confirm `make rebuild` on Termux.
- Full FlatL test suites are intentionally not run in this stage.

## Not included

Cursors, key selectors, JSON_QUERY-based `find`/filtered `count`, worker-cross-task transaction transfer tests, and FLEditor IndexedDB persistence/export remain separate follow-up work.

## Follow-up

The cursor lifecycle was delivered in Stage877, and exact/prefix/range/all key selectors plus JSON_QUERY filtering were delivered in Stage878. See `stage877-dblm-cursors.md` and `stage878-dblm-query-selectors.md`.
