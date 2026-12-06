# Plan 177 — `exs_http` workflows, concurrency and statistics

## Goal

Extend the agreed advanced HTTP example sequence with examples 002–005 in one
cohesive implementation stage, preserving the existing health-check example
and the separate HTTP-to-MQ bridge regression (`exs_http#8`).

## Examples

- `002_http_work_good.fl`: POST a valid JSON work item and verify the GOOD
  application response and returned job identifier.
- `003_http_work_bad.fl`: POST invalid data and verify HTTP 422 plus the BAD
  application response. Demonstrate that HTTP 4xx is not a transport failure.
- `004_http_concurrent.fl`: issue four independent requests from four FlatL
  tasks. Each task owns and closes its request handle; atomics aggregate the
  successes and a WaitGroup joins the tasks.
- `005_http_stats.fl`: collect 2xx, 4xx and 5xx response counts from four
  deterministic requests. HTTP 404 and 503 remain successful transport
  exchanges.

## Test architecture

`test/http/run_workflows.js` starts a temporary Node HTTP server on a dynamic
loopback port, substitutes that port into a temporary copy of the selected
example, compiles it with `bin/flc`, and executes the bytecode through
`bin/flatl run -r`. Four `exs_http` cases invoke the runner with distinct
workflow modes. No public network service is needed.

## Constraints

- Use only the documented synchronous native HTTP client API.
- Do not add or imply an `http.listen()` server API.
- Keep HTTP request handles local to their owning task and close them.
- Distinguish transport success from HTTP status success; 4xx/5xx are valid
  HTTP responses and are not transport failures.
- Do not modify the runtime for these examples.

## Validation

Compile all four `.fl` files, execute all four deterministic workflow runners,
run the complete focused `exs_http` suite, run the FLEditor examples smoke test,
and build documentation. Avoid the full repository test suite.
