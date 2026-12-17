# Stage1048 – FLJ1 fast-open and root-view isolation

## Goal

Measure the cost of the FLJ1 view setup used by the DBLM GET callback without adding timestamps to the callback and without re-testing previously measured work.

## Scope

- Add a standalone benchmark for `flat_json_binary_open_fast()`, `flat_json_binary_root()`, and the combined open/root/close sequence.
- The benchmark uses a small internally encoded FLJ1 document, performs one warm-up round, then three measured rounds.
- Keep the callback and runtime implementation unchanged from Stage1047.
- Do not benchmark or modify `malloc`, `strlen`, pool allocation, result installation, or the direct JSON serializer.
- Do not change FLJ1 format, DBLM behavior, public APIs, LMDB transactions, durability, or `jsonFormat:0`.

## Benchmark interpretation

`open_fast_avg_ns` measures `flat_json_binary_open_fast()` itself, including its internal document initialization and header/root-envelope checks. `root_avg_ns` measures repeated root-view construction on an already-open document (including the caller's root-value initialization). `open_root_close_avg_ns` measures the combined sequence used by the callback, including its explicit document/root initialization and close/reset.

These are standalone microbenchmark measurements, not callback timings. Compare their scale with the runtime-only `callback_ns` from Stage1047; do not subtract them as an exact accounting identity because the benchmark and callback execute in different contexts.

## Run

```sh
make bench-dblm-bjson-view-open
```

The default is 200,000 iterations per measured round, with three measured rounds. Correctness is reported as PASS only if every open/root operation succeeds.
