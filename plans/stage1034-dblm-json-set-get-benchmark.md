# Stage1034 – DBLM ordinary JSON set/get benchmark

## Goal
Establish a directly comparable baseline for the ordinary `dblm.set()` and
`dblm.get()` APIs with JSON text (`jsonFormat: 0`) and FLJ1 (`jsonFormat: 1`).
The priority is primary KV throughput and serialization/deserialization, not
JSON Path operations.

## Workload
- Identical fresh LMDB environments, keys, payloads, and map size for each format.
- Individual `dblm.set()` calls for inserts and updates (autocommit per call).
- Sequential and reverse-order `dblm.get()` passes over the updated fixture.
- Read values are checked against the expected JSON text.
- No secondary indexes, `noSync`, or grouped write transactions.
- Separate warm-up and exactly three measured rounds by default; alternate
  format order between rounds.
- Report median, nearest-rank P95, min/max, and storage footprint outside the
  timed intervals. No timing pass/fail thresholds.

## Interpretation
This benchmark isolates the ordinary no-index DBLM primary KV path. It does
not itself prove which internal function is responsible for a timing difference.
Use its results to choose targeted profiling before making zero-copy changes.
Index-maintenance workloads remain separate and should not be mixed into this
baseline.

## Validation
Run shell syntax checks, a small Native smoke workload, and the registered
`perf[48]` case where the required Native binaries are available. Record actual
results; do not infer a performance win from the benchmark implementation.
