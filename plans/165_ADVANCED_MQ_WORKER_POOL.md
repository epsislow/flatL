# Plan 165 — Advanced MQ Worker Pool

## Goal

Start the advanced examples collection with a genuinely runnable native FlatL
MQ worker-pool example. Use the public runtime-enabled CLI for functional
regression tests; do not compile a per-example C launcher.

## Delivered

- `examples/advanced/mq/worker_pool.fl`: three competing tasks consume one
  message each from a bounded MQ queue, inspect the existing OBJECT payload and
  ACK the owned delivery.
- `test/cases/exs_mq/001_worker_pool/`: independent copy and case metadata.
  The test compiles with `flc`, then executes bytecode using
  `flatl run -r -t 3`; expected output checks worker completion and successful
  queue close.
- `docs/fleditor_site/examples/advanced/mq/worker_pool.fl`: independent
  FLEditor copy, registered in its manifest and README.
- `examples/advanced/mq/README.md`: native run instructions for cooperative
  and three-thread modes.

## Semantics exercised

- Competing consumers share one queue; this is work distribution, not
  pub/sub broadcast.
- Each worker receives the standard `{ messageId, payload }` OBJECT and ACKs
  only its own IN_FLIGHT delivery.
- Main waits for all workers. Queue close succeeds only after messages are
  settled and task-held queue references are gone.

## Validation

- Native compile and run with `flatl crun -r -t 3`: PASS.
- `bin/run_tests exs_mq -v -e`: PASS.
- `make -j2` and `make docs`: recorded separately in archive status.
- No C launcher was added for this functional test.

## Follow-up

Add independent cases for ACK/NACK requeue, send/receive backpressure, and
subscriber fan-out. Add broader worker-thread stress and sanitizer coverage
separately; this initial example is not a substitute for white-box MQ tests.
