# Stage919 — DBLM configurable query candidate budgets

## Goal

Make the existing DBLM indexed-query candidate cardinality and memory budgets configurable at `dblm.open`, while retaining their defaults and correctness-preserving fallback behavior. The 262,144 candidate and 64 MiB limits are not removed.

## Public API

`dblm.open(path, options?)` now accepts:

```flat
 db = dblm.open('inventory.lmdb', {
   mapSize: 268435456,
   queryMaxCandidates: 1048576,
   queryMaxBytes: 134217728
 })
```

- `mapSize`: existing Stage917 behavior; optional LMDB map capacity in bytes.
- `queryMaxCandidates`: optional positive integer, default `262144`, maximum `UINT32_MAX`.
- `queryMaxBytes`: optional positive integer, default `64 * 1024 * 1024`, maximum target `SIZE_MAX`.
- Unknown options and invalid values fail with `dblm.open.options`.
- `dblm.open(path)` remains source-compatible.

The query settings are environment-wide, not per handle. Handles sharing a canonical LMDB path must use the same effective query limits; conflicting values fail with `dblm.open.query_limits_busy`. This avoids ambiguous planner behavior when handles share one LMDB environment.

## Runtime behavior

- The linear planner uses the configured candidate cap for its root cardinality guard and every materialized candidate set.
- The linear planner uses the configured byte budget for live candidate-set allocations.
- Legacy indexed intersection and OR-union use the same candidate cap and byte budget.
- Byte accounting covers candidate descriptors, packed primary-key arenas, sparse membership vectors, heap bitmaps, and temporary sort buffers.
- Exceeding either budget causes a safe primary-scan fallback. No result is truncated or silently omitted.
- Single-index lookups remain streaming and do not materialize the full candidate set; they are not constrained by the candidate cardinality cap.
- The separate `delWhere` collector budget and online rebuild journal budget are unchanged.

## Implementation

- `include/flat_dblm_runtime.h`: open parameters and query-limit accessor.
- `src/lib/mod_dblm.c`: parse options; apply configured limits to linear, legacy intersection, and union candidate collection.
- `src/lib/flat_dblm_runtime.c`: persist effective limits in the process-wide environment registry and enforce shared-handle compatibility.
- `doc_src/natives/dblm.md`: document options, defaults, shared-environment policy, and fallback semantics.
- `test/cases/dblm/104_query_candidate_budget_option/` and `105_query_memory_budget_option/`: verify small configured budgets preserve complete results through fallback.
- `test/cases/dblm/106_query_budget_shared_conflict/` and `107_query_budget_shared_match/`: verify registry compatibility.

## Validation

Run focused tests through `bin/run_tests`; do not run the full project suite by default. Also run the registry concurrency test and documentation generation. Verify Native compilation. WASM validation is required only if the target build is available in the environment.

## Non-goals

- Do not remove the 262,144 / 64 MiB defaults.
- Do not change LMDB `mapSize` policy or automatically grow the map.
- Do not change `delWhere`'s separate collector budget or online rebuild journal behavior.
- Do not introduce spilling or streaming intersection in this stage.

## Final validation results

- `make -j2 flvm` — PASS.
- `make -j2 tools` — PASS (Native plugins built; existing unrelated warnings in `mod_dbsl.c` and bundled LMDB remain).
- C syntax check for `mod_dblm.c`, `flat_dblm_runtime.c`, and the registry concurrency harness — PASS.
- `bin/run_tests 'dblm[104-110]' -v -e -b -c` — PASS 7/7.
- `bin/run_tests 'dblm[94-107]' -v -e -b -c` — PASS 14/14.
- `bin/run_tests 'dblm[84-87,91-93]' -v -e -b -c` — PASS 7/7.
- `bin/run_tests 'dblm[78]' -v -e -b -c` — PASS 1/1.
- `bin/run_tests 'json[46-52]' -v -e -b -c` — PASS 7/7.
- `make docs` — PASS; 89 documentation sections generated.
- `node --check docs/doc_site/js/doc-data.js` — PASS.
- The new Native example compiled and ran; it printed `1` matching record.
- WASM build was not run because `emcc` is unavailable in this environment.

The full project suite was not run.
