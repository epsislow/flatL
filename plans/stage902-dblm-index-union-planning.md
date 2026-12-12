# Stage902 — DBLM Index Union Planning

## Goal

Extend the conservative JSON_QUERY secondary-index planner to safely narrow OR expressions by unioning indexed candidate sets. The complete original JSON_QUERY evaluator remains authoritative for every candidate.

## Recognition

- Recognize exactly one OR node reachable from the expression root through AND nodes only.
- Require both OR arms to contain a safe direct-property scalar equality reachable through AND nodes only.
- Each arm must resolve to a READY secondary index. If either arm has no matching READY index, use the primary-key scan.
- OR and NOT nested inside an OR arm, multiple OR nodes, wildcard/array paths, non-equality predicates, and unsupported constants are not used to narrow candidates.
- A safe OR beneath AND ancestry is also eligible: the union is a superset for the complete conjunction, and residual predicates are checked by the full evaluator.

## Execution and consistency

- Read catalog metadata, both index posting lists, and candidate primary values from one LMDB transaction snapshot; explicit transaction handles reuse their caller-owned snapshot.
- Collect primary keys from both posting lists, sort them in bytewise primary-key order, and deduplicate overlapping records before evaluation.
- Preserve key-selector filtering, find pagination, and filtered-count semantics after union and full JSON_QUERY evaluation.
- Keep the candidate materialization cap at 262,144 keys. Allocation failures, cap overflow, or unavailable index metadata safely fall back to the primary scan.
- No index posting or candidate key is treated as a final match; full JSON_QUERY evaluation remains authoritative.

## Explain API

`dblm.explain()` reports `multi_index_union` when both OR arms resolve to READY equality indexes. Its two index entries report estimate `-1` because this stage does not estimate or reorder OR branch cardinalities.

## Tests and example

- #81 validates two-index OR union, overlapping branch deduplication, primary-key ordering, selector/pagination, filtered count, and structured explain output.
- #82 validates primary-scan fallback when one OR arm has no READY index.
- Runnable example: `examples/dblm/17_index_union_planner.fl`.
