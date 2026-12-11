# Stage845 — Named in-memory SQLite path isolation

## Goal

Correctly distinguish the explicit FLEditor/WASM `:mem:name:` namespace from project filesystem paths. A named in-memory database must never create a file or be imported by generic MEMFS synchronization.

## Implementation

- Parse `:mem:name:` before private project workspace path resolution.
- Validate names to ASCII letters, digits, `.`, `_`, and `-`; reject malformed delimiters and unsupported characters.
- Convert the name to a deterministic SQLite URI (`file:flatl_mem_<hex-name>?mode=memory&cache=shared`) and open with `SQLITE_OPEN_URI`.
- SQLite shared-cache URI identity means multiple opens of the same name during one runtime refer to the same in-memory database; distinct names remain isolated.
- Do not register named-memory databases in the project SQLite path registry, private project workspace, or Project Explorer metadata.
- Bump the WASM loader cache token and document the current lifecycle boundary.

## Compatibility

- `dbsl.open(':memory:')` retains SQLite's existing unnamed in-memory behavior.
- Native `dbsl.open(path)` is unchanged.
- Ordinary relative project DB paths retain the Stage836–Stage842 IndexedDB workspace lifecycle.
- File extensions do not participate in classification.

## Boundaries and next work

This stage provides volatile named-memory databases only. IndexedDB snapshot persistence/restoration, the Persistent memory preference, and Settings → DBSL database list/Drop actions are not implemented yet. They require a snapshot bridge that captures SQLite state before VM teardown and restores it before user code runs; Stage846 will implement that lifecycle.

## Verification

- DBSl docs smoke asserts the explicit named-memory parser and URI path.
- Native DBSl suite remains green; native behavior is intentionally unchanged.
- WASM build/browser execution requires Emscripten and must be run in a configured environment.
