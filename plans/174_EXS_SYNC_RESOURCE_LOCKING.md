# 174 — EXS Sync Resource Locking

## Goal

Add the second planned practical example in the `exs_sync` suite. Demonstrate
atomic acquisition of overlapping product resource sets with `sync.rlLock()`
and distinguish logical resource ownership from Channel's shared-value
transaction protection.

## Example

`examples/advanced/sync/resource_locking.fl` starts two workers:

- worker A reserves `product:[101, 102]` and decrements products 101 and 102
  by 3;
- worker B reserves `product:[102, 103]` and decrements products 102 and 103
  by 5.

The shared product 102 forces the resource-lock requests to serialize. Each
worker uses a Channel transaction for the read/modify/write of shared stock.
The expected final values are 97, 92 and 95 respectively.

## Files

- `examples/advanced/sync/resource_locking.fl`
- `test/cases/exs_sync/002_resource_locking/`
- `docs/fleditor_site/examples/advanced/sync/resource_locking.fl`
- FLEditor examples manifest and README
- `examples/advanced/sync/README.md`
- `doc_src/natives/sync.md`

## Validation

- `bin/flc` compile — PASS
- Cooperative `bin/flatl crun -r` — PASS
- Native worker pool `bin/flatl crun -r -t 4` — PASS
- Native worker pool repeated 20 times — PASS (20/20)
- `bin/run_tests exs_sync -v -e` — PASS (2/2)
- `make -j2` — PASS
- `make fleditor-examples-smoke` — PASS (61 files)
- `make docs` — PASS (85 sections)

No runtime changes were needed.
