# Stage 1095 – DBMAR WASM runtime adapter boundary

## Status

Architecture and source-boundary audit. This stage deliberately does **not** claim that `use native dbmar` is enabled in WASM yet.

## Findings from Stage 1094 source

1. `src/lib/flat_dbmar_wasm.c` is a transport/session client only. It accepts operation JSON and returns response JSON; it does not yet expose typed DBMAR operations or maintain connection/statement handle maps.
2. The current public native wrappers in `src/lib/mod_dbmar.c` are coupled directly to `FlatDbmarRuntime` and call `flat_dbmar_*()` functions. They cannot be enabled merely by adding `FLAT_NATIVE_MODULE_DBMAR` to the WASM module list.
3. `FlatNativeCtx` currently carries `struct FlatDbmarRuntime *dbmar`. VM lifecycle initializes and destroys the native runtime in `src/common/vm.c` under `FLAT_WITH_DBMAR`.
4. Native dispatch in `src/lib/native_dispatch.c` and module discovery in `src/lib/native_mods.c` are also guarded by `FLAT_WITH_DBMAR`. Defining that macro for WASM would pull in the native Connector/C implementation and is explicitly forbidden.
5. The DBMAR native function IDs already exist in `include/flat_native.h`; the stable IDs and public signatures should be reused rather than introducing a second API.
6. `Makefile.wasm` already includes `flat_dbmar_wasm.c` in the HTTP-enabled source set, and enables Asyncify for `flat_http_fetch_sync_js`.

## Required architecture

Introduce a backend-neutral DBMAR runtime interface used by the existing DBMAR native wrappers. Keep two implementations:

- Native backend: existing `FlatDbmarRuntime` and MariaDB Connector/C, unchanged in behavior.
- WASM backend: a per-VM runtime owning `FlatDbmarWasm`, remote connection IDs, remote statement IDs, and local 32-bit handle allocation. Remote IDs must be parsed and retained as 64-bit values (or decimal strings if JSON parsing cannot safely represent them as numbers).

The wrappers should call backend-neutral operations rather than directly dereferencing `ctx->dbmar`. The backend selection must be compile-time and explicit; no automatic Native fallback is allowed.

## Configuration

The WASM backend must resolve Bridge URL and token from the existing FLEditor environment/configuration contract. Canonical names are `DBMAR_BRIDGE_URL` and `DBMAR_ADMIN_TOKEN`/the agreed client-token setting, with the established `FLAT_` aliases handled only where the current environment layer already supports them. Do not silently substitute the admin token for a client token unless the Bridge contract explicitly authorizes that choice.

## Lifecycle and ownership

- One WASM DBMAR runtime per VM, not a process-global singleton.
- `open()` creates a remote connection and registers a local handle.
- `prepare()` creates a remote statement and registers a local handle associated with its connection.
- `close()` must reject or safely finalize owned statements according to Native semantics.
- VM teardown finalizes outstanding statements, closes outstanding connections, then logs out the Bridge session.
- Failed initialization must leave no live Bridge session or local allocations.

## Stage sequence

- Stage 1095: define the backend-neutral runtime contract and adapt Native wrappers without changing Native behavior; add compile-time tests for the Native path.
- Stage 1096: implement WASM backend operations and local/remote handle registries.
- Stage 1097: enable WASM module discovery/dispatch and configuration lookup only when the WASM backend is fully linked.
- Stage 1098: run Bridge protocol tests and WASM/FlatL integration tests in Emscripten/Termux.

## Acceptance criteria

- Native builds still compile and existing DBMAR behavior is unchanged.
- WASM build never includes `flat_dbmar_runtime.c`, `flat_dbmar_manager.c`, or MariaDB Connector/C.
- WASM `use native dbmar` is not advertised as supported until every registered DBMAR function dispatches to the WASM backend.
- No 64-bit remote identifier is narrowed before it is safely mapped to a local 32-bit handle.
- Teardown order is statement finalization, connection close, Bridge logout.

## Validation limitations

No Emscripten compiler is available in this environment. Native compile/tests can validate only the shared/Native refactor; actual WASM link and browser Fetch/CORS behavior must be validated with the user's Termux Emscripten SDK and running Bridge.
