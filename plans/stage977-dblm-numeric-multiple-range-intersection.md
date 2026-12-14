# Stage977 — DBLM Numeric B-tree for Multiple Range Predicates

## Goal

Extend the direct Key Tags/JSON equality-cursor intersection path so a positive `AND` expression with multiple signed-int64 range/BETWEEN predicates can still use the READY numeric B-tree.

## Design

- Any positive numeric range atom in the collected AND atoms is a safe candidate superset.
- The first positive numeric range atom is selected deterministically as the bounded numeric B-tree driver.
- Do not merge value-ordered numeric posting streams or allocate one candidate buffer per range. The numeric DBI orders by `(field,value)`, while JSON equality postings are primary-key ordered.
- The existing callback re-evaluates the complete Key Tags AST for each candidate in the same LMDB snapshot. This checks every additional numeric range, including ranges on the same field and ranges on different fields, plus all other Key Tags predicates.
- If the selected numeric candidate set exceeds `queryMaxCandidates` / `queryMaxBytes`, retain the established dictionary posting-stream fallback and report `numeric_range_candidate_budget`.
- DISABLED, NOT_FOUND, BUILDING, and PAUSED states retain the existing dictionary fallback.
- `explainAnalyze().keyTags.numericIndexUsed` is true only when the numeric B-tree actually supplied the candidate set.

## Tests

Extend DBLM case #200 with multiple range predicates on the same field and across different fields, and assert exact counts plus numeric B-tree diagnostics. Keep candidate-budget and BUILDING fallback checks.

## Validation

Use `bin/run_tests dblm[200]` and the focused DBLM regression range, strict GCC/Clang syntax checks, and `make docs`. Do not claim full suite, WASM, or platform validation unless run.
