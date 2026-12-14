# Stage992 — DBLM Persistent Catalog Epoch & Generation Metadata

## Goal

Implement the persistent identity needed by the future process-local decoded
index-definition cache. This stage adds catalog epoch/generation metadata and
publishes generation changes atomically with schema changes. It does not add
the global decoded-definition cache or change query/write execution to consume
cached definitions.

## Persistent representation

- Add named LMDB DBI `__flat_dblm_meta_v1`.
- Store `catalog_epoch` and `catalog_generation` as fixed-width 8-byte unsigned
  integers using DBLM's existing little-endian uint64 encoding.
- A newly created database initializes to epoch `1`, generation `0`.
- A legacy database with neither key is initialized transactionally on open.
- If only one key exists, either value has the wrong width, or epoch is zero,
  open fails with `dblm.open.catalog_meta_corrupt`; partial metadata is not
  silently repaired.
- The metadata DBI is separate from the index-definition catalog so existing
  catalog iteration/decoding remains unchanged. It is an internal named DBI
  descriptor and is excluded from public primary-key enumeration/counting.

## Publication rules

Increment `catalog_generation` exactly once in the same LMDB write transaction
that commits each successful catalog publication:

- `indexDefine`: definition record insertion.
- `indexBuild`: transition of a definition to READY, including successful
  synchronous materialization.
- `indexDrop`: catalog removal and associated DBI drop publication.
- Online `indexRebuild`: only the final `indexRebuildStep` transaction that
  switches the catalog definition to the newly built physical DBI.

Do not increment for `indexRebuildStart`, incomplete rebuild steps, rebuild
cleanup/stop/drop of only temporary rebuild state, failed/aborted operations,
missing-index drop, or a no-op `indexBuild` on an already READY index.

`reset` increments `catalog_epoch` and sets `catalog_generation` to zero in the
same write transaction that clears the catalog/index state. Existing LMDB
readers retain the old epoch/generation through their old snapshot. Overflow
is rejected rather than wrapping.

## API/configuration boundary

No public API is added in this stage. The future `indexCache` option is recorded
as a per-handle local numeric mode: `0` disabled, `1` enabled/default; it is not
persisted, and handles sharing one LMDB environment may choose different modes.
It must not be coupled to `keyTagMode`'s persisted mismatch/busy restrictions.
Stage897's explicit-transaction-local cache remains independent.

## Tests

- Case #213, `test/cases/dblm/213_catalog_generation_runtime/`: exercises real
  DBLM `open`, `indexDefine`, `indexBuild`, synchronous `indexRebuild`,
  `indexDrop`, and `reset`, then independently reads the persistent metadata
  DBI and verifies expected epoch/generation pairs.
- Case #214, `test/cases/dblm/214_catalog_generation_abort/`: forces a unique
  index backfill failure and verifies that the generation remains at the
  pre-build value (the failed write transaction did not publish).
- Existing focused regression cases: #90, #112, #149, #187, #194, #195, #211.
- Full DBLM suite was started (206 selected); it reached case #77 without a
  reported test failure, then the command timed out. This is not a full-suite
  pass. Cases after #77 remain unverified in this run.

## Scope boundaries

- No global decoded-catalog cache, cache registry, cache refcounts, or cache
  invalidation logic.
- No `indexCache` open option implementation yet.
- No changes to Stage897 transaction-local cache behavior.
- No DBI DROP policy changes, transaction batching, `noSync`, or durability
  changes.
- No WASM/Windows validation claim for this native LMDB metadata stage.
