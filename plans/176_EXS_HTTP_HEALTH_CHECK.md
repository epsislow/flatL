# Plan 176 — `exs_http/001_http_health`

## Goal

Implement the first example in the agreed `exs_http` sequence using the
existing synchronous native HTTP client API.

## Design

- Use `http.create('GET', url)`, `http.timeout`, `http.header`, and `http.send`.
- Call `http.transportOk` to distinguish transport failure from HTTP status.
- Call `http.statusOk` to require a 2xx response, then explicitly require 200.
- Close the request resource on the successful path and on the assertion path.
- Keep the demo URL editable; the native regression replaces it with an
  ephemeral loopback fixture.
- Execute the compiled source through `flatl run -r -t 2`, not a custom C host.
- Add the matching FLEditor example and manifest entry.

## Scope and compatibility note

This is an HTTP client health probe. The current native `http` module is a
client API; it does not expose an HTTP server listener or route-registration
API. This example does not add or claim such an API. The loopback server exists
only inside the deterministic Node test fixture.

The seven-example roadmap remains exactly:

1. `001_http_health.fl`
2. `002_http_work_good.fl`
3. `003_http_work_bad.fl`
4. `004_http_concurrent.fl`
5. `005_http_stats.fl`
6. `006_http_shutdown.fl`
7. `007_http_shutdown_busy.fl`

The earlier HTTP→MQ bridge regression remains as the additional suite case
`exs_http#8` (`008_http_to_mq`) and does not change this sequence.

## Validation

- `bin/run_tests 'exs_http[1]' -v -e`
- `bin/run_tests exs_http -v -e`
- `make -j2`
- `make fleditor-examples-smoke`
- `make docs`
