# Stage980 — DBLM Independent Scale Benchmark Phases

## Goal

Allow the user to run individual DBLM scale-benchmark operations without
running the full `perf` category or the combined insert/index/update/query
scenario. Preserve the existing combined cases and their behavior.

## Changes

- Extend `test/bench/dblm_scale.sh` with `FLAT_DBLM_SCALE_PHASE` modes:
  - `insert`: transaction-batched insert only (existing unindexed insert path).
  - `index-build`: populate fixture first, then time secondary-index build.
  - `indexed-update`: populate fixture and build the JSON index before timing
    updates against the READY index; verify the updated count afterward.
  - `indexed-query`: populate fixture and build the index before timing indexed
    count and page find; verify results.
  - `all`: retain the pre-existing combined benchmark behavior.
- Register independent `perf` cases #41–44 for those phases.
- Keep fixture insertion/index setup outside the timed operation where the
  phase is intended to isolate index build, indexed update, or indexed query.
- Document individual selectors and scale overrides in `test/bench/README.md`.

## Validation

Validation completed:

- `sh -n test/bench/dblm_scale.sh` — PASS.
- Native cases #41–44 — PASS 4/4 at 2,000 rows (1,000 indexed updates).
- Case #44 confirmed `linear_index_plan` for its 1% indexed query workload.
- Native `flvm`, `flc`, `run_tests`, `libflat_math.so`, and `libflat_list.so`
  built successfully.
- A broader `make -j4` build reached the 5-minute execution limit while
  compiling unrelated optional dependencies; no full build is claimed.
- Emscripten is unavailable in this environment; no WASM validation is claimed.

## Compatibility

No DBLM API, persistent format, planner behavior, or existing case ID changes.
Existing cases #37–40 and the Stage979 case #202 remain intact. Each phase
invocation creates its own temporary working directory/database.
