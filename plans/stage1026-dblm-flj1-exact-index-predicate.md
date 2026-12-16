# Stage1026 — DBLM FLJ1 Exact-Index Predicate Execution

## Goal

Reduce redundant FLJ1 opens, JSON_QUERY evaluation, and primary-value fetches
when READY JSON secondary-index postings already represent the complete query
predicate exactly. Preserve correctness for candidate supersets, residual
predicates, Key Tags combinations, `jsonFormat: 0`, and transaction snapshots.

## Design

- Extend the linear JSON index plan with an `exact` property. A scalar equality
  index leaf is exact for its AST atom. An AND/OR composite is exact only when
  both child plans exist and both are exact. A plan is eligible for bypass only
  when its root AST node is the complete JSON_QUERY root.
- For `jsonFormat: 1`, an eligible exact plan bypasses the redundant binary
  JSON_QUERY matcher. This applies to single equality leaves, fully indexed
  AND intersections, and fully indexed OR unions.
- Partial AND candidate plans, OR branches with residual conditions, NOT, and
  all other non-exact plans keep the existing full FLJ1 matcher.
- Exact count and `delWhere()` execution consume candidate primary keys without
  fetching the corresponding primary values. Add an extended multi-cursor
  intersection API that can emit matching keys without `mdb_get`; retain the
  original value-fetching API as a compatibility wrapper. `find()` still fetches
  each returned value and decodes it only to preserve the established
  `{key,value}` result contract.
- If a plan falls back after the exactness decision (for example, a cursor
  merge cannot be used), restore the original query pointer before the caller
  performs the primary-scan fallback.
- No persisted catalog, posting, journal, or FLJ1 storage format changes.
  Format 0 remains unchanged.

## Tests

- Add DBLM case #225 for exact single-index equality, exact OR union, exact
  multi-index AND cursor intersection, residual non-indexed predicates,
  `find()` pagination, `count()`, and exact indexed `delWhere()`.
- Retain coverage from cases #052, #062, #085, #158, #164, and #222–224 for
  transaction visibility, JSON planner behavior, Key Tags cross-intersection,
  cursor merge, binary JSON matching, and FLJ1 index maintenance.

## Validation

- `mod_dblm.c` passes GCC `-Wall -Wextra -Werror -fsyntax-only`.
- Native `flvm` and `libflat_list.so` build with Clang and `jwt=0` in this
  environment; the optional TF-PSA-Crypto build dependency is unrelated.
- DBLM cases #052, #062, #085, #158, #164, and #222–225 pass individually.
- JSON suite passes 52/52.
