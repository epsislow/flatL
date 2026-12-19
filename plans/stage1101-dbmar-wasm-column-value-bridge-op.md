# Stage 1101 — DBMAR WASM column-value Bridge operation

## Scope

Close a concrete protocol gap between the typed WASM connector and the DBMAR API: the connector exposes `flat_dbmar_wasm_metadata(..., "column", index, ...)`, but the authenticated Bridge did not accept the `column` operation. This made `dbmar.column(stmt, index)` unavailable through the remote backend even though the Native backend supports it.

## Changes

- Add `column` to the authenticated `/v1` statement metadata operation set.
- Require the zero-based `index` field for both `column` and `columnName`.
- Dispatch `column` to `flat_dbmar_manager_column()` and serialize the result using FlatL's JSON codec.
- Allow the WASM typed client to issue `column` with its index.
- Add a live Bridge assertion for `column` and a typed-client stub assertion.

## Decisions preserved

- Native Connector/C backend and its API remain unchanged.
- Remote statement and connection identifiers remain owned by the Bridge session.
- Column indexes remain zero-based, matching the existing Native DBMAR API.
- No WASM module registration is claimed in this stage; VM initialization, FlatValue adapter, and module availability remain outstanding.

## Validation

- `make test-dbmar-bridge-transport dbmar=1 dbmar_compile=0`
- Strict C99 compilation and execution of `test_wasm_typed_api.c` against its stub HTTP transport.
- `sh -n test/dbmar/test_bridge_live.sh`
- `git diff --check`

A live MariaDB test and Emscripten build require the user's configured Termux environment and are not claimed here.
