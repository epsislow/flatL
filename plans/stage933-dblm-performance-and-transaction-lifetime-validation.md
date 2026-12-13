# Stage933 — DBLM performance coverage and transaction-reference lifetime validation

## Scope

Expand DBLM performance coverage through the existing `bin/run_tests` performance
suite, preserve cases 34–36, and add a focused native concurrency regression for
the transaction-held global-environment reference reviewed after Stage932.
No DBLM API changes, IndexedDB persistence work, or cross-process resize work are
in scope.

## Performance cases

- `perf[37]`: 100K records.
- `perf[38]`: 500K records.
- `perf[39]`: 1M records.
- `perf[40]`: indexed `delWhere` and streaming `delPrefixKeys` workloads.

Cases 37–38 report batched insert time, READY secondary-index build and
rebuild time, updates with an active index, indexed `find`/`count` correctness,
and LMDB map/data-file footprint at 100K and 500K rows. Case 39 measures
transaction-batched insert and storage footprint at 1M rows; it deliberately
omits index rebuild and update phases to keep the million-row run practical.
Case 40 validates exact indexed `delWhere` and streaming `delPrefixKeys`
results while reporting their elapsed times. Timing is informational; only
correctness and process exit are pass/fail conditions. All cases are
discoverable by `bin/run_tests perf <id>`.

## Transaction lifetime regression

`dblm[133]` holds a read transaction while another thread performs `mapGrow`
wait mode, closes the transaction owner's DB handle, then reopens the same
registry environment. It subsequently holds another read transaction while
force resize invalidates it from a foreign thread and verifies the stable
`dblm.resize.force.started` result when the owner attempts to commit. This
exercises transaction references, active transaction accounting, close/reopen,
wait notification, force invalidation, and final reference release without
changing the existing implementation.

## Validation

The targeted test harness and benchmark cases were run in the Stage933 build
environment. The 500K/1M cases remain individually selectable because they can
consume substantial disk space and runtime. WASM validation remains with the
user's Emscripten environment; this stage does not change WASM code.

## Stage933 validation results

- `bin/run_tests 'dblm[133]' -v -e -b -c` — PASS.
- `dblm[133]` repeated 10 times — 10/10 PASS.
- `bin/run_tests 'perf[37]' --categ=perf -v -e -b` — PASS (100K).
- `bin/run_tests 'perf[38]' --categ=perf -v -e -b` — PASS (500K).
- `bin/run_tests 'perf[39]' --categ=perf -v -e -b` — PASS (1M).
- `bin/run_tests 'perf[40]' --categ=perf -v -e -b` — PASS.
- Small 1K smoke runs of both benchmark scripts — PASS.
- `sh -n` for both new benchmark scripts — PASS.
- `make flvm` — PASS; existing compiler warnings in native dispatch / DBSl / LMDB remain.

### Observed benchmark samples

Times are one local run in microseconds and are informational, not thresholds.

| Case | Workload | Insert | Index build | Index rebuild | Indexed updates | Indexed count | Indexed find (10 rows) |
|---|---:|---:|---:|---:|---:|---:|---:|
| 37 | 100K | 1,559,832 | 247,530 | 417,550 | 15,392,767 | 35,168 | 16,793 |
| 38 | 500K | 7,235,274 | 1,272,299 | 3,932,153 | 14,487,204 | 48,784 | 14,588 |
| 39 | 1M | 14,404,989 | — | — | — | — | — |
| 40 | 100K bulk-delete workload | — | — | — | — | — | — |

Case 40 measured `delWhere` at 60,570 µs and `delPrefixKeys` at 129,618 µs
for 100K total rows and 10K `delWhere` matches. The 1M case is insert/storage
only; 37–38 cover the secondary-index and query-operation costs.
