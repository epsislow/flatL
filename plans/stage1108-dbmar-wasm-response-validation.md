# Stage1108 — DBMAR WASM response validation and bounds

## Scope

Harden the DBMAR WASM Bridge client's response boundary. Do not change Native
DBMAR, Bridge protocol v1, SQL semantics, session policy, or the independent
FGIR mini workstream.

## Implementation

- Validate that successful Bridge responses are non-empty, within the configured
  `max_response_bytes`, and have a body length consistent with the NUL-terminated
  transport buffer before inspecting or copying them.
- Parse the complete JSON response structure (strings and escapes, numbers,
  literals, arrays, objects, delimiters, and trailing whitespace) with a bounded
  nesting depth.
- Require a top-level boolean `"ok": true`. A nested `ok` property, duplicate
  top-level `ok`, truncated JSON, malformed JSON, trailing garbage, and a
  top-level non-boolean `ok` are rejected.
- Preserve the existing Bridge response body and HTTP status for ordinary
  non-2xx errors. Invalid successful responses produce a stable local protocol
  error rather than being passed to downstream response-field extraction.
- Keep the existing transport body cap (`max_body_bytes`) and add a defensive
  check at the DBMAR client boundary for transports and test doubles.

## Tests

`test/dbmar/test_wasm_typed_api.c` now includes negative cases for:

- HTTP 200 with only a nested `ok:true` field;
- truncated JSON;
- a valid hello response exceeding the configured response cap.

Existing valid nested response payloads, hello/session extraction, SQL error
propagation, session invalidation, and handle lifecycle checks remain covered.

## Validation

```sh
cc -std=c99 -Wall -Wextra -Werror -Iinclude \
  test/dbmar/test_wasm_typed_api.c src/lib/flat_dbmar_wasm.c \
  -o "$TMPDIR/test_dbmar_wasm_typed" && "$TMPDIR/test_dbmar_wasm_typed"

cc -std=c99 -Wall -Wextra -Werror -Iinclude \
  test/dbmar/test_wasm_handle_registry.c src/lib/flat_dbmar_wasm.c \
  -o "$TMPDIR/test_dbmar_wasm_handles" && "$TMPDIR/test_dbmar_wasm_handles"
```

Run the full Emscripten rebuild, DBMAR WASM E2E, and `test-mjs` suite in Termux.

## Not in scope

- Automatic retry, reconnect, re-authentication, or operation replay.
- Native Connector/C backend changes.
- Bridge protocol or server-side changes.
- FGIR mini implementation changes.
