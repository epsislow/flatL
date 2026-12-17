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
multi-index plan with a logically equivalent primary scan at 0.1%, 1%, 10%,
49%, 50%, 51%, and 90% selectivity. The 49/50/51% points explicitly bracket the
2,048-candidate boundary in the default 4,096-row workload. Both query
variants use duplicated fields populated with the same values. Each run now checks the indexed and primary-scan
`explainAnalyze()` counts, their `recordsMatched` metrics, and independent
`dblm.count()` results against the known generated hit count; equal but
incorrect results (including two zero counts) fail with the diagnostic values
printed before the assertion. The output includes `EXPLAIN ANALYZE` elapsed
microseconds, primary records fetched, and full-predicate evaluations for each
path. The default
dataset is 4,096 records; set `FLAT_DBLM_COMPARE_ROWS` (minimum 1,024) and
`FLAT_DBLM_COMPARE_ROUNDS` (1–25) to adjust the workload. Per-round query
samples are summarized as median and P95, and JSON index-build time is
reported separately from query time. The benchmark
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

### DBLM scale and bulk-delete benchmarks (Stage933)

These informational benchmarks are registered as `perf[37]`–`perf[40]`, so they
can be selected through `bin/run_tests` (for example, `bin/run_tests 'perf[37]'`).
Cases 37 and 38 exercise 100K and 500K primary records respectively. They
report transaction-batched insert time, secondary-index build and rebuild time,
updates while the index is READY, indexed `find`/`count` timings and correctness,
and LMDB map/data-file footprint. Case 39 scales the transaction-batched insert and
storage-footprint measurement to 1M records; it intentionally omits the index
rebuild/update phase so the million-record baseline stays practical. The shared
`FLAT_DBLM_SCALE_MAP_SIZE` controls map size (default 1 GiB), and
`FLAT_DBLM_SCALE_UPDATE_ROWS` controls the update sample in cases 37–38.

Case 40 measures indexed `delWhere` on a selective keyspace and streaming
`delPrefixKeys` on a separate keyspace. `FLAT_DBLM_BULK_ROWS`,
`FLAT_DBLM_BULK_MATCHES` and `FLAT_DBLM_BULK_MAP_SIZE` control its workload
(defaults: 100K rows, 10K matching rows and 1 GiB map).

All timings are informational: the tests assert generated record counts and
query/delete results, not machine-dependent latency thresholds. These cases
are intentionally separate because the 500K/1M datasets can require substantial
memory, map space and runtime. Existing DBLM cases 34–36 remain unchanged.


### DBLM multi-value extraction allocation benchmark (Stage968)

Run `sh test/bench/dblm_multivalue_extraction.sh .` after building `bin/flc`, `bin/flvm`, and the Native `list`/`math` plugins. `FLAT_DBLM_ARRAY_VALUES` selects 8–512 distinct values in one indexed JSON array (default 128); `FLAT_DBLM_ARRAY_WRITES` selects repeated overwrite count (default 2,000). The benchmark reports average overwrite time with a READY multi-value index. It is informational and does not enforce a machine-dependent threshold. Stage968 reduces descriptor-array reallocations; the benchmark does not isolate allocator calls or prove a before/after speedup by itself.

### DBLM cross-platform strategy matrix (Stage979)

Case **202** is registered under `test/cases/dblm/` with `categ = "perf"`.
It runs the shared DBLM strategy suite on Native; `make test-perf` includes it.
The suite covers primary scan versus JSON secondary indexes, Key Tags
hash/dictionary/posting paths, numeric B-tree ranges, JSON + Key Tags cursor
intersections, numeric B-tree + JSON cursor intersections, dictionary fallback,
candidate-budget fallback, and uniform/dense/skewed distributions. Selectivity
points include 0.1%, 1%, 10%, 49%, 50%, 51%, and 90% where applicable.

