# Stage884 — DBLM Multi-Index Intersection

## Goal

Extend the conservative JSON_QUERY planner from one scalar equality index to an intersection of multiple independent READY scalar indexes under AND-only ancestry.

## Planner

- Expose ordered safe-equality hints from the compiled JSON_QUERY plan.
- Recognize at most eight direct-property equality predicates with STRING, NUMBER or BOOL constants.
- Resolve every hint to a READY index definition; hints without a matching index are ignored.
- Avoid using the same JSON path more than once in one intersection.
- If no hint resolves, retain the primary-key scan. One resolved hint continues to use the indexed candidate path; multiple hints are intersected.
- Never descend into OR or NOT subtrees. The complete original JSON_QUERY plan is still evaluated for every surviving record.

## Execution and consistency

- Open one read transaction for a DB handle before reading the catalog; use that same snapshot for every index lookup and primary value read.
- Reuse an explicit transaction handle without creating a nested transaction.
- Collect primary key/value pairs from the first index, intersect later result sets by primary key, then restore bytewise primary-key order. Cap the in-memory candidate set at 262,144 records; if exceeded, discard the partial set and safely fall back to the primary scan.
- Apply key selectors and find pagination only after intersection and full JSON_QUERY evaluation.
- Preserve filtered count semantics and count each primary record once.
- Free all copied candidate buffers and close/commit or abort only planner-owned read transactions on every exit path.

## Tests

- #54 two-index AND intersection with key selector and filtered count.
- #55 primary-key ordering and pagination after intersection.
- #56 explicit write transaction visibility and committed DB-handle isolation.
- #57 use a later indexed predicate when an earlier AND predicate has no index.
- #58 do not use equality predicates found only inside an OR subtree.

## Non-goals

No index union, range/prefix lookup, array/multi-value or compound indexes, cost-based planner statistics, or online rebuild. Maximum eight index hints per plan; all final matching remains delegated to JSON_QUERY.
