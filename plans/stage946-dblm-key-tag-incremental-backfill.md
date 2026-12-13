# Stage946 — DBLM Key Tags incremental backfill and READY publication

## Goal

Backfill the persistent Key Tags postings for primary records that predate `keyTagMode: 1`, using bounded transactions, durable progress, restart/resume, and atomic READY publication. Keep the Stage943 primary-scan query path authoritative; this stage does not connect postings to `find`, filtered `count`, or query planning.

## Public API

- `dblm.keyTagRebuildStart(db) -> BOOL`: create a backfill record or resume its persisted cursor. Repeated calls do not reset progress. Requires `keyTagMode: 1`.
- `dblm.keyTagRebuildStep(db, batchSize) -> OBJECT`: process at most `batchSize` primary-DBI rows (`1..1,000,000`) and return the shared rebuild status shape.
- `dblm.keyTagRebuildStatus(db) -> OBJECT`: report `NOT_FOUND`, `BUILDING`, or `READY`, plus `processed`, estimated `total`, `progress`, and `done`.

## Persistence and concurrency

- Persist KTB1 metadata in `__flat_dblm_keytag_settings_v1` under `backfill`: state, processed count, total estimate, and last visited primary key.
- Each step advances the cursor, adds all tags for each eligible primary key, and persists counters in the same LMDB write transaction. A crash/abort therefore rolls back both postings and progress.
- Posting insertion is idempotent (`MDB_NODUPDATA`). The scan skips reserved internal DBI descriptor keys and respects `#` opt-out records.
- Stage945 already maintains postings transactionally for every live insert/delete/bulk-delete. Therefore no separate delta journal is needed: new keys are covered by normal writes, deletes remove postings, and a primary-key update cannot change its tags. If a key is encountered by backfill after a live write, idempotent insertion is safe.
- The final batch writes READY metadata in the same transaction as the final posting changes. Status cannot report READY for a partial batch.
- `dblm.reset()` removes the backfill metadata, postings, dictionary and ID counter while preserving the persistent `keyTagMode` setting.
- Opening the database does not run batches. `keyTagRebuildStart()` is the explicit resume action after reopening.

## Status and scope

- `total` is a captured estimate from primary DBI `ms_entries`; it includes internal descriptors. `processed` counts user primary records visited. Progress is capped at 99 until READY is committed, then 100.
- The scan is a repair/backfill pass. Stage945 live posting maintenance remains active during it.
- No separate delta DBI, planner integration, posting-based query path, public consistency-audit API, automatic backfill, or Native/FLEditor examples are added.
- Key Tags postings are not consulted by `find`, filtered `count`, or `delWhere` in Stage946.

## Tests

- Case 154: mode-0 legacy records, mode-1 upgrade, bounded batches, live insert/delete during backfill, close/reopen, explicit resume, final READY state, and raw-LMDB verification of postings/dictionary references.
- Case 155: reset clears READY backfill metadata and permits a fresh rebuild in the same mode-1 environment.
