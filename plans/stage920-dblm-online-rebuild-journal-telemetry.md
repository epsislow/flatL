# Stage920 — DBLM online rebuild journal telemetry

## Scope

Add observable, exact logical-footprint telemetry for the generation-scoped delta journal used by online secondary-index rebuilds. This is the measurement-first stage identified by the Stage915 resource-limit audit. Do not impose a journal ceiling, reject normal writes, pause rebuilds, or change journaling semantics in this stage.

## Public result contract

`dblm.indexRebuildStatus(dbOrTransaction, name)` and `dblm.indexRebuildStep(db, name, batchSize)` status objects expose two additional numeric fields:

- `journalEntries`: number of distinct primary keys currently stored in the rebuild delta DBI.
- `journalBytes`: exact logical encoded bytes in those entries, defined as the sum of primary-key byte lengths plus journal-value byte lengths. The one-byte update/delete marker is included. This excludes LMDB page, branch, overflow-page, allocator and filesystem overhead.

Both values are zero when no rebuild is pending or immediately after publication. They are read from the selected LMDB transaction snapshot. Status remains read-only. Stage921 persists the exact logical counters in rebuild metadata v2, so status for new-format rebuilds is O(1); legacy v1 rebuilds are scanned once when upgraded.

## Semantics preserved

- A delta entry represents the latest state of one primary key; repeated writes replace the value and do not increase the entry count.
- Deletes remain one-byte tombstones until replay removes the delta entry.
- Journal writes remain in the same LMDB write transaction as the primary-record and active-index mutation.
- Rebuild replay removes entries atomically with shadow/source updates.
- No entry is dropped or truncated to satisfy a telemetry or memory limit.
- Existing persisted rebuild metadata remains unchanged; telemetry is derived from the delta DBI, so older in-progress rebuilds need no metadata migration.

## Implementation

- Add exact cursor-based journal count/byte aggregation in `flat_dblm_runtime.c`.
- Populate telemetry in both status and step results.
- Extend the native status object with `journalEntries` and `journalBytes`.
- Document the exact logical-byte definition and O(n) status cost.
- Add DBLM test #111 and matching Native/FLEditor example #24.

## Validation

- Verify update, repeated update to the same primary key, and delete/tombstone accounting.
- Verify entry count remains unique-key based and logical bytes track latest values.
- Verify replay drains the journal and publication returns zero telemetry.
- Run targeted `bin/run_tests` DBLM coverage, native syntax/build checks and docs generation.
- WASM browser validation is separate and depends on an available Emscripten toolchain.

## Deferred to a later stage

Use measured journal growth to design a configurable bound and safe pressure policy. Any future cap must preserve lossless semantics, likely by transactionally rejecting/backpressuring writes or by a documented restartable rebuild strategy; silently dropping journal entries is forbidden. Also measure LMDB physical storage amplification separately from logical journal bytes.


## Stage921 follow-up

Stage921 persists the telemetry counters in rebuild metadata v2 and uses them for optional per-rebuild journal caps. The Stage920 public telemetry names and logical-byte definition remain unchanged. New-format status is O(1); legacy v1 rebuild metadata is counted once when it is resumed or first written. See [Stage921 plan](stage921-dblm-bounded-online-rebuild-journal.md).
