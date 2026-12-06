# Archive 672 — `exs_sync` parallel processing example

## Goal

Start the previously agreed `exs_sync` example suite with
`001_parallel_processing.fl`. This is a user-facing CLI example, not a new
synchronization primitive or a runtime implementation change.

## Implementation

- Added `examples/advanced/sync/parallel_processing.fl`.
- Four child tasks each process five work items and yield between items.
- A runtime-owned `sync.at*` Atomic counter aggregates completed work across
  task VMs.
- `sync.wg*` registers the four task IDs, seals registration, and joins all
  workers before the main task reads the count.
- Added the independent CLI regression at
  `test/cases/exs_sync/001_parallel_processing/`.
- Added the matching FLEditor copy and manifest/catalog entry at
  `docs/fleditor_site/examples/advanced/sync/parallel_processing.fl`.
- Added the advanced Sync examples README and linked the runnable example
  from `doc_src/natives/sync.md`.

## Expected behavior

```text
workers=
4
processed=
20
```

The same source is expected to behave identically in cooperative execution and
with a four-thread native worker pool.

## Validation

- `bin/flc -o /tmp/exs_sync_001.fb examples/advanced/sync/parallel_processing.fl` — PASS
- `bin/flatl crun -r examples/advanced/sync/parallel_processing.fl` — PASS
- `bin/flatl crun -r -t 4 examples/advanced/sync/parallel_processing.fl` — PASS
- `bin/run_tests exs_sync -v -e` — PASS (1/1)
- `make fleditor-examples-smoke` — PASS (61 files)
- `make docs` — PASS (85 sections)
- Example, test and FLEditor source copies are byte-identical.

No runtime implementation changes were required.
