# Stage913 — DBLM planner benchmark result validation

## Problem

The Stage911 benchmark only asserted that the indexed and primary-scan `actualCount` values were equal. Two incorrect results (for example, both zero) could therefore pass that equality check. The assertion ran before diagnostic values were printed, so a failed run could terminate with only `Aborted` and no useful context.

## Changes

- Calculate the expected number of hits from the generated workload and print it in the benchmark header.
- Print indexed and primary `EXPLAIN ANALYZE` output before assertions.
- Print each `actualCount` and each independent `dblm.count()` result.
- Assert both `actualCount` values equal the expected count.
- Assert both `execution.recordsMatched` values equal the expected count.
- Assert both independent `dblm.count()` values equal the expected count.
- Retain the cross-path equality and selected-plan assertions.
- Update benchmark documentation to explain that equal but incorrect counts fail.

## Validation

- Run `sh test/bench/dblm_planner_vs_scan.sh .` across 1%, 10%, 50%, and 90% selectivity.
- Run `bin/run_tests perf[36] --categ=perf -v -e`.
- No machine-specific timing thresholds are introduced.
- The full DBLM resource-limits audit remains a subsequent stage.
