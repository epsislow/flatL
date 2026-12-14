# Stage967 – DBLM Write Path Optimization

## Goal

Reduce redundant work in `dblm.set()` while preserving its transaction behavior, Key Tags backfill correctness, secondary-index semantics, persistent LMDB layout, and public API.

## Implementation

### Reuse parsed primary-key tags

- `flat_dblm_set()` now parses the primary key's typed Key Tags segments once and retains the owned result through the write transaction.
- The same parsed segments are used for Key Tags posting maintenance; the former second parse in `dblm_keytag_update_record()` is avoided on the ordinary `set()` path.
- Delete and backfill paths retain the standalone parse-and-update helper because they receive a key without an already parsed representation.

### Avoid Key Tags dictionary work on READY overwrites

- Key Tags are derived from the primary key, not from the JSON value. Once the persistent backfill state is READY, an existing primary key is guaranteed to have its postings.
- An overwrite of an existing record skips canonical encoding, hash lookup, dictionary lookup, and `MDB_NODUPDATA` posting insertion when the backfill state is READY.
- When backfill metadata is absent, BUILDING, or PAUSED, existing-key overwrites still update postings. This is required because a backfill cursor may already have passed a legacy key; skipping its live update could otherwise allow READY publication with a missing posting.
- New primary keys always write their Key Tags postings as before.

### Share JSON parsing across secondary indexes

- Added a short-lived `DblmJsonDocument` that owns one Flat string pool, one collection pool, and one parsed `FlatValue` for a JSON record.
- `dblm_index_update_record()` parses the old JSON value once and the new JSON value once, then extracts every READY index path from the shared parsed representation.
- Root scalar indexes retain the `flat_json_query_parse_value()` plain-text fallback. Non-root paths still produce no postings unless the parsed root is an object. List expansion, scalar encoding, unique checks, rebuild journal preflight, index removal/insertion order, and rollback behavior remain unchanged.
- Single-index rebuild/query paths keep the standalone extraction wrapper.

## Tests

- #184 covers legacy records created with Key Tags disabled, upgrade to mode 1, a one-record backfill step, overwrite of the already-scanned key while backfill is BUILDING, READY publication, and repeated overwrites after READY. It also checks Key Tags and two secondary indexes against the final JSON values.
- `test/bench/dblm_write_path.sh` inserts a configurable number of tagged records, builds four secondary indexes, completes Key Tags backfill, and measures a batch of overwrites with the indexes READY.

## Compatibility and invariants

- No public DBLM API or option changes.
- No LMDB named DBI, catalog, tag-ID, posting, or secondary-index encoding changes.
- The Key Tags READY state remains the only condition under which existing-key posting work is skipped.
- JSON extraction remains bounded to one old and one new short-lived document per `set()` call; no parsed object is retained across transactions or writes.

## Informational benchmark

`test/bench/dblm_write_path.sh` was run against the Stage966 baseline and Stage967 build using the same 20,000-record workload, four READY secondary indexes, and READY Key Tags. Five runs per build produced these per-overwrite averages (µs):

- Stage966: 81.25, 77.83, 99.97, 202.42, 84.42 (median 84.42 µs).
- Stage967: 70.78, 80.87, 49.38, 45.98, 45.38 (median 49.38 µs).

The median decreased by approximately 41.5%. The runs show host-load variance, so the median is more representative than an individual run. This benchmark measures the combined write path; it does not isolate each optimization independently.

## Validation

- Native GCC `make flvm jwt=0`: PASS; `make flc jwt=0`: PASS/up to date.
- Strict GCC and Clang syntax checks for `src/lib/flat_dblm_runtime.c`: PASS with `-Wall -Wextra -Werror` (excluding unused-parameter warnings).
- DBLM cases #145–184: PASS 40/40, including new #184.
- All 183 DBLM cases present in this archive (#1–5 and #7–184) pass. Case #6 is not present in this archive snapshot.
- WASM/Emscripten validation was not run because `emcc` is unavailable in this environment.
