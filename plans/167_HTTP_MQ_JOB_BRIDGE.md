# Plan 167 — HTTP to MQ job bridge

## Goal

Demonstrate an end-to-end integration path using only existing FlatL value
and runtime APIs: fetch a JSON job over HTTP, preserve its correlation context
in the existing OBJECT payload, enqueue it in MQ, process it in a Task and ACK
the delivery.

## Design

- HTTP remains a synchronous client request through `http.create`, `http.send`
  and response accessors.
- The JSON response is parsed into an existing FlatL OBJECT; no new public type
  or envelope is introduced.
- The response OBJECT is sent through MQ. MQ supplies its standard delivery
  OBJECT containing `messageId` and `payload`.
- The worker verifies `correlationId`, `jobId` and `value` against the request
  context passed as ordinary Task arguments, then ACKs the delivery.
- The deterministic native regression runs a loopback HTTP fixture and invokes
  `flc` plus the public `flatl run -r -t 2` CLI. It does not use a C launcher.
- The FLEditor example is separate and uses the cooperative WASM scheduler;
  cross-origin endpoints must permit the FLEditor origin through CORS.

## Scope and limitations

This example demonstrates a one-shot HTTP fetch followed by asynchronous MQ
processing. It does not claim that HTTP requests are served by a FlatL server,
that HTTP is non-blocking, or that a synchronous HTTP caller waits on a durable
correlation registry. Timeouts and transport/status failures remain governed
by the existing HTTP API and are not converted into automatic MQ retries.

## Validation

- `node test/http/run_mq_integration.js`
- `bin/run_tests exs_http -v -e`
- `make -j2`
- `make docs`
- FLEditor manifest JSON validation
