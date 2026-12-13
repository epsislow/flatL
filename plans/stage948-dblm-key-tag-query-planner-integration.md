# Stage948 — DBLM Key Tags Query Planner Integration

## Goal

Use the persistent Key Tags postings introduced in Stage945 and published by
Stage946 to narrow primary-key candidates for `find()`, filtered `count()`, and
`delWhere()`. Keep the complete Stage942 matcher and JSON_QUERY evaluator as the
semantic authority. The planner is eligible only when the backfill state is
`READY` in the same LMDB transaction snapshot used to read postings and primary
values.

## Posting lookup

Add a runtime lookup operation that:

- requires an explicit transaction handle so dictionary metadata, postings,
  and primary values are read from one LMDB snapshot;
- checks persistent `keyTagMode` and KTB1 `READY` metadata in that snapshot;
- scans the canonical tag dictionary, comparing the complete field/type/value
  bytes rather than trusting a hash as identity;
- reads the `MDB_DUPSORT` primary-key postings for each matching tag ID;
- returns a safe scan-fallback indication when Key Tags are disabled or the
  backfill is not READY.

The initial posting leaf support is field existence, Boolean `= true`, signed
Integer comparisons (`=`, `>`, `>=`, `<`, `<=`) and inclusive Integer
`between`, and exact String equality. The planner intentionally does not create
posting candidates for Boolean absence/false, `!=`, or `NOT`.

## Boolean candidate planning

Lower the Key Tags AST recursively into bounded candidate sets:

- A supported leaf reads all matching tag postings, then sorts and deduplicates
  primary keys (a field may have multiple values and types).
- `AND` intersects two supported children. If only one child is indexable, it
  is retained as a safe candidate superset and the full AST is re-evaluated.
- `OR` requires both children to be safely planned; otherwise the whole query
  falls back to the primary scan.
- `NOT` and negative predicates remain residual evaluation. A positive `AND`
  sibling may still provide a safe candidate superset.
- Candidate count, packed key storage, and temporary set operations obey the
  configured `queryMaxCandidates` and `queryMaxBytes` limits. Any budget
  overflow abandons the candidate plan and falls back without truncating
  results.

Every candidate is checked against the original complete Key Tags AST, the
selector, and the JSON_QUERY expression. Candidate order is restored to
bytewise primary-key order before pagination or result materialization.

## API integration

`find()` and filtered `count()` invoke the Key Tags planner when `keyQuery` is a
Key Tags expression. Selector-only queries retain their existing selector
path. JSON_QUERY is evaluated after Key Tags candidate retrieval; this stage
does not compose JSON scalar-index postings and Key Tags postings into one
cross-index intersection plan.

`delWhere(db, keyQuery, jsonQuery)` accepts the same selector/Key Tags dispatch
as `find()` and filtered `count()`. A READY Key Tags candidate plan is executed
inside the existing write transaction, and matching primary keys are collected
before deletion so posting cursors are closed before postings are modified. If
no safe plan is available or the candidate/collector limits are reached,
`delWhere()` evaluates both predicates while streaming the primary write cursor.
Both paths remove primary records and their Key Tags/JSON-index postings
atomically.

Explicit read/write transaction handles retain their caller-owned snapshot.
No planner work occurs on open, and no rebuild is started implicitly.

## Tests

- Test #156 verifies scan fallback before READY, READY posting plans for String,
  Integer, Boolean-true, and field-existence leaves, AND/OR behavior, residual
  `NOT`/`!=` verification, JSON_QUERY and selector filtering, explicit write
  transaction visibility, `delWhere()` posting-plan and scan-fallback paths,
  and candidate-cap fallback equivalence.
- Full DBLM suite: 155 selected tests, all passing.
- Clang Native build and GCC `-fsyntax-only` checks pass. GCC syntax checking
  reports existing typedef redefinition warnings from shared headers.
- Documentation generator writes 89 sections.
- Emscripten is not available in the implementation environment; actual WASM
  link and browser validation remain a user-side check. `Makefile.wasm` retains
  the Stage947 DBLM source-list fix.

## Deferred

- Cost/selectivity estimates and optimal ordering for Key Tags intersections.
- A combined JSON-index/Key-Tags cross-index plan.
- Key Tags planner details in `explain()` / `explainAnalyze()`.
- Posting plans for negative predicates using a primary-key universe/complement.
