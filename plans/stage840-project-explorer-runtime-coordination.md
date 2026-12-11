# Stage840 — Project Explorer Runtime Coordination

## Goal

Prevent Project Explorer file mutations from racing with runtime startup or an active FlatL runtime, particularly when explicit SQLite project assets are mounted into the private WASM workspace and may be held by DBSL or `file.*` leases.

## Changes

- Added a synchronous `runStarting` state before the first asynchronous WASM-load step. This closes the window where a project mutation could begin while `running` was still false.
- Added a small in-page project-mutation gate. Rename, copy, file delete, empty-folder delete and non-empty folder delete acquire an exclusive lease before changing project/storage state; overlapping Explorer mutations are rejected, and the lease is released in `finally` blocks.
- Runtime startup refuses while a Project Explorer mutation lease is held.
- Project Explorer mutations refuse while runtime startup or execution is active. Rename/copy re-check after the asynchronous destination prompt; delete operations check at confirmation time.
- Existing runtime-active restrictions remain in place. No active SQLite path lease is bypassed, and no DB payload is renamed/deleted while the runtime is using it.
- Bumped the FLEditor application script cache key to v101.

## Boundaries

- The gate is scoped to the current FLEditor page/session; it is not a cross-tab lock or a persistent storage transaction coordinator.
- It does not enable Project Explorer mutations during execution. They remain intentionally blocked until runtime shutdown completes and SQLite persistence has finished.
- It does not alter IndexedDB metadata/payload identity semantics, SQLite path registration, DBSL/file lease rules, or native behavior.

## Verification

- `node --check docs/fleditor_site/js/fleditor.js`
- `node test/fleditor/storage_explorer_integration_smoke.mjs`
- Full FLEditor Node smoke set and native `file`, `fs`, `dbsl` suites are run for the stage archive.
- Browser/Emscripten execution requires an available `emcc` toolchain; absence is reported rather than inferred as a pass.
