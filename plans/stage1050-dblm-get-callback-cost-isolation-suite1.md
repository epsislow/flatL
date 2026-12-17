# Stage1050 – DBLM GET Callback Cost Isolation Suite

## Goal

Add a compact diagnostic suite to measure the callback indirect-call baseline,
the callback validation/initialization prefix, and the FLJ1 view-open/root/close
prefix in separate executables. The suite uses three measured rounds after one
warm-up and defaults to 200,000 iterations per round.

## Benchmarks

- `bench-dblm-get-callback-minimal`: no-op-sized callback with state/input guards
  and a volatile sink, called through a volatile indirect function pointer.
- `bench-dblm-get-callback-init`: mirrors the production callback's initial
  state/input checks, overflow guard, local structure initialization, and
  capacity calculation.
- `bench-dblm-get-callback-view`: performs the same prefix plus
  `flat_json_binary_open_fast`, `flat_json_binary_root`, and close.
- `bench-dblm-get-callback-suite`: builds and runs all three in sequence.

The existing Stage1049 `bench-dblm-get-callback-prefix` target is preserved.
The existing Stage1048 `bench-dblm-bjson-view-open` target is also preserved.

## Interpretation and limitations

These are diagnostic callback-shaped microbenchmarks, not measurements of the
static production callback itself. They deliberately do not call LMDB, the
production serializer, malloc, strlen, pool allocation, or result installation.
Those paths were already investigated and are not duplicated here. The
minimal/init/view results are useful for estimating the call-boundary and
prefix costs, but must not be subtracted from the production callback timing as
if they were exact additive components.

A true full-callback/no-LMDB A/B measurement would require invoking or
refactoring the static production callback, which is intentionally outside
this measurement-only stage. No production runtime behavior or public API is
changed.

## Commands

```sh
make bench-dblm-get-callback-minimal
make bench-dblm-get-callback-init
make bench-dblm-get-callback-view
make bench-dblm-get-callback-suite
```

Optional iteration override:

```sh
make bench-dblm-get-callback-suite GET_ISOLATION_ITERATIONS=200000
```

## Scope

- Benchmark source, shared benchmark fixture, Makefile targets, and this plan only.
- No changes to DBLM runtime behavior, callback implementation, LMDB durability,
  transaction handling, JSON formats, or public APIs.
