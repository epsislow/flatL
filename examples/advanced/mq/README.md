# Advanced MQ examples

## Worker pool

`worker_pool.fl` demonstrates three competing FlatL tasks consuming independent
messages from one bounded MQ queue. Each worker reads the standard delivery
OBJECT (`messageId`, `payload`), inspects the payload and ACKs its own delivery.
The main task waits for all workers and closes the queue; successful close
confirms that no retained messages or waiters remain.

## Publisher and subscribers

`publisher_subscribers.fl` demonstrates broadcast using three independent
bounded queues. FlatL MQ queues are point-to-point: multiple consumers of one
queue compete for messages, they do not each receive a copy. Therefore the
publisher explicitly sends a deep-copied event to each subscriber's queue.
Every subscriber receives and ACKs both events before the queues are closed.

## ACK / NACK recovery

`ack_nack_requeue.fl` demonstrates explicit delivery settlement. The first
worker receives the job, hands its message ID to the next worker and calls
`mq.nack(queue, messageId, true)`. A different worker then receives the
requeued delivery, verifies the same ID and payload, and ACKs it. Explicit
NACK requeue returns the delivery to the READY head; it does not apply the
automatic retry delay/backoff policy.

## Running natively

Cooperative runtime:

```sh
bin/flatl crun -r worker_pool.fl
bin/flatl crun -r publisher_subscribers.fl
bin/flatl crun -r ack_nack_requeue.fl
```

Native worker threads:

```sh
bin/flatl crun -r -t 3 worker_pool.fl
bin/flatl crun -r -t 3 publisher_subscribers.fl
bin/flatl crun -r -t 2 ack_nack_requeue.fl
```

The automated regressions are independent copies under `test/cases/exs_mq/`
and run through the public `flatl run -r -t N` CLI, not a custom C launcher.
FLEditor copies run with its cooperative WASM scheduler; they do not start OS
worker threads.

## HTTP to MQ bridge

The companion `../mq_http/http_to_mq.fl` example fetches a JSON OBJECT over HTTP, extracts its `correlationId`, `jobId` and `value`, then publishes the same OBJECT into MQ. A Task worker validates those fields against the request-side correlation context and ACKs the delivery. The deterministic regression uses a local HTTP fixture and the public native CLI. The FLEditor copy uses a CORS-enabled demo endpoint and cooperative scheduling.

The native example uses a deterministic loopback fixture whose ephemeral port is supplied by the integration runner. Run it with:

```sh
bin/run_tests exs_http -v -e
```
