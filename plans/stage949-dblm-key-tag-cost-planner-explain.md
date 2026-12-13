# Stage949 — DBLM Key Tags Cost Planner & Explain Integration

## Goal

Extend Stage948 with an explainable, cost-aware choice between a READY Key Tags
candidate source and the existing JSON secondary-index candidate plan. Preserve
all Stage948 query semantics and the primary-scan fallback.

## Cost comparison

- The Key Tags planner materializes a bounded safe candidate superset in the
  same LMDB snapshot used by explain execution. Its candidate count is an exact
  cardinality for that superset.
- The JSON planner retains its existing posting-cardinality and composite
  selectivity estimates.
- When both plans are available, choose the source with the smaller candidate
  estimate. Ties retain the existing JSON planner for compatibility.
- The selected candidate source is only an optimization. Every fetched record
  is checked against the complete Key Tags expression, selector, and JSON
  predicate.
- Key Tags not READY, unsupported expressions, or candidate-budget overflow
  do not fail the query; the JSON plan or primary scan remains available.
- This stage does not yet intersect JSON and Key Tags candidate sets.

## Explain API

Keep the existing three-argument API unchanged and add an optional fourth
argument:

```flatl
analysis = dblm.explainAnalyze(db, '*', '$.status = "ready"',
                               'platform = "mobile"')
```

When supplied, `keyQuery` is parsed with the same Key Tags grammar as `find`
and filtered `count`. The plan name is `key_tag_posting_plan` when Key Tags
wins. Its single operation is `key_tag_posting_scan`, with exact candidate
`estimate` and `actualCount`. If the JSON index estimate is lower, the existing
`linear_index_plan` is selected and Key Tags remains a residual predicate.
The existing execution metrics and three-argument behavior remain compatible.

## Tests

- Test #157 checks Key Tags wins when its candidate set is smaller than the
  JSON estimate, JSON wins when its estimate is smaller, residual predicate
  correctness, operation-level candidate metrics, and legacy three-argument
  compatibility.
- Existing DBLM suite and selector escaping tests remain required.

## Deferred

- Cross-index intersection between JSON and Key Tags postings.
- Selectivity statistics for correlated Key Tags fields.
- Planner telemetry/benchmark calibration for the mixed candidate source.
