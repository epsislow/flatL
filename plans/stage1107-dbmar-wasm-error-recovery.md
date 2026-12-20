# Stage1107 — DBMAR WASM error handling and recovery

## Scope

Harden failure behavior in the existing DBMAR WASM Bridge client without changing
Native DBMAR, Bridge protocol semantics, SQL behavior, or the separate FGIR mini
workstream.

## Implementation

- A failed `hello` (including HTTP 401 for a missing/invalid token) is surfaced
  with the original HTTP status and Bridge response body; no client/session is
  created.
- A transport failure during `hello` is surfaced as a connection/transport
  error; no synthetic session is retained.
- A SQL/operation error is returned with its Bridge HTTP status and response
  body (including Bridge error code/detail). It does not invalidate a healthy
  session, so a later valid operation can proceed.
- An HTTP 403 response carrying `invalid-session` marks the client session
  terminal. The client clears its logged-in state and all subsequent calls fail
  locally with an explicit instruction to create a new client/session.
- No automatic retry, operation replay, re-authentication, or Native fallback
  is introduced.
- Locally closed handles remain invalid and are rejected before transport;
  a new connection can be opened on the same healthy session.

## Tests

`test/dbmar/test_wasm_typed_api.c` now covers:

- HTTP 401 unauthorized during `hello`;
- transport failure during `hello`;
- SQL error response propagation and successful subsequent operation;
- local rejection of use-after-close without an HTTP request;
- opening a fresh connection after closing the previous one;
- terminal `invalid-session` handling and suppression of later HTTP requests.

The existing handle-registry host test remains unchanged.

## Validation

```sh
cc -std=c99 -Wall -Wextra -Werror -Iinclude \
  test/dbmar/test_wasm_typed_api.c src/lib/flat_dbmar_wasm.c \
  -o "$TMPDIR/test_dbmar_wasm_typed" && "$TMPDIR/test_dbmar_wasm_typed"

cc -std=c99 -Wall -Wextra -Werror -Iinclude \
  test/dbmar/test_wasm_handle_registry.c src/lib/flat_dbmar_wasm.c \
  -o "$TMPDIR/test_dbmar_wasm_handles" && "$TMPDIR/test_dbmar_wasm_handles"
```

The strict host tests use a stub HTTP transport. Live E2E and the full FLEditor
`.mjs` suite should still be run in the user's Termux/Emscripten environment.

## Not in scope

- Automatic session renewal or reconnect/replay after transport loss.
- Retry of SQL statements or transaction reconstruction.
- Native Connector/C backend changes.
- Changes to Bridge protocol v1 or Bridge session timeout policy.
- FGIR/minification implementation.
