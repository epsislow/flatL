# Stage 1097 – DBMAR WASM typed Bridge operations

## Scope

Adds typed C operations over the Stage1094 HTTP/session client and Stage1096 local/remote handle registry. This stage does not yet connect the operations to `mod_dbmar.c`, does not register `use native dbmar` in WASM, and does not change Native DBMAR.

## Implemented API

- `flat_dbmar_wasm_open` / `close`
- `flat_dbmar_wasm_exec`
- `flat_dbmar_wasm_prepare`
- `flat_dbmar_wasm_bind_json`
- `flat_dbmar_wasm_step`
- `flat_dbmar_wasm_metadata` for `columnCount`, `columnName`, `columnNames`, `row`, `rowObj`
- `flat_dbmar_wasm_finalize`
- `flat_dbmar_wasm_counter` for `affectedRows`, `lastInsertId`

DSN and SQL strings are JSON-escaped in C. Bind values are supplied as validated-by-caller raw JSON values. Bridge remote identifiers are retained as decimal strings and emitted as JSON integer tokens in requests, because Bridge `json_u64()` accepts integer tokens (not quoted strings). Returned identifiers remain JSON strings to preserve uint64 precision across browser JavaScript.

Connection/statement handles use the Stage1096 local registry. Closing a connection is rejected while statements remain. Successful close/finalize removes the corresponding local handle. A failed remote close/finalize leaves the local handle available for retry.

## Validation

Standalone C tests compile with strict warnings:

```sh
cc -std=c99 -Wall -Wextra -Werror -Iinclude \
  test/dbmar/test_wasm_typed_api.c src/lib/flat_dbmar_wasm.c \
  -o "$TMPDIR/test_dbmar_wasm_typed" && "$TMPDIR/test_dbmar_wasm_typed"
cc -std=c99 -Wall -Wextra -Werror -Iinclude \
  test/dbmar/test_wasm_handle_registry.c src/lib/flat_dbmar_wasm.c \
  -o "$TMPDIR/test_dbmar_wasm_registry" && "$TMPDIR/test_dbmar_wasm_registry"
```

Both tests use a stub HTTP transport. They validate local API behavior and request construction, not a live MariaDB connection or Emscripten/browser execution.

## Decisions retained

- Native DBMAR and Connector/C remain unchanged.
- WASM uses HTTP to the Bridge; it does not compile native MariaDB Connector/C.
- Public FlatL handles remain local uint32 values; remote IDs are never converted through JS numbers.
- Teardown order remains finalize statements, close connections, then logout.
- Do not enable `use native dbmar` in WASM until runtime dispatch and VM lifecycle integration are complete.

## Next stage

Stage1098: integrate this typed backend with the existing DBMAR module wrapper/runtime boundary, beginning with an explicit backend-neutral adapter and preserving Native behavior. Add full FlatValue-to-JSON bind conversion and Bridge response-to-FlatValue conversion as part of that integration.
