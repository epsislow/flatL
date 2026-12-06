# 175 — EXS Sync Parallel Pipeline

## Goal

Complete the initial three-example `exs_sync` sequence with a practical
multi-stage pipeline. Demonstrate task-to-task stage handoff, bounded queues,
atomic progress counters and WaitGroup lifecycle coordination.

## Example

`examples/advanced/sync/parallel_pipeline.fl` starts three stage tasks:

1. Prepare: receives four input OBJECT jobs, adds 10 to each value and sends
   the prepared job to the next queue.
2. Transform: doubles each prepared value and forwards the job.
3. Aggregate: adds each transformed value to a shared Channel total and
   increments an atomic completion counter.

The main task publishes jobs 101–104 with values 1–4, registers all three
stage task IDs in a closed WaitGroup, and waits for every stage to finish.
The expected stage counts are 4/4/4 and the final total is 100.

MQ queues are used as bounded stage handoff; `sync.wg*` coordinates stage
completion and `sync.at*` provides independent atomic counters. Channel
protects the multi-step aggregate read/modify/write.

## Files

- `examples/advanced/sync/parallel_pipeline.fl`
- `test/cases/exs_sync/003_parallel_pipeline/`
- `docs/fleditor_site/examples/advanced/sync/parallel_pipeline.fl`
- FLEditor examples manifest and README
- `examples/advanced/sync/README.md`
- `plans/04_IMPLEMENTATION_STATUS.md`

## Validation

- `bin/flc` compile — PASS
- Cooperative `bin/flatl crun -r` — PASS
- Native worker pool `bin/flatl run -r -t 4` — PASS
- `bin/run_tests exs_sync -v -e` — PASS (3/3)

No runtime changes were needed.
