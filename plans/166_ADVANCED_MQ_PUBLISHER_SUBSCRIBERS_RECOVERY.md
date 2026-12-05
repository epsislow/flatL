# Archive 665 — Advanced MQ publisher/subscribers and ACK/NACK recovery

## Scope

Add two practical MQ examples, independent CLI regression cases, FLEditor
examples, documentation and implementation-status tracking.

## Publisher / subscribers

MQ queues remain point-to-point. A shared queue with three consumers is a
competing-consumer worker pool, not pub/sub. The publisher therefore owns one
bounded queue per subscriber and publishes an independent payload copy to each
queue. Each subscriber receives and ACKs both events. The main task waits for
all subscribers and closes all three queues.

## ACK / NACK recovery

The first worker receives a job, passes its original message ID to a second
worker through a small handoff queue, and NACKs with `requeue=true`. The second
worker receives the returned delivery and verifies the message ID, job and
status before ACK. This checks both delivery identity and payload preservation
across explicit requeue.

## Validation

The examples have independent copies in `test/cases/exs_mq/002_publisher_subscribers/`
and `003_ack_nack_requeue/`, run using `flatl run -r -t N`. FLEditor copies are
registered in the browser examples manifest and use the cooperative runtime.
The focused `exs_mq` suite, direct native examples, build and docs generation
are recorded in the archive completion report.
