# Stage909 — DBLM practical workflow examples

## Goal

Provide one end-to-end DBLM workflow that can be run in Native and FLEditor/WASM, using the same JSONL fixture and API sequence.

## Workflow

- Reset the dedicated demo environment at startup so the workflow is repeatable.
- Import the shared `products.jsonl` fixture into the clean environment.
- Define and build `by_status` and `by_category`, then inspect their READY state with `dblm.indexList()`.
- Run a nested AND/OR `dblm.find()` query.
- Execute `dblm.explainAnalyze()` once and persist the full report plus one JSONL record per physical operation.
- Demonstrate `delWhere()`, `delPrefixKeys()`, `clear()`, and `reset()`.
- Verify the lifecycle distinction: `clear()` preserves index definitions; `reset()` removes them.

## Native and FLEditor

- Native source: `examples/dblm/21_practical_workflow.fl`.
- Shared fixture: `examples/dblm/products.jsonl`.
- FLEditor copy: `docs/fleditor_site/examples/dblm/`.
- WASM uses the same LMDB implementation, but FLEditor IndexedDB persistence/export for LMDB environment directories is not implemented. The example documents that limitation and does not imply durable browser storage.

## Validation

Compile and run the example from the repository root with the Native build and run the focused DBLM test suite. WASM runtime/browser validation remains a separate environment check.
