# Stage1031 — DBLM JSON Format and JSON Path Performance Baseline

## Goal

Establish repeatable Native performance baselines for DBLM JSON text (`jsonFormat: 0`) and FLJ1 (`jsonFormat: 1`), JSON Path operations, secondary-index lifecycle, index-cache behavior, and LMDB map/storage telemetry. This stage is measurement-only: it does not change DBLM runtime behavior, LMDB durability, transaction semantics, or autocommit behavior.

## Benchmarks

### JSON format and JSON Path

Added `test/bench/dblm_json_path_compare.sh`. It creates a fresh isolated database for every format/run and reports independent timings for:

- secondary index definition plus `indexBuild()`;
- `indexCheck()` before mutations;
- `getPath()` across all fixture records;
- `setPath()` updating the indexed `profile.city` field, including READY-index maintenance;
- `delPath()` removing an unindexed nested property;
- synchronous `indexRebuild()`;
- `indexCheck()` after rebuild, with validity, checked-record count, missing entries, and orphan entries asserted;
- `mapGrow()` from the configured map size to twice that size.

The benchmark also reports `storageStats()` snapshots after fixture insertion, index build, rebuild, and map growth: `mapSize`, `usedBytes`, `dataFileBytes`, and `freeMapBytes`.

Fixture writes and measured path mutations use ordinary individual `dblm.set()` / `setPath()` / `delPath()` autocommit calls. No `noSync` option is enabled and no measured writes are grouped in an explicit transaction. Each run uses a separate working directory and LMDB environment. Format execution order alternates by round.

### Index-cache comparison

The existing `test/bench/dblm_index_cache_compare.sh` provides the clean `indexCache: 0` versus `indexCache: 1` comparison. Stage1031 uses this existing benchmark rather than duplicating its workload in the JSON Path script. Run it with `FLAT_DBLM_INDEX_CACHE_ROUNDS=3` so it uses the same three measured rounds; warmups are separately configurable and excluded from the statistics. It asserts the expected READY/updated counts and index integrity.

## Configuration

JSON format / path benchmark:

- `FLAT_DBLM_JSON_PATH_ROWS` (default 2000)
- `FLAT_DBLM_JSON_PATH_ROUNDS` (default 3; at least 3)
- `FLAT_DBLM_JSON_PATH_WARMUPS` (default 1; excluded from statistics)
- `FLAT_DBLM_JSON_PATH_MAP_SIZE` (default 268435456 bytes; mapGrow doubles it)
- `FLAT_DBLM_JSON_PATH_HEARTBEAT_SECS` (default 30)

Index-cache comparison uses its existing `FLAT_DBLM_INDEX_CACHE_*` controls. Set `FLAT_DBLM_INDEX_CACHE_ROUNDS=3`; for example, rows/updates/map size can be scaled down for a smoke run.

Both scripts report median and P95 (with three samples, P95 is the maximum sample). There are no timing pass/fail thresholds. Correctness assertions and index-integrity checks are mandatory.

## Local validation

- Native build: `make -j2 CC=clang jwt=0 bin/flc bin/flvm` — passed.
- Math plugin: `make -j2 CC=clang jwt=0 bin/libflat_math.so` — passed.
- List plugin for the cache benchmark: `make -j2 CC=clang jwt=0 bin/libflat_list.so` — passed.
- Shell syntax: `sh -n test/bench/dblm_json_path_compare.sh` — passed.
- JSON Path smoke: 100 rows, 3 measured rounds, 0 warmups, 64 MiB initial map — both formats completed; all path assertions, index rebuild/check assertions, and 2x map-growth checks passed.
- Index-cache smoke: 100 rows, 10 updates, 3 measured rounds, 0 warmups, 64 MiB map — both cache modes completed; READY/updated counts and index integrity passed.

JSON Path smoke medians (100 rows; informational only, too small for performance conclusions):

| Operation | format 0 median (µs) | format 1 median (µs) |
|---|---:|---:|
| index build | 1472 | 1773 |
| index check before | 966 | 358 |
| getPath | 1548 | 1335 |
| setPath (indexed field) | 63108 | 55366 |
| delPath (unindexed field) | 45511 | 51456 |
| index rebuild | 2149 | 2368 |
| index check after rebuild | 552 | 323 |
| mapGrow (64 MiB to 128 MiB) | 80 | 50 |

Index-cache smoke medians (100 rows, 10 updates; informational only):

| Mode | Median (µs) | P95 (µs) |
|---|---:|---:|
| `indexCache: 0` | 6764 | 7228 |
| `indexCache: 1` | 5057 | 14167 |

These smoke numbers are not performance claims; repeat at the intended row count on the target device before drawing conclusions. The very small sample also makes P95 sensitive to a single outlier.

## Scope boundaries

- No runtime optimization or semantic changes.
- No changes to LMDB map-growth policy, durability, `noSync`, or transaction grouping.
- No benchmark diagnostics/instrumentation mixed into clean timing numbers.
- These scripts measure Native. WASM performance remains a separate follow-up because the current validation environment does not provide an Emscripten build.
