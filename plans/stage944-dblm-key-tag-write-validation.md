# Stage944 — DBLM Key Tags write validation and keyTagMode foundation

## Goal

Introduce the persistent `keyTagMode` option as the first DBLM write-side integration of Stage941 Key Tags segments. This stage establishes mode compatibility and prevents malformed primary-key tags from entering a mode-1 database. It deliberately does not create postings or claim indexed-query readiness.

## Open option and persistence

- `dblm.open(path, options?)` accepts numeric `keyTagMode` 0 or 1; omitted means 0.
- Persist the setting in a reserved named settings DBI (`__flat_dblm_keytag_settings_v1`) with a versioned, fixed-size record. Persist mode 0 as well as mode 1.
- A legacy environment without the settings record is treated as mode 0 and receives the requested setting on successful open.
- A mode-0 environment may be upgraded to mode 1 after validating all existing primary keys in the open transaction. All handles to the environment must be closed first; an active shared environment rejects the different requested mode.
- A mode-1 environment may not be reopened in mode 0. A mode mismatch within an already-published process-wide environment is rejected deterministically. `dblm.clear()` and `dblm.reset()` preserve this environment-level setting; reset clears records and JSON index metadata, not Key Tags mode configuration.
- Concurrent opens serialize through the existing environment registry; the registry's effective mode must match the requested mode.

## Validation semantics

- Mode 0 preserves existing write behavior, apart from the already-global reserved `*` rejection.
- Mode 1 validates every new `dblm.set()` primary key with `flat_dblm_key_segments_parse()` before starting or mutating a write transaction. Parser errors are surfaced unchanged as `dblm.key_tag.syntax:*`.
- Leading-`#` keys remain valid opt-out keys; the segment parser still enforces global NUL and reserved-wildcard constraints.
- Enabling mode 1 scans existing primary keys in the same LMDB initialization transaction. Internal DBLM catalog/rebuild records are excluded. Any malformed legacy key aborts the open and does not persist mode 1.
- Existing values are not parsed or rewritten. Updating an existing key with a valid tag structure remains allowed; malformed legacy keys cannot be silently retained during an upgrade.

## Scope exclusions

No Key Tags postings DBI, posting maintenance, index backfill, BUILDING/READY status, key-tag planner, `delWhere()` integration, or changes to JSON_QUERY semantics. Stage943's scan-based Key Tags queries continue to work. No Native/FLEditor examples are added in this stage.

## Tests

- Case 140: mode-1 valid writes, `#` opt-out, scan query, close/reopen persistence.
- Case 141: malformed mode-1 write rejection.
- Case 142: mode-0 legacy malformed key blocks upgrade to mode 1.
- Case 143: persisted mode-1 database rejects reopen with default mode 0.
- Case 144: a valid mode-0 database can be upgraded to mode 1.
- Case 145: destructive `dblm.reset()` preserves the persistent Key Tags mode.
- Case 146: reject unsupported mode values.
- Case 147: reject a conflicting mode for an already shared process environment.
- Re-run Stage943 case 139 and the complete DBLM suite.

