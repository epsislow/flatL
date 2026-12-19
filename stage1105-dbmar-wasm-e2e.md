# Stage1105 — DBMAR WASM end-to-end

This stage adds an opt-in real integration test for the DBMAR WASM backend.

## Test path

`test/fleditor/wasm_dbmar_e2e.mjs` starts the native DBMAR Bridge server, loads the
Emscripten module in Node.js, injects `DBMAR_BRIDGE_URL`, `DBMAR_ADMIN_TOKEN`,
and `FLAT_DBMAR_DSN` into the WASM environment, and executes a FlatL program
through the real HTTP Bridge into MariaDB.

The FlatL program checks connection open/close, SQL exec, affectedRows,
prepared statements, scalar bind, step, column metadata, row/list and row-object
retrieval, and statement finalization.

## Running

```sh
make fleditor-wasm-dbmar-e2e http=1 dbmar=1 dbmar_compile=0 \
  FLAT_DBMAR_DSN='mariadb://user:password@127.0.0.1:3306/disposable_test?charset=utf8mb4'
```

The test uses a temporary table and requires a disposable test database DSN.
It is added automatically to `make test-mjs` only when `dbmar=1` and
`FLAT_DBMAR_DSN` is supplied. With `dbmar=0`, the dedicated target reports SKIP
and does not build the Bridge server.
