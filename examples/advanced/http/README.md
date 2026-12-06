# Advanced HTTP examples

These examples use the synchronous native HTTP client. The `exs_http` tests
replace the documented loopback placeholder (`http://127.0.0.1:0`) with a
random local port served by a deterministic Node.js fixture. No public network
service is required by the tests.

## Examples

- `001_http_health.fl` — GET a health endpoint, validate transport and 2xx
  status, then verify the exact `200` response.
- `002_http_work_good.fl` — POST a valid JSON work item and verify the `GOOD`
  response and returned job ID.
- `003_http_work_bad.fl` — POST invalid work and verify the expected HTTP 422
  application response. This demonstrates that HTTP 4xx is not a transport
  failure and should not be passed to `http.statusOk`.
- `004_http_concurrent.fl` — run four independent synchronous HTTP requests
  from four FlatL tasks. Each task owns and closes its request handle; atomics
  and a WaitGroup collect and join the outcomes.
- `005_http_stats.fl` — collect response status-class counts for 2xx, 4xx and
  5xx responses. The expected 404 and 503 responses are successful transport
  exchanges, not transport errors.
- `006_http_shutdown.fl` — wait for an HTTP worker to finish, inspect its
  terminal state, then request graceful runtime shutdown.
- `007_http_shutdown_busy.fl` — request graceful DRAIN while a synchronous
  HTTP request is still in flight; the already-started worker completes and
  closes its request handle before the runtime stops.

The earlier HTTP-to-MQ bridge remains `exs_http#8` and is documented in
`examples/advanced/mq_http/http_to_mq.fl`.

Run the focused suite:

```sh
bin/run_tests exs_http -v -e
```

The HTTP module is a synchronous client. These examples do not introduce an
HTTP server/listener API; the local Node fixture is test infrastructure only.
The shutdown examples demonstrate the documented `task.shutdown()` DRAIN
semantics: new work is no longer admitted, while already-started tasks are
allowed to finish. DRAIN is not a forced cancellation of an in-flight native
HTTP call.
