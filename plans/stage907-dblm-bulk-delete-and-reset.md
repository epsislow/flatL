# Stage907 — DBLM bulk delete and database lifecycle APIs

## Scope

Stage907 added and tested the DBLM APIs below. Planner integration for `delWhere()` is a separate stabilization step in Stage908. Native and FLEditor usage examples are intentionally deferred until the APIs and planner integration are stable; those examples belong to Stage909.

## Approved public API

- `dblm.delWhere(db, keysSelector, query) -> NUMBER`: deletes records selected by the key selector whose JSON values match the existing `JSON_QUERY` expression. Returns the number of records actually deleted.
- `dblm.delPrefixKeys(db, prefix) -> NUMBER`: deletes all public records whose keys begin with the supplied prefix. Returns the number deleted.
- `dblm.clear(db) -> NUMBER`: deletes every public record but preserves index definitions and READY state. Returns the number deleted.
- `dblm.reset(db) -> BOOL`: destructive logical reset at the same database path. Removes public records and all index definitions, including associated online-rebuild metadata, and leaves the handle usable for fresh writes.

## Transaction and index guarantees

- `delWhere`, `delPrefixKeys`, and `clear` select and delete within one LMDB write transaction.
- Any failure aborts that transaction; primary records and secondary-index updates are not partially committed.
- Deletion uses the existing record deletion path so READY secondary indexes are maintained consistently.
- `clear` preserves index definitions and READY state while removing all their entries.
- `reset` cannot be rolled back with `dblm.abort()`; it is a destructive convenience operation, not a transaction operation.
- `reset` removes catalog entries and per-index rebuild metadata via the normal index-drop cleanup. The LMDB environment and its internal catalog/rebuild DBI infrastructure remain open at the same path; externally, the DBLM state is equivalent to a fresh empty database. It does not unlink `data.mdb` or `lock.mdb` while the environment is live.

## Initial query-planning status at Stage907

Stage907 initially evaluated JSON_QUERY against selected primary records in its write-transaction snapshot using a primary scan. READY indexes were still updated atomically for every deleted record. Stage908 replaces that selection path with the shared cost-based linear planner while preserving the same public signature, full-predicate verification, selector behavior, transaction snapshot, and safe primary-scan fallback.

## Tests

- `dblm#86`: JSON_QUERY bulk deletion, prefix deletion, record counts, and secondary-index consistency.
- `dblm#87`: clear retains READY index definitions and allows subsequent indexed writes; reset removes index definitions, permits fresh writes, and persists the reset state across close/reopen.

## Deferred to Stage909

- Matching practical Native and FLEditor examples.
- JSONL data import, conditional initial population, ensure-index-if-missing, query execution, and explainAnalyze report output.
