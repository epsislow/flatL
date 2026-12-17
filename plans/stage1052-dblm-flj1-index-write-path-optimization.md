# Stage1052 — DBLM FLJ1 index maintenance on write (phase 1a)

## Goal

Reduce redundant work on `jsonFormat: 1` `dblm.set()` when READY secondary indexes are maintained. Reuse the already-parsed `DblmJsonDocument` from the write path for new-value index extraction instead of reopening the freshly encoded FLJ1 record. Use `flat_json_binary_open_fast()` for trusted stored primary values during index diffing.

## Changes

- `flat_dblm_set()` passes `&new_doc` into `dblm_index_update_record_ex()` for format 1 (same as format 0).
- `dblm_index_update_record_ex()`:
  - old FLJ1 primary: `open_fast` + binary extractor;
  - new value: if caller supplied a valid `new_doc_input`, use `dblm_index_extract_document()`; otherwise fall back to `open_fast` on `new_storage_value` + binary extractor (e.g. `dblm_index_update_record()` wrapper without a parsed tree).
- No public API, FLJ1 wire format, format 0, durability, or autocommit changes.

## Validation

- DBLM cases #220, #224, indexed `set` / overwrite paths on format 1.
- Optional: `dblm_json_path_compare.sh` smoke before/after medians on `setPath` (indexed field).

## Phase 1b — index scan `open_fast`

- `dblm_index_extract_binary_storage()` uses `flat_json_binary_open_fast()` for primary records scanned during `indexBuild()`, online rebuild, and `indexCheck()` (all routes through `dblm_index_extract_storage()` on format 1).

## Phase 1c — canonical object key lookup

- `flat_json_binary_object_get()` uses bytewise binary search on the object directory, matching the encoder's canonical key order (`flj1_key_compare`).

## Bench scratch directories

- `dblm_json_set_get_compare.sh`, `dblm_json_path_compare.sh`, and `dblm_index_cache_compare.sh` use `TMP="${TMPDIR:-/tmp}/flatl_…_$$"` (no fallback to `.`).

## Validation (1a + 1b + 1c)

- DBLM suite (234 cases).
- `test/cases/dblm/221_binary_json_accessors` and FLJ1 accessor coverage.
- A/B `dblm_json_path_compare.sh` (2000 rows): `get_path` / dotted index paths may improve on wide objects.