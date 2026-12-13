# Stage941 — DBLM primary-key Key Tags segment parser

## Scope

Add a standalone parser/validator for slash-separated primary-key Key Tags. It returns an owned, typed tag list and handles the leading-`#` opt-out. This stage does not connect parsing to `dblm.set`, DBLM scans, LMDB DBIs, query evaluation, `keyTagMode`, postings, backfill, or planner/API integration.

## Finalized segment rules

- Split on `/`; empty keys, empty segments (including leading/trailing/doubled `/`) are invalid for tagged keys.
- `field` is Boolean presence (`true`). `field=integer` is signed `int64`; `field:string` is a String tag.
- Field names use the exact Stage940 ASCII grammar: `[A-Za-z_][A-Za-z0-9_.-]*`, 1–255 bytes, case-sensitive. Non-ASCII field names are rejected.
- Integer syntax agrees with Stage940: optional leading `-`, decimal digits only, no leading `+`, no fraction/exponent, and range `INT64_MIN..INT64_MAX`. Leading zeroes and negative zero are accepted and canonicalized by numeric value (`001` equals `1`; `-0` equals `0`).
- String values are non-empty, valid UTF-8, and at most 4096 encoded bytes. Raw UTF-8 is preserved. `:` and `/` cannot occur in a value; `/` is the segment separator and `:` is the type delimiter. No string escape syntax exists in primary-key segments.
- Empty fields and empty Integer/String values are invalid.
- Up to 256 distinct typed tags are retained per key. Repeated Boolean fields deduplicate. Repeated identical Integer/String tags deduplicate. Multiple distinct values for one field, including values of different types, are allowed and retained.
- `#` in byte zero opts the key out of Key Tags parsing; it returns an empty tag list. The key remains an ordinary primary record. Global primary-key validation still runs first: NUL and reserved `*` are rejected even on opt-out keys. A `#` elsewhere has no special meaning.
- The parser accepts an explicit byte length, rejects embedded NUL, and does not impose a new global primary-key length limit. Existing LMDB/environment key limits remain authoritative.
- Errors use `dblm.key_tag.syntax:<reason>@<byte-offset>`.

## API

- `flat_dblm_key_segments_parse(key, key_len, out, err, err_size)` returns `0` on success and `-1` on failure.
- `FlatDblmKeySegments` owns its tag array and strings; release with `flat_dblm_key_segments_destroy()`.
- Tag type discriminator values are aligned with the approved index design: Boolean 0, Integer 1, String 2. This is a parser representation only; no index encoding is introduced.

## Tests

DBLM case 137 covers typed segments, integer canonicalization, UTF-8 values, repeated-tag deduplication, `#` opt-out, malformed/empty segments, invalid field names, integer boundaries/overflow, empty values, invalid UTF-8, and the globally reserved wildcard.

## Deferred

No write-path integration or atomic rollback behavior is implemented here. No LMDB index, index-key encoding, backfill, keyQuery dispatch/evaluation, DBLM API, or native/FLEditor examples are added.

## Validation performed

- `make -s test-dblm-key-segments TEST_BIN=/tmp/dblm_key_segments && /tmp/dblm_key_segments` — PASS.
- `bin/run_tests dblm[137]` — PASS (1/1).
- `bin/run_tests dblm[136]` — PASS (Stage940 parser regression, 1/1).
- GCC `-Wall -Wextra -Werror -fsanitize=address,undefined` with leak detection — PASS.
- Clang `-Wall -Wextra -Werror` — PASS.
