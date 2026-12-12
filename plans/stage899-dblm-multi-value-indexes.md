# Stage899 — DBLM Array / Multi-value Indexes

## Goal

Extend existing secondary indexes so a JSON path resolving to a list can contribute multiple typed postings for one primary record, without changing the existing `indexDefine`, `indexBuild`, `indexRebuild`, `indexLookup`, or `indexCheck` APIs.

## Semantics

- Scalar path values retain their Stage898 behavior.
- A list-valued path contributes one posting for each supported scalar element (STRING, NUMBER, BOOL).
- Unsupported elements (NULL, objects, nested lists) are ignored, as are unsupported scalar values.
- Duplicate typed values within one record are deduplicated before writing postings.
- A unique index enforces uniqueness across different primary records; repeated values inside one record do not conflict.
- `set` and `del` remove/add every posting in the same LMDB write transaction as the primary record change.
- Build, rebuild, and integrity checking use the same extraction and deduplication semantics.
- Empty lists produce no postings. Scalar values at the same path remain indexable, preserving mixed legacy/new data compatibility.

## Implementation

`flat_dblm_runtime.c` now extracts a set of typed keys from each indexed value. The set owns its buffers, deduplicates by encoded bytes, and is shared by write maintenance, build/rebuild, and index integrity validation. Unique-key collisions are preflighted for every extracted element before mutating any index DBI.

## Tests

DBLM test #79 covers duplicate list elements, multiple records sharing a value, mixed scalar/list records, supported scalar element types, empty arrays, incremental updates, deletes, rebuild, and `indexCheck` entry counts.

## Compatibility

No catalog format change and no public API change. Existing scalar index definitions and their stored postings remain compatible.