Each generated `.fl` source is executed against a fresh isolated database on
Native and, when requested, FLEditor WASM. The same source and deterministic
fixture/query assertions are used on both runtimes. Stable result/strategy and
planner-metric records are compared between the two runs; elapsed times are
reported separately. Warm-up runs are excluded from measured samples. Query
samples are summarized as median and nearest-rank P95 microseconds. Index
build/backfill time is reported separately from query time. `explainAnalyze`
metrics include selected strategy, numeric-index state/use, fallback reason,
postings read, candidate counts, records evaluated, and temporary candidate
buffer bytes.

Default profile (kept intentionally small for the regular `perf` category):

```sh
bin/run_tests 'dblm[202]' --categ=perf -v -e
```

Run the same suite on both Native and FLEditor WASM after building both
runtimes (`emcc` and Node.js required):

```sh
make test-dblm-perf-cross-platform
```

The workload can be scaled explicitly. `FLAT_DBLM_PERF_ROWS` accepts 2,000 to
1,000,000 (use 10,000, 100,000 or 1,000,000 for larger profiles), and
`FLAT_DBLM_PERF_ROUNDS` accepts 3 to 50. For example:

```sh
FLAT_DBLM_PERF_ROWS=10000 FLAT_DBLM_PERF_ROUNDS=5 make test-dblm-perf-cross-platform
```

Set `FLAT_DBLM_PERF_SCALE=1` to include the separate storage-scale workload.
All timings are informational; correctness and result equivalence are
asserted, but there are no machine-dependent latency thresholds. Larger
profiles can require substantial build time, memory, and LMDB map space.

The numeric Key Tags range comparison is available directly through
`sh test/bench/dblm_numeric_keytag_range.sh .`. It compares dictionary lookup
with a READY numeric B-tree at 0.1%, 1%, 10%, 50%, and 90% selectivity. It
asserts the chosen `keyTags.strategy`/`numericIndexUsed` state and reports
separate Key Tags/numeric index build time plus median/P95 query samples.
`sh test/bench/dblm_numeric_json_cursor.sh .` adds the numeric B-tree + JSON
cursor path, the NOT_BUILT dictionary fallback, and candidate-budget fallback;
it reports postings, candidate counts, records evaluated, temporary candidate
bytes, and separate Key Tags/JSON/numeric index build times.

### DBLM independent scale benchmark phases (Stage980)

Run only the operation you want, without executing the other `perf` cases:

```sh
bin/run_tests 'perf[41]' --categ=perf -v -e  # batched insert only
bin/run_tests 'perf[42]' --categ=perf -v -e  # updates with READY JSON index
bin/run_tests 'perf[43]' --categ=perf -v -e  # secondary-index build only
bin/run_tests 'perf[44]' --categ=perf -v -e  # indexed count/find only
```

The phase cases default to 100K rows. Override the fixture size and update
sample when invoking the runner, for example:

```sh
FLAT_DBLM_SCALE_ROWS=500000 FLAT_DBLM_SCALE_UPDATE_ROWS=25000 \
  bin/run_tests 'perf[42]' --categ=perf -v -e
```

For `perf[42]`, fixture insertion and JSON index construction happen before
the timer; only the writes that update records while the index is READY are
measured. Likewise, `perf[43]` excludes fixture insertion from index-build
timing, and `perf[44]` excludes both fixture insertion and index construction
from query timings. Every invocation uses a fresh temporary database and
checks expected record counts. Existing combined cases 37–39 remain available.


### DBLM unchanged-index-value update benchmark (Stage981)

Case **045** (`perf[45]`) updates records individually through `dblm.set(db,
...)` while a READY JSON index is active, but keeps the indexed `state` value
unchanged and changes only the non-indexed `payload`. Fixture insertion and
index build are outside the timed interval. The case verifies both the unchanged
indexed population and the updated payload count. Run it with:

```sh
bin/run_tests 'perf[45]' --categ=perf -v -e
FLAT_DBLM_SCALE_ROWS=500000 FLAT_DBLM_SCALE_UPDATE_ROWS=25000 bin/run_tests 'perf[45]' --categ=perf -v -e
```

Compare with `perf[42]` on the same machine and row/update counts. Both preserve
per-call autocommit and default LMDB durability; the benchmark does not introduce
explicit transaction batching or disable synchronization.

