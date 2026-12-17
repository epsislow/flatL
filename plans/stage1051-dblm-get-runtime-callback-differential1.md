# Stage1051 – DBLM GET Runtime Callback Differential Benchmarks

## Goal

Extend Stage1050's callback microbenchmarks with runtime-integrated differential measurements. Every new C benchmark calls the real `flat_dblm_get_view()` implementation against a temporary LMDB environment configured for `jsonFormat=1`.

## New benchmark variants

- `dblm_get_runtime_noop_bench.c`: minimal callback body.
- `dblm_get_runtime_init_bench.c`: production-like argument guards, local initialization, and capacity calculation.
- `dblm_get_runtime_view_bench.c`: fast FLJ1 open, root acquisition, and close.
- `dblm_get_runtime_decode_bench.c`: open/root plus FLJ1 view decode into FlatValue pools, followed by value release.
- `dblm_get_runtime_full_bench.c`: production-like open/root, direct FLJ1-to-JSON serialization, strlen, and result installation/release.

Each executable creates a temporary DBLM environment, writes one FLJ1 value, performs one warmup round and three measured rounds, and closes/removes the environment. The default is 2,000 runtime calls per measured round because each call includes the real runtime resolve/transaction/LMDB path.

## Make targets

Individual targets:

- `bench-dblm-get-runtime-noop`
- `bench-dblm-get-runtime-init`
- `bench-dblm-get-runtime-view`
- `bench-dblm-get-runtime-decode`
- `bench-dblm-get-runtime-full`

Suite targets:

- `bench-dblm-get-callback-runtime-suite`: all five runtime-integrated variants.
- `bench-dblm-get-callback-suite-all`: Stage1050 standalone suite plus all runtime-integrated variants.

Override iteration count with `GET_RUNTIME_BENCH_ITERATIONS`.

## Interpretation

These are end-to-end `flat_dblm_get_view()` timings, not isolated callback-only timings. They include runtime resolution, read transaction creation/abort, LMDB lookup, callback dispatch, and callback body. Compare variants against the NOOP baseline to estimate the incremental cost of each callback strategy under the same runtime path. Do not equate these end-to-end values with `callback_ns` from `FLAT_DBLM_GET_PROFILE`.

The FULL variant mirrors the production callback's successful serialization/result-install sequence for the benchmark fixture; it is a diagnostic reproduction, not a call to the file-local production callback itself.

## Scope

No production runtime or DBLM behavior changes. No durability, transaction, API, or JSON format changes.
