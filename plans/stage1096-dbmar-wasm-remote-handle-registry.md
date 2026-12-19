# Stage 1096 – DBMAR WASM remote handle registry

## Scope

This stage implements the local/remote handle ownership primitive required by the WASM DBMAR backend. It does not yet dispatch the complete FlatL DBMAR API and does not enable `use native dbmar` in WASM.

## Implementation

- `FlatDbmarWasm` now owns a bounded per-client registry (1024 entries).
- Connection and statement handles are distinct kinds.
- Local handles are nonzero `uint32_t` values allocated independently of Bridge IDs.
- Remote Bridge IDs are validated decimal strings and retained as strings. This avoids narrowing uint64 IDs and avoids JavaScript/IEEE-754 precision loss.
- Statement handles must refer to an existing local connection handle.
- Duplicate remote IDs of the same handle kind are rejected.
- A connection cannot be removed while local statements still refer to it.
- Handle lookup checks the expected kind; callers cannot accidentally use a statement as a connection.
- Registry lifetime is tied to the per-VM/per-client `FlatDbmarWasm` object.

## Public API

`flat_dbmar_wasm_handle_add`, `flat_dbmar_wasm_handle_get`, `flat_dbmar_wasm_handle_remove`, and `flat_dbmar_wasm_handle_count` are declared in `include/flat_dbmar_wasm.h`.

## Validation

A standalone C test, `test/dbmar/test_wasm_handle_registry.c`, uses a stub HTTP transport and validates:

- remote identifiers larger than signed 64-bit and `uint32_t` are retained exactly;
- statement-to-connection ownership;
- wrong-kind lookup/removal rejection;
- connection removal is blocked while statements remain;
- successful statement then connection removal.

Compile/run:

```sh
cc -std=c99 -Wall -Wextra -Werror -Iinclude \
  test/dbmar/test_wasm_handle_registry.c src/lib/flat_dbmar_wasm.c \
  -o /tmp/test_dbmar_wasm_handle
/tmp/test_dbmar_wasm_handle
```

The transport/session layer still requires a real Emscripten/browser test. This stage does not claim that validation.

## Decisions retained

- Native DBMAR and Connector/C remain unchanged.
- WASM uses HTTP to the Bridge; it does not compile the native MariaDB Connector/C runtime.
- Remote IDs must never be converted through JS numbers or narrowed into local handles.
- Local handles are the only identifiers exposed to FlatL.
- Teardown order remains statement finalization, connection close, then Bridge logout. This stage provides the ownership registry needed to enforce that order in the next integration increment.

## Next stage

Stage 1097 should implement typed operations (`open`, `close`, `exec`, `prepare`, `bind`, `step`, metadata/row access, `finalize`) using the registry and Bridge protocol. Only after that should runtime dispatch and WASM module discovery be enabled.