### DBLM unindexed-update benchmark (Stage982)

Case **046** (`perf[46]`) updates existing records individually through
`dblm.set(db, ...)` with no secondary JSON index and Key Tags disabled. Fixture
insertion is outside the timed interval. The case verifies that every updated
payload is visible. This isolates the path where Stage982 can skip the old
primary-value `mdb_get()` entirely. Run it with:

```sh
bin/run_tests 'perf[46]' --categ=perf -v -e
FLAT_DBLM_SCALE_ROWS=500000 FLAT_DBLM_SCALE_UPDATE_ROWS=25000 bin/run_tests 'perf[46]' --categ=perf -v -e
```

Compare #46 before/after Stage982 on the same machine and row/update counts.
Cases #42 and #45 remain useful regression benchmarks, but their READY JSON
index requires the old value and therefore does not exercise this optimization.

### DBLM per-handle catalog-cache comparison (Stage998)

Case **047** (`perf[47]`) compares `indexCache: 0` and `indexCache: 1` on
identical fresh LMDB fixtures. Defaults are 500,000 initial records, 25,000
individual autocommit updates, one warm-up per mode, and five measured rounds
per mode. Fixture insertion is performed in one setup transaction and index
construction is outside the timed interval; every measured update is an
individual `dblm.set(db, ...)` autocommit with the default LMDB durability
settings. No `noSync` or grouped update transactions are used.

Each sample checks the final indexed populations and runs `dblm.indexCheck()`
to require a valid index with zero missing/orphan entries. The script alternates
mode execution order between rounds and reports median, nearest-rank P95,
minimum, and maximum update time in microseconds. Timings are informational;
there are no machine-dependent pass/fail thresholds.

Run the full requested workload:

```sh
bin/run_tests 'perf[47]' --categ=perf -v -e
```

Or invoke the script directly:

```sh
sh test/bench/dblm_index_cache_compare.sh .
```

Override the workload for a quick smoke test or a different device profile:

```sh
FLAT_DBLM_INDEX_CACHE_ROWS=2000 \
FLAT_DBLM_INDEX_CACHE_UPDATES=100 \
FLAT_DBLM_INDEX_CACHE_ROUNDS=3 \
FLAT_DBLM_INDEX_CACHE_WARMUPS=0 \
FLAT_DBLM_INDEX_CACHE_MAP_SIZE=268435456 \
  sh test/bench/dblm_index_cache_compare.sh .
```

Environment variables:
- `FLAT_DBLM_INDEX_CACHE_ROWS` (default `500000`)
- `FLAT_DBLM_INDEX_CACHE_UPDATES` (default `25000`, must not exceed rows)
- `FLAT_DBLM_INDEX_CACHE_ROUNDS` (default `5`, minimum `3`)
- `FLAT_DBLM_INDEX_CACHE_WARMUPS` (default `1`)
- `FLAT_DBLM_INDEX_CACHE_MAP_SIZE` (default `2147483648` bytes)

The benchmark isolates the per-handle global catalog-cache policy introduced
in Stage997. It does not measure explicit-transaction Stage897 cache behavior.


### DBLM per-handle catalog-cache phase diagnostics (Stage1000)

Case **047** (`perf[47]`) now emits `DBLM-INDEX-CACHE-PHASE` start/finish
records from inside each FlatL process. The finished records include
`elapsed_us` for database open, fixture insertion, fixture commit, index definition, and index
build, pre-update index check, timed updates, each indexed lookup, post-update
index check, and database close. This makes the last active phase visible
alongside the existing child-process heartbeat.

The original `DBLM-INDEX-CACHE|...|elapsed_us=` record remains the authoritative
update-loop timing with unchanged timer boundaries. The fixture, update count,
individual autocommit behavior, LMDB durability, correctness assertions, and
summary calculations are unchanged. Heartbeats still indicate process
liveness only.

### DBLM per-handle index-catalog cache scaling (Stage1002)

