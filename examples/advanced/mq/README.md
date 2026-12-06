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

## Request / reply correlation

`request_reply_correlation.fl` demonstrates two concurrent callers sharing one
request queue and two competing workers. Each request OBJECT carries a
`correlationId`, `jobId`, `value` and the caller's dedicated `replyQueue` ID. A
worker claims the request envelope, reads the reply queue ID, ACKs the request,
and publishes the original OBJECT to that caller's reply queue. Each caller
validates its own correlation ID and job data before ACKing the reply. The
separate reply queues prevent one caller from consuming another caller's
response; the correlation ID remains part of the application-level contract
and makes the routing verifiable. No new FlatL value types are introduced.

The caller now uses `mq.receiveUntil(replyQueue, timeoutMs)` so a missing
reply cannot park the caller indefinitely. The operation returns the standard
`{ messageId, payload }` envelope when a reply arrives, or `null` when the
monotonic deadline expires. The request/reply timeout companion demonstrates
both successful correlated replies and a caller whose request has no responder.

## Running natively

Cooperative runtime:

```sh
bin/flatl crun -r worker_pool.fl
bin/flatl crun -r publisher_subscribers.fl
bin/flatl crun -r ack_nack_requeue.fl
bin/flatl crun -r request_reply_correlation.fl
bin/flatl crun -r ../../mq_request_reply_timeout.fl
```

Native worker threads:

```sh
bin/flatl crun -r -t 3 worker_pool.fl
bin/flatl crun -r -t 3 publisher_subscribers.fl
bin/flatl crun -r -t 2 ack_nack_requeue.fl
bin/flatl crun -r -t 2 request_reply_correlation.fl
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
