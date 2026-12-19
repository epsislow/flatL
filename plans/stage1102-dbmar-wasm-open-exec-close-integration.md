# Stage 1102 — DBMAR WASM open/exec/close integration

## Scope

This stage connects the first executable DBMAR path to the VM in the WASM build:

`use native dbmar` → `dbmar.open(dsn)` → `dbmar.exec(connection, sql)` → `dbmar.close(connection)`.

The WASM build keeps `FLAT_WITH_DBMAR=0` (no MariaDB Connector/C) and enables the separate `FLAT_WITH_DBMAR_WASM=1` backend when HTTP support is enabled. The existing Native build continues to use `FLAT_WITH_DBMAR` and its Connector/C adapter.

## Implementation

- Added `flat_dbmar_backend_wasm.c`, which owns the WASM Bridge client and lazily performs the authenticated hello/session handshake on the first `open`.
- Connected the backend-neutral DBMAR wrapper dispatch to the VM in WASM builds.
- Read `DBMAR_BRIDGE_URL` and `DBMAR_ADMIN_TOKEN` from the VM environment snapshot. Missing settings are reported when the first connection is opened, not when a program merely declares the module.
- Registered the DBMAR native module and dispatch in the WASM build only when HTTP support is enabled.
- Implemented `open`, `exec`, and `close` through the Bridge client. Other DBMAR operations remain explicit unsupported-operation stubs in this first slice; they are not claimed as implemented.
- Kept the Native Connector/C backend and Native build selection separate.

## Validation performed

- Host C syntax check passed for the WASM adapter, DBMAR wrapper, VM, module-use parser, native dispatch, and module registry with `FLAT_WITH_DBMAR=0` and `FLAT_WITH_DBMAR_WASM=1`.
- `test_wasm_typed_api` was extended to exercise backend init, backend contract validation, open, exec, close, teardown, and missing-environment failure against the stub HTTP transport. The test compiled and passed on the host.
- `make -f Makefile.wasm -n fleditor-wasm http=1 env=1` confirmed the WASM source list includes the WASM adapter and shared DBMAR wrapper while excluding the Native Connector/C runtime.
- A real Emscripten build and live Bridge/MariaDB browser test were not run in this environment; these remain required user-side validations.

## Not in scope

Prepared statements, bind/step/result metadata, row conversion, and counters are not yet wired through the VM adapter. Their backend slots return a clear unsupported-operation error for now. No Native DBMAR semantics, durability, or transaction behavior are changed.