Case **47** compares `indexCache: 0` and `indexCache: 1` for the same individual
autocommit update workload while varying the number of READY JSON secondary
index definitions. Set `FLAT_DBLM_INDEX_CACHE_INDEXES` to 1, 8, 16, or 32 (the
runtime's current maximum). Each record contains the indexed `state` field plus
fixed values for every additional indexed field. The update changes only
`state`; all other indexed values remain identical, exercising the unchanged
posting fast path while increasing catalog size. The phase output separately
reports fixture setup, definition/build/check work, and timed updates. Run each
catalog size as a separate invocation so the resulting summaries remain easy
to compare. This is informational and has no timing thresholds.

Stage1003 builds the DBLM index-cache benchmark fixture JSON from short runtime
string fragments so catalog sizes of up to 32 indexes stay within FlatL source
and native-call payload limits.

### DBLM ordinary JSON set/get format comparison (Stage1034)

Case **048** (`perf[48]`) compares the normal `dblm.set()` and `dblm.get()`
paths for `jsonFormat: 0` (JSON text) and `jsonFormat: 1` (FLJ1). Each run uses
a fresh LMDB environment and identical keys and JSON payloads. It measures
individual autocommit inserts, individual autocommit updates, sequential reads,
and reverse-order reads. Fixture creation for updates and reads is not hidden
inside a transaction: all writes use the ordinary per-call `dblm.set()` path
and LMDB's default durability settings. No secondary indexes, `noSync`, or
transaction batching are enabled, so the baseline isolates the primary KV and
JSON serialization paths.

The default is 2,000 records, all records updated, one separate warm-up and
three measured rounds. Execution order alternates between formats. Each read
checks the returned JSON against the expected value; sample counts are checked
before median/P95/min/max summaries are emitted. Storage map/used/data-file
sizes are reported separately from timed operations. Timings are informational
and have no machine-dependent thresholds.

Run it with:

```sh
bin/run_tests 'perf[48]' --categ=perf -v -e
```

Or invoke directly with a smaller workload:

```sh
FLAT_DBLM_JSON_SET_GET_ROWS=2000 \
FLAT_DBLM_JSON_SET_GET_UPDATES=2000 \
FLAT_DBLM_JSON_SET_GET_ROUNDS=3 \
FLAT_DBLM_JSON_SET_GET_WARMUPS=0 \
sh test/bench/dblm_json_set_get_compare.sh .
```

### DBLM indexed KV vs JSON path (get/set vs getPath/setPath)

`dblm_json_kv_vs_path_indexed.sh` uses the same indexed record fixture as
`dblm_json_path_compare.sh` (`profile.city` secondary index, small nested JSON
object). After `indexBuild`, it times text `getPath` / `get` / `setPath` / `set`
and, on **jsonFormat 1 only**, the matching `getPathVal` / `getVal` /
`setPathVal` / `setVal` operations on the same keys and field updates. Each
measured round rebuilds the dataset in a fresh working directory; timings are
informational.

```sh
FLAT_DBLM_KV_PATH_ROWS=2000 \
FLAT_DBLM_KV_PATH_ROUNDS=3 \
FLAT_DBLM_KV_PATH_WARMUPS=1 \
sh test/bench/dblm_json_kv_vs_path_indexed.sh .
```

Summaries are emitted as `DBLM-KV-PATH-SUMMARY|format=0|1|op=...|median_us=...`.
Per-operation totals cover all `ROWS` keys in one loop (divide by `ROWS` for a
rough per-key average).

### DBLM `*Val` vs `json.parse` / `json.stringify` (format 1, indexed)

`dblm_json_val_vs_stringify_indexed.sh` measures the **application-shaped** path:

- `get_val`: `dblm.getVal` + field access
- `get_text`: `dblm.get` + `json.parse` + field access
- `set_val`: `dblm.setVal` with an OBJECT literal
- `set_text`: `json.stringify` + `dblm.set`

```sh
FLAT_DBLM_VAL_STR_ROWS=500 FLAT_DBLM_VAL_STR_ROUNDS=3 FLAT_DBLM_VAL_STR_WARMUPS=0 \
sh test/bench/dblm_json_val_vs_stringify_indexed.sh .
```
