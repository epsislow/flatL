# Stage903 — DBLM online secondary-index rebuild with resumable progress

## Goal

Add a bounded, online rebuild workflow for an existing READY secondary index. The active index remains available to readers and continues to be maintained by normal writes while a shadow index is populated. Once the shadow index is caught up, publish it atomically so readers switch from the old index to the rebuilt index without observing a partial index.

The existing synchronous `dblm.indexRebuild(db, name)` API remains supported and becomes a completion-oriented entry point that resumes an interrupted online rebuild when one exists.

## User-approved public API

- `dblm.indexRebuildStart(db, name) -> BOOL`: start a new online rebuild, or resume the persisted incomplete rebuild for the same logical index. Repeated calls must not create duplicate shadow indexes or reset progress. If a rebuild is already active, return its existing state/result without starting a second worker or advancing its cursor.
- `dblm.indexRebuildStep(db, name, batchSize) -> OBJECT`: process at most `batchSize` primary records and report whether the rebuild is complete. The caller controls scheduling and cadence.
- `dblm.indexRebuildStatus(dbOrTransaction, name) -> OBJECT`: read-only status query, valid whether or not a rebuild exists and consistent with the selected transaction snapshot. For an ordinary active index with no rebuild, report `state: "READY"`, `rebuilding: false`, and `progress: 100`. For an in-progress rebuild, report its persisted state and progress. A missing logical index is reported as `NOT_FOUND`; a defined but not-yet-built index returns the established `dblm.index.not_ready` error. Do not conflate either with a READY index.
- `dblm.indexRebuildStop(db, name) -> BOOL`: stop an active rebuild and remove its temporary shadow index, delta journal, and rebuild metadata. It must not affect the active READY index.
- `dblm.indexRebuildDrop(db, name) -> BOOL`: remove a persisted incomplete/paused rebuild and its temporary resources. It must not affect the active READY index. This is the administrative cleanup path for an interrupted rebuild.
- `dblm.indexRebuild(db, name) -> BOOL`: preserve the existing synchronous API. If an incomplete online rebuild exists, resume it and drive it to completion; otherwise perform a complete rebuild. It must not start a second rebuild over an existing one.

`indexRebuildStatus()` is optional for control flow: callers can simply call `indexRebuildStart()` to create-or-resume. Status is diagnostic/observability, not a prerequisite for resume.

## State and recovery semantics

- Rebuild metadata, scan progress, shadow-index identity, and delta-journal identity are persisted in LMDB so an interrupted operation can be resumed after process restart.
- `dblm.open()` discovers incomplete rebuilds and retains their state/resources for later resume. Opening the database does not automatically process batches.
- A subsequent `indexRebuildStart()` resumes the persisted rebuild. The caller remains in control of when to call `indexRebuildStep()`.
- The active READY index remains queryable and receives normal write maintenance throughout the rebuild.
- Writes that occur while the shadow scan is running are captured transactionally in a durable delta journal. Finalization applies the journal to the shadow index and atomically publishes the rebuilt index.
- Publication changes the active physical index reference in catalog metadata atomically. It must not require copying the entire shadow index into the old DBI in one long final transaction.
- Failed batches/finalization must leave the active READY index intact and leave enough durable metadata to resume safely, or cleanly abort without exposing partial data.
- Concurrent attempts to advance or finalize the same rebuild must be serialized. A second caller must not process the same persisted cursor concurrently.
- `Stop` and `Drop` are idempotent cleanup operations. If no rebuild exists, return `FALSE` or a documented `not_found` result without panicking.
- `Stop` is intended to stop a currently active rebuild; `Drop` is intended to discard a persisted incomplete/paused rebuild. Both remove temporary resources and preserve the active READY index.

## Status model

- `READY`: active index exists and there is no pending rebuild; `rebuilding: false`, `progress: 100`. This does not imply a fresh integrity audit.
- `BUILDING`: online rebuild is currently being advanced.
- `PAUSED`: persisted rebuild is incomplete and resumable, including after process restart.
- `NOT_FOUND`: logical index definition does not exist, distinct from `READY`.

The status object should expose useful bounded progress fields such as processed/total records and percentage where total is known. Exact object field names are to be finalized with the native API implementation, while preserving the state meanings above.

## Compatibility

- Keep `dblm.indexRebuild(db, name)` and its BOOL result for existing callers.
- Keep `dblm.indexBuild()` idempotent for READY indexes.
- Do not change query semantics, index key encoding, multi-value index behavior, or existing lookup APIs.
- Existing catalog v1/v2 entries must continue to open. If a physical-index-name pointer is required for atomic shadow publication, introduce a backward-compatible catalog version and default legacy entries to their existing DBI name.
- Existing readers retain their LMDB snapshots. New readers after publication use the newly published physical index.

## Implementation direction

- Use a separate shadow/staging DBI and a durable delta journal per rebuild generation.
- Persist scan cursor and rebuild metadata in a dedicated internal catalog/metadata record space.
- Ensure each primary-record mutation updates the active READY index and records the latest affected record state in the rebuild delta journal in the same LMDB write transaction.
- Build the shadow index in bounded transactions. Preserve enough source-record information to remove stale shadow postings before applying the latest version from the delta journal.
- At finalization, replay the journal, validate uniqueness and consistency, then atomically switch the catalog's active physical DBI reference and update the in-memory DBI cache.
- Clean old physical DBIs and temporary journal data only when safe with respect to LMDB snapshots and persisted metadata.
- Account for LMDB `maxdbs`, process/thread concurrency, transaction ownership, crash points, and cleanup failures.

## Implementation status (Stage904)

The Stage903-approved design was implemented in Stage904. Runtime details and validation results are recorded in `plans/04_IMPLEMENTATION_STATUS.md`. The implementation includes persisted shadow/source/delta DBIs, transactional write journaling, resumable scan/replay/unique-validation phases, catalog v3 physical DBI publication, restart PAUSED recovery, and the five new public APIs.

## Tests and validation targets

- Start a rebuild, process multiple batches, and verify status/progress.
- Stop/reopen the process/database and resume from persisted progress without restarting the scan.
- Call `indexRebuildStart()` repeatedly and verify it is create-or-resume/idempotent.
- Verify `indexRebuildStatus()` returns READY/100% when no rebuild exists, and distinguishes missing indexes.
- Verify Stop and Drop remove only temporary rebuild resources and preserve the active index.
- Perform inserts, updates, deletes, and multi-value changes while rebuilding; verify the delta journal yields the same postings as a fresh build.
- Verify unique-index conflicts fail safely without replacing the active index.
- Verify atomic publication, old-reader snapshot behavior, and new-reader visibility.
- Verify `indexRebuild()` resumes and completes an interrupted online rebuild while preserving its existing synchronous contract.
- Verify multiple threads/processes cannot advance the same rebuild concurrently.
- Add runnable FlatL examples and update `doc_src/natives/dblm.md` plus generated docs.
