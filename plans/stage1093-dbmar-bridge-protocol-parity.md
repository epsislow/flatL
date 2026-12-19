# Stage 1093 — DBMAR Bridge Protocol Parity

## Goal

Advance the existing authenticated DBMAR HTTP Bridge protocol so the planned
C-only WASM connector can reproduce the DBMAR operations exposed by the Native
module without changing Native behavior.

## Decisions retained from Stage 1092

- WASM uses a purpose-built DBMAR C backend over HTTP/JSON; do not port the full
  MariaDB Connector/C library into the browser.
- Native DBMAR remains unchanged and continues to use Connector/C directly.
- The Bridge remains the only component that opens MariaDB/MySQL TCP
  connections and uses the real Connector/C library.
- `dbmar.open(dsn)` creates the remote connection. The Bridge token authenticates
  the client separately from the DSN credentials; MariaDB validates the latter.
- The Bridge session owns connection and statement IDs. IDs returned by the
  Bridge are decimal strings because they are 64-bit generation-safe values.
- WASM must not silently fall back to Native DBMAR.
- The existing synchronous FlatL API is to be preserved where possible using
  the WASM HTTP/Asyncify integration; any async API deviation requires a
  separately approved design.

## Stage 1093 implementation

The `/v1` protocol now exposes these additional operations:

- `columnCount`: `{op, session, stmtid}` -> `{ok, value}` integer.
- `columnName`: `{op, session, stmtid, index}` -> `{ok, value}` JSON scalar.
- `columnNames`: `{op, session, stmtid}` -> `{ok, value}` JSON array.
- `row`: `{op, session, stmtid}` -> `{ok, value}` JSON array.
- `rowObj`: `{op, session, stmtid}` -> `{ok, value}` JSON object.
- `affectedRows`: `{op, session, dbid}` -> `{ok, value}` decimal string.
- `lastInsertId`: `{op, session, dbid}` -> `{ok, value}` decimal string.

All statement operations validate session ownership through the existing
statement ownership registry. Connection counters validate connection ownership.
Returned FlatValue values are serialized using FlatL's JSON codec. 64-bit
counters remain strings to avoid loss of precision in JavaScript JSON numbers.

## Validation

- `make test-dbmar-bridge-transport dbmar=1 dbmar_compile=0` passed on the
  available POSIX environment after the protocol changes.
- `sh -n test/dbmar/test_bridge_live.sh` passed.
- The live MariaDB protocol suite was not run in this environment because no
  configured disposable `FLAT_DBMAR_DSN` was supplied.
- WASM compilation is not claimed; Emscripten is not available in this
  environment.

## Next stage

Stage 1094 should implement the standalone C WASM connector transport and
session layer against these exact `/v1` request/response shapes. Before that,
review whether `exec` needs to return affected-row metadata directly or whether
separate counter calls are sufficient for Native-compatible behavior.
