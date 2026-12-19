# Stage 1098 – DBMAR WASM FlatValue adapter design

## Scope and finding

Stage1097 provides a standalone C/HTTP client and typed remote operations, but it is not yet a FlatL native-module backend. The existing `src/lib/mod_dbmar.c` wrappers call `flat_dbmar_*` directly and require `ctx->dbmar`; `FlatNativeCtx.dbmar` is a `struct FlatDbmarRuntime *`. The VM owns a concrete `FlatDbmarRuntime` in `src/common/vm.c`. This coupling means simply adding `FLAT_DBMAR_WASM` to the optional-module list would be incorrect and would either leave wrappers dereferencing a missing native runtime or require compiling the native Connector/C implementation.

## Required adapter design

The next implementation must introduce a backend-neutral DBMAR operation interface, with per-VM backend state and explicit callbacks for:

- open / close / exec / prepare;
- bind / binds;
- step / column / finalize;
- columnCount / columnName / columnNames / row / rowObj;
- affectedRows / lastInsertId;
- teardown.

The Native adapter must delegate to the existing `flat_dbmar_*` functions without changing their behavior. The WASM adapter must delegate to `flat_dbmar_wasm_*` and must never compile or call MariaDB Connector/C.

## FlatValue conversion contract

- Bind values must be serialized with `flat_json_stringify()` using the current VM string and collection pools; do not hand-build JSON for strings, lists, or objects.
- Bridge result payloads must be parsed with `flat_json_parse()` and converted into the expected `FlatValue` shape while preserving string, boolean, null, numeric, list, and object types.
- All temporary values and parsed collection/string slots must follow existing retain/release ownership rules.
- `affectedRows` and `lastInsertId` must preserve the existing signed-64-bit FlatL result contract; do not route them through JS `Number`.

## Compile-time and lifecycle decisions

- Keep `FLAT_WITH_DBMAR` reserved for the native Connector/C backend.
- Add a distinct WASM compile-time selection only after the backend-neutral dispatch exists.
- Do not advertise `use native dbmar` in WASM until every exported DBMAR function has a valid adapter path.
- Keep one connector/session per VM. VM teardown order: finalize remaining statements, close remaining connections, logout, free connector state.
- Native builds must retain current `FlatDbmarRuntime` ownership and teardown behavior.

## Validation required before enabling WASM

1. Native DBMAR build and existing DBMAR suite unchanged.
2. Unit tests for FlatValue→JSON and JSON→FlatValue, including nested lists/objects, escaped strings, null, booleans, and signed 64-bit counters.
3. Adapter dispatch tests covering all DBMAR functions and invalid handles.
4. VM lifecycle tests for normal exit and error exit.
5. Emscripten build and FLEditor Run integration against a live Bridge/MariaDB.

## Status

Design/audit only. No wrapper dispatch or WASM module registration is claimed in this stage. Stage1099 should implement the backend-neutral interface and adapt the Native wrapper path first, with regression tests proving Native behavior is unchanged.
