# Stage843 — Native DBSl documentation and runnable examples

## Goal

Make the optional SQLite native module discoverable from the generated documentation site and provide practical, runnable examples for both native FlatL and FLEditor WASM.

## Documentation

- Registered `doc_src/natives/dbsl.md` in `doc_src/index.json` as **Native dbsl** so the generated docs navigation includes the page.
- Expanded the page into a complete API reference with a summary table for all eight registered functions: `open`, `close`, `exec`, `prepare`, `bind`, `step`, `column`, and `finalize`.
- Added a dedicated explanation and FlatL snippet for every function, including handle ownership, parameter/column index bases, supported bind/column types, statement lifecycle, and SQL execution semantics.
- Added links to runnable examples and documented native/WASM build flags plus FLEditor's explicit IndexedDB project database behavior.
- Added `dbsl` to the optional native documentation index, reserved module alias list, and Native/WASM availability matrix.
- Regenerated `docs/doc_site` with `make docs`.

## Native examples

Added `examples/dbsl/`:

- `01_memory_crud.fl` — in-memory schema and parameterized CRUD.
- `02_file_database.fl` — file-backed SQLite database.
- `03_values_and_types.fl` — NULL, BOOL, INTEGER, REAL and TEXT binding/reading.
- `04_transaction.fl` — SQL transaction control through `dbsl.exec`.
- `memory_crud.fl` and `project_database.fl` — browser-compatible source examples also mirrored into FLEditor's picker.

## FLEditor examples

Added two examples under `docs/fleditor_site/examples/dbsl/` and registered them in `manifest.json`:

- `memory_crud.fl` uses `:memory:` and demonstrates prepared insert/query and explicit cleanup.
- `project_database.fl` opens a relative path, demonstrating a SQLite project asset persisted by FLEditor to IndexedDB between Runs.

The FLEditor copies are byte-identical to their source examples under `examples/dbsl/`.

## Verification

- `make docs` — PASS; generated 87 documentation sections including **Native dbsl**.
- `make fleditor-dbsl-docs-smoke` — PASS; checks all eight registered API signatures, navigation registration, docs table/sections, FLEditor manifest and source/copy parity.
- `make fleditor-examples-smoke` — PASS; FLEditor examples manifest and existing example-picker contracts.
- `./bin/run_tests dbsl --categ=default -v -e` — PASS, 19/19, including the new documented-examples pipeline that compiles and runs all six examples.
- `make flvm -j4` and `make flatl -j4` — PASS.

No Emscripten/browser execution was performed in this stage. FLEditor WASM examples were validated for manifest membership, source parity, and FlatL compilation/run through the native DBSl pipeline; actual browser persistence still requires a built WASM module and browser session.

## Boundaries

- No DBSl API or runtime behavior changes.
- No changes to SQLite schema, IndexedDB storage, or project metadata semantics.
- No extension-based SQLite classification.
