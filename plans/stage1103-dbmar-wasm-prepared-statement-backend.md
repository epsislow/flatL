# Stage 1103 — DBMAR WASM prepared-statement backend operations

## Scope

Connect the existing Stage1097 typed Bridge operations to the backend-neutral DBMAR contract used by `mod_dbmar.c`. Stage1102 connected `open`, `exec`, and `close`; this stage fills the prepared-statement and result-reading backend slots.

## Changes

- Implement WASM backend `prepare`, `bind`, `step`, `column`, `finalize`, `columnCount`, `columnName`, `columnNames`, `row`, and `rowObj` through the authenticated typed Bridge client.
- Implement `affectedRows` and `lastInsertId` using the Bridge counter operations.
- Decode Bridge JSON responses into FlatValue values using the caller's string/collection pools for result values; parse scalar-only responses in temporary pools where the backend contract does not provide a collection pool.
- Preserve remote identifiers as decimal strings inside the connector and local uint32 handles at the FlatL backend boundary.
- Keep Native Connector/C backend and Native behavior unchanged.
- Bind values are serialized using FlatL's JSON codec. The current backend contract supplies a string pool but no collection pool to `bind`, so structured list/object bind values are not supported by this adapter; scalar bind values are supported.

## Validation

- Strict host C99 syntax check for `src/lib/flat_dbmar_backend_wasm.c` with `FLAT_WITH_DBMAR_WASM=1`, `-Wall -Wextra -Werror`.
- Full Emscripten build and browser/Bridge/MariaDB end-to-end validation require an Emscripten environment and configured Bridge/MariaDB and are not claimed here.
- Live Bridge protocol regression remains covered by the Stage1102 `test-dbmar-bridge-live` test, which the user has confirmed passing after Stage1102 fixes.

## Not in scope

- Native backend changes.
- Transaction policy or automatic fallback between Native and Bridge.
- Structured list/object parameter binding through the current backend contract.
- Emscripten/browser live test results not available in the build environment.
