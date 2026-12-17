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

## Validation (1a + 1b)

- DBLM suite (232 cases) after 1b.
- A/B `dblm_json_path_compare.sh` (2000 rows): expect larger gains on `index_build` / `index_check_*` than on `set_path` alone.