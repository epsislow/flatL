# Stage1019 — DBLM `jsonFormat` Persistent Environment Configuration

## Goal

Implement the `dblm.open(path, { jsonFormat: N })` environment setting and persist the selected format before any primary-value storage integration. Format 0 remains the default; format 1 selects FLJ1 storage for a later stage; format 2 is reserved.

## Runtime changes

- Added `jsonFormat` parsing to `dblm.open()` with accepted values 0, 1, and 2; omitted option defaults to 0.
- Added `flat_dblm_open_ex_cache_format()` while preserving the existing C `flat_dblm_open_ex()` and `flat_dblm_open_ex_cache()` signatures and their format-0 default.
- Persisted the selected format as an eight-byte little-endian `json_format` value in the existing `__flat_dblm_meta_v1` metadata DBI, in the same initial open transaction as other environment metadata.
- New LMDB environments may select 0, 1, or 2. Existing environments without the marker are treated as legacy format 0; format 0 is recorded when they are opened.
- A persisted format mismatch or corrupt metadata rejects open. Same-process handles also compare the format in the shared environment registry.
- Format 2 is accepted and persisted as reserved; it has no value codec or runtime behavior in this stage.

## Compatibility and scope

- Existing C open APIs remain source-compatible and default to format 0.
- Existing environments without a marker are never silently reinterpreted as format 1 or 2.
- No migration, mixed-format records, `dblm.set()`/`dblm.get()` changes, index changes, durability changes, or FLJ1 codec changes.

## Tests

- Added DBLM case 219 for selecting format 1 and format 2 on new environments, persistence across close/reopen, and rejection of mismatched formats.
- Runtime test execution must be confirmed on the user's Native build.
