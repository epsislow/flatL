# Stage921 — DBLM bounded online rebuild journal

## Goal

Add optional per-index-rebuild journal entry and logical-byte limits, configured at `dblm.open(path, options)`, while preserving lossless online-index rebuild semantics. A write that cannot be journaled within the configured budget must be rejected before any primary-record or active-index mutation.

## Public API

`dblm.open(path, options?)` adds:

- `rebuildJournalMaxEntries`: maximum distinct primary keys in each active rebuild delta journal.
- `rebuildJournalMaxBytes`: maximum logical encoded bytes in each active rebuild delta journal (primary-key bytes plus journal-value bytes, including the one-byte update/delete marker).

Both default to `0` (unlimited) to preserve existing behavior. Explicit values are non-negative, exactly representable integers. The limits are per logical index rebuild, not aggregate across rebuilds and not a physical LMDB map-size quota. As with query budgets, settings are environment-wide; handles sharing an LMDB environment must use identical effective values or open fails with `dblm.open.rebuild_journal_limits_busy`.

## Enforcement contract

- Before changing active secondary indexes or the primary record, DBLM preflights every pending rebuild journal affected by the write/delete.
- The projected journal state replaces the existing entry for that primary key (latest-value-wins), or adds one distinct entry if absent. Delete tombstones count as one value byte.
- If either configured per-rebuild limit would be exceeded, the operation fails with `dblm.rebuild.journal_limit`.
- The rejected operation makes no mutation in the caller's LMDB transaction. An explicit transaction remains usable and may still commit earlier successful operations.
- No delta is silently dropped, no partial index is published, and the active READY index remains available and maintained.
- The limit is checked independently for every pending index rebuild. A multi-index write is rejected before mutation if any one journal would exceed its limit.

## Persisted accounting

- Upgrade rebuild metadata from v1 to v2 with persisted `journal_entries` and `journal_bytes` counters.
- v1 metadata remains readable. Its journal is counted in the same LMDB transaction before it is first rewritten/upgraded.
- Journal insert/replace updates the counters in the same transaction as the delta value and primary/index mutation.
- Rebuild replay recalculates the remaining journal counters in the same transaction as the replay batch. This keeps restart recovery and status snapshot-consistent.
- New-format status reads use persisted counters in O(1); old v1 metadata may require one O(n) journal scan before upgrade.

## Tests and examples

- DBLM #112: replacing the same key remains one journal entry under a one-entry cap.
- DBLM #113: entry cap rejects a second distinct key.
- DBLM #114: byte cap rejects an oversized delta value.
- DBLM #115: shared handles cannot disagree on rebuild journal limits.
- `examples/dblm/25_rebuild_journal_limits.fl` and its FLEditor mirror demonstrate configured limits and journal drain after publication.

## Validation results

- `make -j2 tools` — PASS.
- C syntax check for `mod_dblm.c`, `flat_dblm_runtime.c`, and the direct registry concurrency caller — PASS.
- `bin/run_tests 'dblm[73,83,90,104-115]' -v -e -b -c` — PASS 15/15.
- `bin/run_tests 'dblm[78]' -v -e -b -c` — PASS 1/1.
- `make docs` and `node --check docs/doc_site/js/doc-data.js` — PASS.
- `examples/dblm/25_rebuild_journal_limits.fl` compiled and ran successfully.
- Full suite and WASM/browser validation were not run; Emscripten availability was not established.

## Deferred

Physical LMDB page amplification, map-full recovery/growth, aggregate budgets across multiple indexes, and any automatic pause/restart policy are separate concerns. This stage uses synchronous write rejection as the lossless backpressure mechanism; it does not pause or drop a journal.
