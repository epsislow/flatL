# Stage951 — DBLM Adaptive Cross-Index Intersection

## Goal

Reduce temporary allocations and comparison work when READY Key Tags and JSON
secondary-index candidate sets have strongly different cardinalities. Preserve
the Stage950 candidate-superset and residual-predicate correctness model.

## Adaptive intersection

- Candidate sets remain sorted and unique in primary-key byte order.
- When the larger candidate set has at least eight times as many entries as the
  smaller set, use sparse binary probing: iterate the smaller set, binary-search
  the larger set, and compact matching candidate descriptors in the smaller
  set in place.
- The sparse path does not allocate a third candidate descriptor array or key
  arena. The larger set is released by the caller after ownership transfers to
  the result.
- For less-skewed cardinalities, retain the linear sorted merge, which has
  predictable O(n+m) comparison cost.
- Both algorithms preserve sorted output, exact key equality, and the same
  candidate superset. The complete Key Tags expression, selector, and JSON
  predicate are still reevaluated against fetched primary records.
- The same adaptive helper is shared by Key Tags Boolean intersections, JSON
  linear-plan intersections, and cross-index intersections.

## Explain

The synthetic `cross_index_intersection` operation now includes `strategy`:

- `sparse_binary_probe` for the in-place skewed-cardinality path.
- `sorted_merge` for the balanced linear merge path.

Other operation entries report `strategy = "none"`; existing fields and the
three-argument `explainAnalyze` compatibility are unchanged.

## Limits and fallback

- Existing `queryMaxCandidates` and `queryMaxBytes` limits remain authoritative.
- Sparse probing reduces intermediate allocation but does not bypass input
  materialization limits.
- If either safe candidate source cannot be materialized, Stage950's smaller
  safe source or primary-scan fallback remains in effect.
- Explicit transaction snapshots, primary-key ordering, pagination, and
  atomic `delWhere` collection are unchanged.

## Tests

- Case #160 creates a 1:10 Key Tags/JSON cardinality skew and verifies the
  `sparse_binary_probe` explain strategy plus find/count/delWhere equivalence.
- Retain all Stage950 and earlier DBLM regression cases, especially #27,
  #156–#159, backfill, posting maintenance, and transaction tests.
