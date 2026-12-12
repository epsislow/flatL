# Stage905 — DBLM Cost-Based Linear Query Planner

## Goal

Replace the limited one-OR/AND-hint candidate narrowing path with a reusable
linear physical plan. Recursive traversal is used only while lowering the
JSON_QUERY boolean tree. Query execution consumes the resulting instruction
list iteratively through numbered candidate slots.

## Plan representation

The linear instruction set currently contains:

- `index_scan`: read one READY scalar-equality posting list into an output slot;
- `union`: union two input slots into an output slot;
- `intersection`: intersect two input slots into an output slot.

Each operation has a stable slot number, input slot references, optional
index/path metadata, and an estimated output cardinality. Operations are
emitted in dependency order. AND may use one indexed child as a safe superset
when its other child is not indexable; OR requires both children to have safe
candidate plans. NOT and unsupported predicates remain residual evaluator
work. The full JSON_QUERY evaluator remains authoritative for every candidate.

## Cardinality and cost estimates

Leaf equality cardinalities come from exact LMDB posting counts in the same
read snapshot as the catalog and query. Composite estimates use total primary
record count and an independence heuristic:

- AND: `left * right / totalRecords`;
- OR: `left + right - left * right / totalRecords`.

Estimates are clamped to valid set-size bounds and are diagnostic/cost hints,
not correctness assumptions. They are not persisted. The planner only reads
the total record count when at least one composite operation exists. Missing
metadata, unavailable estimates, allocation failure, or candidate materialize
cap overflow safely falls back to the primary scan. Candidate materialization
is bounded to 262,144 keys per slot and 64 MiB across live candidate slots.
Consumed input slots are released immediately after their parent set operation
completes.

## Shared execution

`dblm.find()` and filtered `dblm.count()` use the same recursive lowering and
linear slot executor. `dblm.explain()` exposes the same operation sequence in
`operations`, with estimated cardinality per slot and `estimatedCount` for the
root. Existing `plan`, `reason`, and `indexes` fields remain for compatibility.

The executor preserves explicit transaction snapshots, key selectors,
primary-key ordering, pagination, filtered-count behavior, and final
JSON_QUERY verification. The linear executor currently materializes candidate
sets; streaming COUNT consumption is a possible later optimization, not part
of this stage.

## Tests and example

- Test #84 covers `(A OR B) AND (C OR D)` and `A OR (B AND C)`, operation
  sequence/explain metadata, find ordering, and filtered count.
- Runnable example: `examples/dblm/19_cost_based_linear_query_plan.fl`.
