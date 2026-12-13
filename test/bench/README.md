# Performance benchmarks

Run the informational benchmark suite with:

```sh
make test-perf
# or
FLAT_PERF_ROUNDS=9 bin/run_tests --each --time --categ=perf
```

`FLAT_PERF_ROUNDS` controls the number of VM executions per scenario (default: 5). Each scenario compiles once, then reports compilation time separately from the best and average VM run time. The `run_tests` `time_ms exec=...` value is the outer shell-case duration and includes source generation, compilation, and all requested rounds; use the `perf:` line for the separated measurements.

The suite is informational and does not enforce timing thresholds. It is split into these groups:

- Existing general baselines: VM loop, string churn, collection churn, basic COW, native math variable access, nested collection access, and handle churn.
- Pool scan contrasts: same number of VM variables with numeric values versus long string values that occupy string-pool slots (256 and 1024 variables), plus 128 live lists and 128 live objects against a numeric control. These are VM-level contrasts, not direct isolated timings of `flat_pool_reap_idle` / `flat_coll_reap_idle`.
- VM variable lookup: repeatedly read the first or last variable in a 256-variable table.
- VCX variable lookup: repeatedly fetch the first or last variable in a 256-variable VCX context.
- Collection COW: list `set` across 8, 64, 256, and 1024 elements; object `set` across 8, 32, 64, and 96 properties. Larger object scenarios build their initial object with repeated `O.set` calls, so their measured runtime includes setup as well as the repeated update phase. Object scenarios are kept below the current object-pool churn limit.

The benchmark shell script checks compiler and VM exit statuses before parsing timing output. This is important: a failed compile or VM execution must fail the test rather than accidentally produce a zero-millisecond result.

These benchmarks are intended to locate promising areas for profiling. They do not by themselves prove that one internal function is responsible for a measured difference; use a profiler or a dedicated C-level microbenchmark before changing the implementation.

## Remote Tunnel UDP client baseline

Case **032** (`udp_tunnel_client`) measures the native in-process
`FlatTunnelRuntimeUdpClient` steady-state outbound path with a deterministic
transport callback (no relay, browser bridge, DNS, or external network). Socket
creation, channel binding, and initial setup are excluded from the timed region.
It reports average elapsed time, datagrams/second, and MiB/second for 1, 2, 4,
and 8 concurrent virtual sockets with 16-, 256-, and 1200-byte payloads. Each
point sends 1,000 datagrams per socket and averages three rounds. Results are
informational and intentionally have no machine-dependent pass threshold.

Run it with:

```sh
bin/run_tests perf[32] --categ=perf -v -e
```

This is an adapter microbenchmark, not an end-to-end FLT1/WASM network
benchmark. In particular, its transport callback counts accepted messages
rather than writing them to a WebSocket or relay. Compare runs only on the same
machine/build configuration; use a separate E2E harness when measuring relay,
bridge, and network costs.


### DBLM adaptive index intersection

Run `sh test/bench/dblm_adaptive_intersection.sh .` from the repository root (or `FLAT_DBLM_BENCH_ROWS=5000 sh test/bench/dblm_adaptive_intersection.sh .`). The benchmark builds isolated LMDB environments for uniform, dense and highly skewed distributions, then reports matching-record counts and elapsed microseconds for five filtered-count repetitions. The default 5,000-row skewed workload exercises the sparse membership strategy; increase the row count only when the environment map size and available disk space permit it. This is an informational benchmark, not a pass/fail latency threshold.

Stage891 adds `dblm_intersection_matrix.sh`. Run `sh test/bench/dblm_intersection_matrix.sh .` to compare 2/4/8-index queries with short primary keys and 2/4-index queries with long primary keys. `FLAT_DBLM_MATRIX_ROWS` controls the short-key dataset (minimum 1,024; default 2,048); the long-key dataset uses 1,024 rows to stay within the default LMDB map size. Each query is repeated five times and reports its result count and elapsed microseconds. The benchmark is informational and does not enforce timing thresholds.

### DBLM intersection telemetry

Build a diagnostic Native runtime with `make rebuild-native dblm_trace=1`, then run `sh test/bench/dblm_intersection_telemetry.sh .`. The script sets `FLAT_DBLM_TRACE=1`, runs the 2/4/8-index matrix, and verifies that the optional `DBLM-INTERSECTION` diagnostic reports both sparse and bitmap passes plus peak temporary memory. Rebuild normally (`make rebuild-native dblm_trace=0`) to compile the counters and output path back out. The counters are diagnostic estimates of temporary candidate storage, not process-wide RSS.

### DBLM cost-based planner versus primary scan

Run `sh test/bench/dblm_planner_vs_scan.sh .` to compare the cost-based
multi-index plan with a logically equivalent primary scan at 1%, 10%, 49%,
50%, 51%, and 90% selectivity. The 49/50/51% points explicitly bracket the
2,048-candidate boundary in the default 4,096-row workload. Both query
variants use duplicated fields populated with the same values. Each run now checks the indexed and primary-scan
`explainAnalyze()` counts, their `recordsMatched` metrics, and independent
`dblm.count()` results against the known generated hit count; equal but
incorrect results (including two zero counts) fail with the diagnostic values
printed before the assertion. The output includes `EXPLAIN ANALYZE` elapsed
microseconds, primary records fetched, and full-predicate evaluations for each
path. The default
dataset is 4,096 records; set `FLAT_DBLM_COMPARE_ROWS` (minimum 1,024) and
`FLAT_DBLM_COMPARE_ROUNDS` (1–25) to adjust the workload. The benchmark
opens each environment with an explicit 64 MiB map by default so larger row
counts do not accidentally measure LMDB's 1 MiB new-environment default; set
`FLAT_DBLM_COMPARE_MAP_SIZE` (minimum 1 MiB) to override it. Results are
informational and have no machine-dependent pass threshold.

For planner temporary-memory telemetry, rebuild with
`make rebuild-native dblm_trace=1` and run the benchmark with
`FLAT_DBLM_TRACE=1`. The diagnostic `DBLM-INTERSECTION` output reports peak
estimated temporary bytes for candidate descriptors, the key arena, and
membership storage. This is a planner-temporary-memory estimate, not total
process RSS; telemetry is compiled out in the normal build. Rebuild normally
with `make rebuild-native dblm_trace=0` afterward.
