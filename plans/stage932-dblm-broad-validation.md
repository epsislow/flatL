# Stage932 — DBLM broad regression and boundary validation

## Goal

Broaden confidence in DBLM query correctness and lifecycle behavior without changing runtime semantics or adding persistence work. This stage is test- and verification-focused.

## Changes

1. Extend `test/bench/dblm_planner_vs_scan.sh` to run 1%, 10%, 49%, 50%, 51%, and 90% selectivity. The 49/50/51% points bracket the default 2,048-candidate boundary in a 4,096-row workload. Both the indexed and primary-scan paths must independently match the generated expected count through `explainAnalyze().actualCount`, `execution.recordsMatched`, and `dblm.count()`; equality between paths alone is insufficient.
2. Add DBLM case #132 for nested JSON_QUERY wildcard expansion beyond 1,024 values. The test stores a record containing 1,200 scalar values, 600 of which match, then asserts filtered `count` and `find` return one record rather than counting individual nested matches.
3. Give the planner benchmark an explicit 64 MiB LMDB map by default, configurable through `FLAT_DBLM_COMPARE_MAP_SIZE`, so the configurable row-count benchmark does not fail merely because the new-environment LMDB default is 1 MiB.
4. Add `test/fleditor/wasm_dblm_smoke.mjs` and `fleditor-wasm-dblm-smoke`, and include the DBLM-specific test in `fleditor-wasm-test`. The headless test exercises the actual Emscripten module with KV, transactions, indexes, wildcard expansion, find, bulk deletion, storageStats, map growth, clear, and reset.
5. Record broad Native DBLM, JSON_QUERY, planner benchmark, adaptive-intersection, LMDB probe, and repeated concurrency/lifecycle results.

## Scope exclusions

- No LMDB persistence/export to IndexedDB or FLEditor project assets.
- No cross-process resize/adoption.
- No Remote Tunnel work.
- No planner budget changes, map-size default changes, automatic `MDB_MAP_FULL` retries, or other runtime behavior changes.
- Actual `emcc` build, WASM/Node execution, and browser validation are left to the user, who has the Emscripten toolchain available.

## Validation results

- Native build: `make -j2 CC=clang all` — PASS. One pre-existing warning remains in vendored LMDB: unused `excl` parameter at `mdb.c:6583`.
- DBLM suite: 131/131 cases PASS in the final grouped runs `dblm[1-77]` (76/76) and `dblm[78-132]` (55/55). The single unpartitioned invocation stalled after case #77 in this environment; every case passed in the separate ranges.
- JSON suite: 52/52 PASS.
- `perf[36]`: PASS at 1%, 10%, 49%, 50%, 51%, and 90%, with exact expected counts 40, 409, 2007, 2048, 2088, and 3686 for 4,096 rows. An 8,192-row run also passed all six selectivities with exact expected counts 81, 819, 4014, 4096, 4177, and 7372 after configuring a 64 MiB map. The original 8,192-row attempt using the 1 MiB LMDB default failed during index build with `MDB_MAP_FULL`; this was benchmark setup, not a planner correctness failure. An exploratory 16,384-row run reached and passed 50% but exceeded the 300-second execution window before completing all selectivities, so it is not counted as a completed run.
- `perf[34-35]`: PASS.
- `CC=clang sh test/lmdb/run_all_probes.sh native`: PASS across standard and WRITEMAP transaction, recovery, crash, mapping, and locking probes.
- DBLM concurrent first-open case #78 repeated 10 times: 10/10 PASS.
- DBLM lifecycle cases #124–#130 repeated five times each: 35/35 PASS.
- Native C integration tests for mapGrow wait, force, force gate, foreign-thread writer rejection, resize events, and waitResize: PASS.
- `node --check test/fleditor/wasm_dblm_smoke.mjs`: PASS. `make -n fleditor-wasm-dblm-smoke dblm=1 jwt=0 tls=0` confirms that the actual Emscripten source list contains `flat_dblm_runtime.c` / `mod_dblm.c` and that the focused Node smoke is wired to the target. Actual Emscripten build, WASM/Node execution, and browser validation: not run in this environment; intentionally delegated to the user with `emcc`.
