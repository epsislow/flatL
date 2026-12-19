# Stage 1100 — DBMAR wrapper backend dispatch

## Goal

Route the existing FlatL DBMAR native wrappers through the backend-neutral
`FlatDbmarBackendOps` contract introduced in Stage 1099, while preserving the
Native Connector/C implementation and public FlatL API.

## Decisions

- The DBMAR wrappers call only `ctx->dbmar_backend->ops`; they no longer call
  `flat_dbmar_*` directly for normal operations.
- Native VM state owns both its existing `FlatDbmarRuntime` and a
  `FlatDbmarBackend` adapter initialized with
  `flat_dbmar_backend_native_init()`.
- The backend pointer is appended to `FlatNativeCtx` after existing fields to
  preserve offsets of the existing context members.
- `ctx->dbmar` remains available for Native MariaDB diagnostic propagation;
  it is not the operation dispatch interface.
- No Native transaction, autocommit, durability, connection, or statement
  semantics are intentionally changed.
- WASM is not enabled by this stage. The WASM transport still needs a complete
  FlatValue adapter and runtime integration before `use native dbmar` can be
  advertised there.

## Changes

- Added `dbmar_backend` to `FlatNativeCtx`.
- Added a per-VM `FlatDbmarBackend` instance to `VmState`.
- Initialized the Native adapter beside `flat_dbmar_runtime_init()`.
- Populated the backend pointer in both VM native-call context construction
  paths, and set it to NULL when Native DBMAR is disabled.
- Routed open/close/exec/prepare/bind/binds/step/column/finalize/metadata/row
  and counter wrappers through the backend operations table.

## Validation

- `mod_dbmar.c`, `flat_dbmar_backend.c`, and
  `flat_dbmar_backend_native.c` pass strict C99 syntax compilation with
  `-Wall -Wextra -Werror` against the installed MariaDB Connector/C headers.
- Full `make all dbmar=1 dbmar_compile=0` did not complete within the
  available build window; the build was terminated while compiling `bin/flvm`.
- Emscripten build and browser/Bridge integration are not claimed as tested.

## Next

Continue by supplying a WASM implementation of the backend contract and wiring
its per-VM lifecycle into `VmState`. Only then enable DBMAR in WASM module
recognition and compile `mod_dbmar.c` for the WASM target.
