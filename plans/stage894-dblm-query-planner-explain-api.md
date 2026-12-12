# Stage894 — DBLM structured query planner explanation

## Scope

Expose the JSON_QUERY planner's selected access path as a FlatL value rather
than requiring callers to parse diagnostic stderr output. The API is
read-only and advisory; it does not execute the query or scan primary records.

## API

`dblm.explain(dbOrTransaction, keysSelector, query) -> OBJECT`

The returned object contains `plan`, `reason`, and `indexes`. `plan` is
`primary_scan`, `single_index`, `multi_index_intersection`, or `multi_index_union`. Each selected
index entry contains its catalog name, JSON path, posting estimate, and order.
Single-index plans report estimate `-1` because the runtime keeps that lookup
streaming and does not issue a separate cardinality estimate. Multi-index
plans use exact posting cardinalities from one LMDB snapshot and report the
same selectivity order used by the execution planner.

The selector is parsed and validated for API consistency with `find`; actual
selector filtering remains part of normal query execution. The explanation
only describes safe equality-index narrowing. Full JSON_QUERY evaluation
remains authoritative, and unsupported predicates continue to be handled by
the evaluator or primary-scan fallback.

## Validation

- DBLM test #71 validates multi-index explanation, exact posting estimates,
  primary-scan explanation for a query with no safe equality hints, and
  unchanged `find` results.
- The existing DBLM explain diagnostic test #70 remains in place.
- No persistent LMDB format or existing API semantics changed.
