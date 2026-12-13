# Stage957 — DBLM Multi-Atom Key Tags Cursor Candidate Filtering

## Goal

Extend the Stage955/956 Key Tags + JSON equality-cursor path so selected compound Key Tags `AND` expressions can use a positive Key Tags atom as a safe cursor candidate source while retaining exact semantics for the complete expression.

## Implementation

- Added a bounded AST walk that finds a positive, indexable Key Tags atom beneath an `AND` root. Supported seeds are `field exists`, Boolean `field = true`, positive Integer comparisons, inclusive Integer `between`, and String exact equality.
- Added a cursor callback that parses each returned primary key and evaluates the complete Key Tags AST before it is admitted to the result collector. This ensures sibling predicates are not silently ignored; unsupported sibling predicates remain exact residual checks.
- The selected positive atom supplies a candidate superset; the existing Stage956 posting-stream merge still deduplicates matching canonical tag IDs and probes all READY JSON equality cursors in the same LMDB snapshot.
- Kept the established Stage952 streaming executor for compound AND trees whose selected seed is String equality. This preserves the existing multi-String-atom streaming behavior and avoids changing its execution characteristics. OR/NOT roots and expressions without a safe positive seed retain the existing fallback.
- No new runtime source file or public DBLM API was added; the WASM source list therefore requires no change.

## Correctness and limits

- The direct cursor path is an optimization only. Every candidate is rechecked against the full Key Tags AST before collection, and the normal final JSON query evaluation remains authoritative.
- JSON plans must still be pure AND equality-index leaves for the direct cursor path. Candidate/memory caps, READY checks, and safe fallback behavior remain in force.
- This stage does not yet merge posting streams for every Key Tags atom in a compound expression. It uses one positive atom as a safe cursor seed and evaluates the other predicates against the complete AST. A future stage can implement true N-way cross-atom posting-stream intersection.

## Tests

- Added DBLM case #168 for `stock exists AND active = true` combined with a READY JSON equality index; verifies find/count order and full-AST filtering.
- Added a compound query with a NOT sibling to verify that the positive atom is only a candidate superset and the full expression is still checked.
- Preserved the Stage952 compound String-AND streaming path; corrected case #161 to use an intermediate variable before `.key` access, consistent with FlatL syntax.

## Validation

- Native Clang build: PASS (`make -j2 CC=clang all`); only the existing vendored LMDB warning at `mdb.c:6583` remains.
- DBLM tests: PASS 167/167 available cases, executed in bounded ranges: #1–77 (76/76), #78 (1/1), #79–120 (42/42), #121–154 (34/34), #155–168 (14/14). Case #6 is absent.
- WASM build/runtime: not run; `emcc` is unavailable in this environment.
