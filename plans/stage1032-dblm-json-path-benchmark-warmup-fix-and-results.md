# Stage1032 — DBLM JSON Path Benchmark Warm-up Accounting Fix and Results

## Goal

Correct Stage1031's JSON Path benchmark so configured warm-up runs are excluded from measured samples, and record the first 2,000-row Native results supplied from the target Termux device. This stage changes benchmark tooling and documentation only; DBLM runtime behavior is unchanged.

## Bug and fix

Stage1031 used `[ "$label" != warmup-* ]` to distinguish warm-up labels. In the user's `/bin/sh` (dash), the `[` string comparison treated `warmup-*` as a literal string, so `warmup-1` was incorrectly included in the sample file. With one warm-up and three measured rounds, aggregation saw four `index_build` samples and stopped with `wrong sample count ... count=4`.

Replace that test with a POSIX `case` pattern:

- `warmup-*`: do not append sample or storage rows;
- all other labels: append to measured sample and storage files.

This preserves warm-up execution while excluding it from medians/P95 and storage output.

## Results from the user's Termux run (Stage1031 script, before accounting fix)

Configuration: 2,000 rows, 3 measured rounds, 1 warm-up, 256 MiB initial LMDB map, 2x map growth, LMDB default durability, individual autocommit writes.

The runtime workload completed all warm-up and measured phases for both formats, and every in-program assertion passed. The script then failed only during summary aggregation because the warm-up sample was counted as a fourth sample. The following medians are calculated from the three explicitly labelled measured rounds, excluding warmup-1.

| Operation | format 0 median (µs) | format 1 median (µs) | format 1 vs format 0 |
|---|---:|---:|---:|
| index build | 17,489 | 9,334 | 46.6% faster |
| index check before | 25,771 | 10,640 | 58.7% faster |
| getPath | 59,649 | 51,578 | 13.5% faster |
| setPath (indexed field) | 1,335,347 | 1,475,982 | 10.5% slower |
| delPath (unindexed field) | 626,769 | 671,139 | 7.1% slower |
| index rebuild | 17,285 | 12,919 | 25.3% faster |
| index check after rebuild | 23,073 | 9,254 | 59.9% faster |
| mapGrow API call | 197 | 154 | not a physical-resize metric |

`mapGrow` reports the API-call duration; LMDB's map remapping is not equivalent to physically allocating/touching the full enlarged address range. Do not interpret the small timing as the cost of doubling physical memory.

## Index-cache comparison from the user's Termux run

Configuration: 2,000 rows, 100 updates, 1 index, 3 measured rounds, 1 warm-up, 256 MiB map, individual autocommit updates.

| Mode | Median update time (µs) | P95 (µs) | Min–max (µs) |
|---|---:|---:|---:|
| `indexCache: 0` | 35,838 | 36,332 | 30,710–36,332 |
| `indexCache: 1` | 36,172 | 37,727 | 31,905–37,727 |

At this workload, cache mode 1 is 0.9% slower by median and 3.8% slower by the reported P95 maximum. This difference is too small and the sample count too low to justify changing the default or concluding a regression. Both modes reported `index_valid=1`, `missing=0`, `orphan=0`, `ready=1900`, and `updated=100` for all measured runs.

## Interpretation and next investigation

- FLJ1 showed a substantial improvement in index build/check/rebuild and a modest improvement in getPath in this workload.
- FLJ1 path mutation was slower in the measured workload. `setPath` is the dominant measured operation (roughly 1.3–1.5 seconds per 2,000 mutations); investigate the parse/decode, copy-on-write mutation, serialization/encoding, and normal DBLM write/index-maintenance components separately before changing runtime code.
- `delPath` showed a smaller FLJ1 cost. It should be profiled separately rather than assumed to share the exact `setPath` bottleneck.
- No runtime optimization, durability change, transaction batching, or default `indexCache` policy change is included in this stage.

## Validation

- `sh -n test/bench/dblm_json_path_compare.sh` passes.
- A shell-level check confirms `warmup-1` is excluded by the `case` branch while numeric run labels are included.
- The full 2,000-row benchmark workload and all correctness assertions were executed by the user on Termux; the only failure was the final sample-count aggregation fixed here. Rerun Stage1032 once to validate clean summaries.
