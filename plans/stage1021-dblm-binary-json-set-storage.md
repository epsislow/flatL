# Stage1021 — DBLM Binary JSON `set()` Storage Integration

## Goal

Integrate `jsonFormat: 1` into the primary-value write path while preserving the public JSON-text input contract, per-call autocommit, explicit transaction behavior, LMDB durability settings, and secondary-index maintenance.

## Changes

- For `jsonFormat: 1`, parse the incoming JSON once into a `DblmJsonDocument`, reject invalid JSON, encode the parsed tree with the existing FLJ1 codec, and store the resulting bytes in the primary DBI.
- Reuse the already-parsed new document for READY secondary-index extraction; do not parse the input a second time for each index.
- When overwriting a format-1 record, decode the previous FLJ1 value before extracting its old secondary-index keys.
- Make primary-record index build/rebuild and index consistency-check extraction dispatch on the environment's stored format, decoding FLJ1 records while continuing to parse format-0 JSON text.
- Keep rebuild-journal payloads in their existing JSON-text representation because journal replay consumes the public input form; primary records and source snapshots retain their selected storage representation.
- Reject writes in reserved `jsonFormat: 2` rather than silently storing format-0 text under a different persistent format identity.
- Leave `jsonFormat: 0` storage byte-for-byte unchanged.
- Add DBLM case #220. It writes and overwrites nested values in format 1, opens the raw LMDB primary DBI to verify the `FLJ1` envelope, decodes the stored bytes for comparison, and confirms invalid JSON is not persisted.

## Deliberate stage boundary

`dblm.get()` still returns the raw stored bytes for format 1 in this intermediate stage. Stage1022 will decode FLJ1 and preserve the existing public JSON-text return value. Callers must not use `get()` on a format-1 environment until Stage1022 is applied.

## Validation

- Compile `flat_dblm_runtime.c` and the new case #220 with POSIX feature macros.
- Run `bin/run_tests 'dblm[220]' -v -e -o`.
- Run `bin/run_tests 'dblm' -v -o` to confirm format-0 behavior and existing DBLM features remain green.
- The user-side runtime test remains the final validation; static compilation alone is not a pass claim.
