# Stage950 — DBLM Key Tags + JSON Cross-Index Intersection

## Goal

Extend Stage949 so `find`, filtered `count`, `delWhere`, and
`explainAnalyze` can combine READY Key Tags postings with READY JSON secondary
index candidate programs. Both candidate sources must be read from one LMDB
snapshot. The complete Key Tags expression, selector, and JSON_QUERY predicate
remain authoritative and are reevaluated for every fetched primary record.

## Candidate planning

- Materialize the safe Key Tags candidate superset when the Key Tags backfill
  state is READY and the expression has an indexable safe superset.
- Materialize the existing JSON linear-index candidate program, including its
  supported nested AND/OR union/intersection plans.
- When both sources are available within the configured candidate and memory
  budgets, intersect their sorted primary-key sets before fetching primary
  values.
- JSON materialization receives only the remaining memory budget after the
  Key Tags set has been materialized. The cross intersection receives the
  remaining budget after both input sets.
- If the intersection cannot be materialized within budget, retain the smaller
  safe source set when possible. If neither source is safe/available, use the
  existing primary scan fallback.
- If only one source is available, use it as a safe candidate superset and
  reevaluate the other predicate against the primary record.
- `NOT`, absence predicates, unsupported Key Tags expressions, and non-READY
  Key Tags remain scan/residual cases unless another source safely narrows the
  candidates.
- Preserve primary-key order, pagination, explicit transaction snapshots,
  atomic delete collection, and all existing query semantics.

## Explain integration

When both sources are materialized and intersected, `explainAnalyze` reports:

- `plan = "mixed_index_intersection"`
- `reason = "key_tag_and_json_candidate_intersection"`
- one `cross_index_intersection` operation with the exact intersection
  cardinality in `estimate` and `actualCount`
- `indexes` entries for the Key Tags and JSON secondary-index source families,
  including each input candidate cardinality
- execution counters for fetched, evaluated, and matched primary records

If a mixed plan is unavailable, Stage949's single-source cost comparison and
its fallback behavior remain in place. The three-argument `explainAnalyze`
form remains compatible.

## APIs

No public API signatures change. The integration applies to:

- `dblm.find(dbOrTransaction, keyQuery, jsonQuery, limit, offset)`
- `dblm.count(dbOrTransaction, keyQuery, jsonQuery)`
- `dblm.delWhere(db, keyQuery, jsonQuery)`
- `dblm.explainAnalyze(db, selector, jsonQuery, keyQuery)`

## Tests

- Update case #157 to verify the mixed plan, source estimates, exact
  intersection cardinality, and legacy three-argument behavior.
- Add case #158 for cross-index intersection in find/count/explainAnalyze and
  delWhere, including reduced primary-value fetch count.
- Retain selector escaping (#27), Key Tags planner (#156), posting maintenance,
  backfill, transaction, and JSON planner regression coverage.

## Deferred

- Multi-way direct intersection of individual Key Tags predicates with
  individual JSON index operations (rather than intersecting the two already
  lowered candidate sets).
- Joint selectivity statistics for correlated Key Tags and JSON fields.
- Adaptive streaming intersection that avoids materializing both candidate
  sets when one side is very large.
- Dedicated cross-index benchmark calibration.
