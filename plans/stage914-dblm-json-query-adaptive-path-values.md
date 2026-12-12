# Stage914 — JSON_QUERY adaptive path-value allocation

## Context and finding

The Stage913 planner-vs-primary-scan benchmark produced correct match counts, but on Termux the process intermittently aborted during the primary `EXPLAIN ANALYZE` scan. A GDB backtrace localized the abort to Android Scudo's secondary allocator while `jq_path_values()` was allocating memory, called from `jq_eval()` through `flat_json_query_match()` and `dblm_query_scan_item()`.

The previous `jq_path_values()` implementation allocated two arrays at the full `JQ_MAX_VALUES` capacity for every path evaluation. That made even small JSON_QUERY paths request large temporary buffers repeatedly during record scans. The backtrace establishes the failing allocation path; it does not by itself prove a single allocator defect or exclude all platform-specific contributing factors.

## Implementation

- `jq_path_values()` now starts with capacity 4 for its current and next value arrays.
- Both arrays grow geometrically only when wildcard/path expansion actually produces more values.
- Growth is capped by the existing `JQ_MAX_VALUES` limit; this stage does not raise that limit or change public APIs.
- The function returns its allocated result vector to `jq_eval()`, which releases it on both normal and negated predicate paths.
- Added `json#51`, which evaluates a nested wildcard path producing more than four values and verifies that dynamic growth still finds the expected value.

## Validation

- Focused JSON and DBLM tests passed locally after building the required native plugins: `json` and `dblm[25,48-65,81-82]` (28/28 selected tests).
- The 4,096-row planner-vs-primary-scan benchmark passed locally for 1%, 10%, 50%, and 90% selectivity with five warmup rounds.
- On Termux, after applying the patch, the user reports two batches of three benchmark runs without another abort. The supplied 90% output shows all four independently checked counts equal the expected 3,686 and reaches the post-close checkpoint.
- This is strong practical evidence that the allocation change addresses the observed failure mode. The intermittent abort has not been reproduced after the change; the exact allocator-level trigger remains unproven.

## Scope

This stage reduces transient JSON_QUERY path-value allocation pressure. It does not complete the broader DBLM resource-limits audit from Stage912, change the maximum number of path values, alter planner budgets, or change LMDB capacity behavior.
