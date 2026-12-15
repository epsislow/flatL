# Stage996 — FGIR Instruction Limit 8192 & DBLM #196 Backfill Test

## Scope

- Raise `FGIR_MAX_INSTR` from 128 to 8192. `FgirBlock.instr` remains
  dynamically allocated and grows geometrically; the constant is the maximum
  permitted capacity, not a preallocation size.
- Correct DBLM case #196 so its numeric Key Tags B-tree backfill test allows
  six `numericIndexBuildStep(db, 3)` calls before requiring `READY`.
- Remove temporary progress/debug output and retain the original assertions
  and query/transaction coverage in #196.
- No DBLM runtime, LMDB persistence, durability, transaction, or index-planner
  behavior changes.

## Investigation and rationale

On a fresh #196 environment, the diagnostic run reported:

| Step | Processed | Total | State |
|---:|---:|---:|---|
| 1 | 0 | 16 | BUILDING |
| 2 | 0 | 16 | BUILDING |
| 3 | 1 | 16 | BUILDING |
| 4 | 4 | 16 | BUILDING |
| 5 | 7 | 16 | BUILDING |
| 6 | 8 | 16 | READY |

The test previously made only five build-step calls and then asserted
`READY`. The sixth call is required for this fixture. Calls made after
`READY` return the completed status without further backfill work.

The diagnostic output and temporary variables are not retained in the test.

## Validation

- Termux: user reported `bin/run_tests 'dblm[196]' -v -e` passed after
  raising `FGIR_MAX_INSTR` to 8192.
- Termux: user manually ran the diagnostic build against a freshly recreated
  `$TMPDIR/dblm196_numeric_range` environment. The six-step progress above
  completed with `READY`, and the test's final success marker was printed.
- The cleaned six-step test source in this patch has not yet been rerun.
  No full DBLM suite or full repository suite pass is claimed.
