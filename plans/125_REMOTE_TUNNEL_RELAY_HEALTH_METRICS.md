# 125 — Remote Tunnel Relay Health, Metrics & Operations

## Goal

Provide a local operational interface for the standalone POSIX relay without
mixing administration traffic with the public FLT1 WebSocket listener.

## Delivered

- Optional `admin_port`; omitted/zero means disabled.
- Separate HTTP listener bound only to `127.0.0.1`.
- `GET /health`, `GET /ready`, and `GET /metrics`; unknown paths return 404.
- Bounded single-request HTTP handling with fixed request/response buffers and
  short socket timeouts.
- Prometheus exposition of relay statistics already available through
  `FlatTunnelWsRelayStats`.
- Per-tenant active-peer gauges when tenant authentication is enabled.
- Safe tenant-ID character validation before using IDs as metric labels.
- Existing SIGINT/SIGTERM cleanup and SIGUSR1 diagnostic snapshot documented.
- Runtime regression test `flvm#169` exercises the real loopback HTTP listener.

## Deliberate limits

- Admin HTTP is IPv4 loopback-only and unauthenticated; it must not be proxied
  or exposed remotely.
- No fabricated per-tenant TCP/UDP byte counters: the current bridge statistics
  do not provide those dimensions.
- No native TLS termination, remote admin API, keep-alive, or request bodies.
- Shutdown remains the existing immediate orderly relay teardown; a configurable
  drain window is not claimed by this stage.
- Changing `admin_port` requires restart, like other listener settings.

## Validation

- `make -j2 all`
- `bin/run_tests 'flvm[141-155]' -v -e`
- `bin/run_tests 'flvm[157-169]' -v -e`
- `make docs`
- `make fleditor-smoke`
- `make fleditor-examples-smoke`
