# Stage963 – DBLM Key Tags Query Fast Paths

## Goal

Complete the Key Tags fast paths for queries that do not combine Key Tags with a JSON index, and retain safe positive candidate seeds when an `AND` expression contains residual `NOT` or other non-indexable subexpressions. The complete Key Tags AST remains the semantic authority.

## Query changes

1. For an exact positive Boolean-true, Integer-equality, or String-equality atom, resolve the canonical tag through the existing collision-checked hash dictionary and open only that tag's posting stream. Do not enumerate the full canonical dictionary for these equality cases.
2. Keep dictionary enumeration for field-existence and numeric range predicates, which can match multiple canonical tag values.
3. While building the direct Key Tags + JSON cursor plan for an `AND` expression, collect every safely indexable positive atom and skip unsupported subtrees such as `NOT` and `OR`. If at least one positive atom remains, use it (or intersect the remaining positive atoms) as a candidate superset.
4. Re-evaluate the complete original Key Tags AST for every candidate. A skipped `NOT`, `OR`, negative comparison, or other residual expression must never be treated as satisfied merely because its subtree was omitted from candidate generation.
5. If no positive atom remains, retain the established fallback. Candidate-budget overflow and unavailable/not-READY postings continue to fall back without truncating results.

This completes the standalone exact-equality path complementary to the Stage960 exact-hash path used by the cross-index cursor executor. It does not change canonical encoding, dictionary identity, postings, persistent DBI schema, or public query syntax.

## Numeric index decision (future stage)

The approved open option is additive: `numericKeyIndex`, default `0`, alongside Key Tags mode. The agreed new spelling in the combined options shape is `keyTagsMode` (plural). The existing `keyTagMode` (singular) option must remain accepted for backward compatibility; when the numeric-index stage implements the new spelling, it must treat `keyTagsMode` as an alias and reject conflicting values if both spellings are supplied. Example:

```flatl
db = dblm.open('store', {keyTagsMode: 1, numericKeyIndex: 1})
```

- `keyTagsMode: 0` (or legacy `keyTagMode: 0`): Key Tags are disabled; no Key Tags or numeric-index maintenance is performed.
- `keyTagsMode: 1, numericKeyIndex: 0` (or legacy `keyTagMode: 1`): current Key Tags behavior; equality uses the hash dictionary, and range predicates use the existing dictionary scan.
- `keyTagsMode: 1, numericKeyIndex: 1`: additionally maintain a persistent ordered numeric index for signed Integer Key Tags, used for range and inclusive `between` candidate generation.
- The numeric index must cover the complete signed `int64` range, including negative values. Its ordered encoding must sort signed integers numerically (for example, big-endian `uint64(value) XOR 0x8000000000000000`), rather than relying on the current two's-complement canonical tag encoding.
- The index adds write/storage overhead only when enabled. Exact equality continues to use the hash path and should not require a numeric range-index scan.
- Reopening a shared environment with an incompatible numeric-index setting must be rejected, consistently with the existing Key Tags mode compatibility rules.
- Enabling `numericKeyIndex` on a database that was previously opened with it disabled must not silently claim the index is ready and must not perform an unbounded build during `open`. A separate explicit `dblm.numericIndexBuild(db)` operation is required to build/backfill it; its READY state and failure/resume semantics must be designed before implementation.
- Numeric-index maintenance must be atomic with primary-record and Key Tags posting changes, and its behavior under `keyTagPrune`, `clear`, `reset`, and rebuild/backfill must be specified and tested.

The default remains `numericKeyIndex: 0` to preserve existing write cost and storage behavior. Automatic index construction during `open` is explicitly not approved.

## Deferred review items

- Oversized JSON scalar-index string keys and LMDB `MDB_MAXKEYSIZE` handling (separate stage; no silent false-negative omission).
- Cost-aware posting intersection and `MDB_GET_BOTH_RANGE`/allocation reduction.
- Duplicate key parsing and JSON extraction work on writes.
- Error-versus-fallback handling, signed integer canonical ordering, JSON number precision, and stale/dead rebuild branches not directly addressed here.

## Tests

- Case #174 verifies key-only exact String, Integer, and Boolean equality, missing exact values, and ordered result materialization.
- Case #175 verifies an indexable positive atom seeds a Key Tags + JSON cursor plan despite a residual `NOT`, and verifies complete-AST rechecking and no fallback. Existing case #160 is updated to expect the now-preferred direct cursor strategy for its positive-atom-plus-`NOT` query; its old sparse materialized-intersection expectation is superseded by this fast path.

## Validation

- Native `flvm` build with Clang and DBLM enabled: PASS. One existing LMDB unused-parameter warning remains.
- GCC strict syntax check for `flat_dblm_runtime.c` and `mod_dblm.c` (`-Wall -Wextra -Werror -Wno-error=unused-parameter`): PASS.
- DBLM cases #156–175: 20/20 PASS, including new #174/#175 and the updated #160.
- DBLM cases #1–40: 39/39 PASS (case #6 is absent from this archive snapshot).
- DBLM cases #41–76: 36/36 PASS.
- DBLM cases #78–155: the earlier #148 failure (`22` postings vs. expected `4`) was traced to test-fixture contamination, not DBLM posting maintenance: `kind = "exec"` expands `{tmp}` to the shared temporary parent, and #148 used the generic `/tmp/store` without clearing or isolating it. Stage964 gives the case a dedicated subdirectory. A fresh manual reproduction showed exactly 4 postings, 6 dictionary records, and the original C verifier passed.
- An unbounded full-suite invocation reached case #77 and exceeded the execution time limit; case #77 was not independently verified in this environment.
- Documentation generation: PASS, 89 sections. No generated documentation artifacts are included because Stage963 changes no public API documentation.
- WASM/Emscripten: not rebuilt in this environment because `emcc` is unavailable. The project owner must verify this exact stage with their existing WASM workflow.
