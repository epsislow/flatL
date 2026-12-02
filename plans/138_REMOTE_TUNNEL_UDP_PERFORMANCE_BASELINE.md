# 138 — Remote Tunnel UDP native adapter performance baseline

## Goal

Establish an informational, repeatable baseline for the steady-state outbound
`FlatTunnelRuntimeUdpClient` adapter path before attempting optimizations.

## Scope

- Native in-process adapter only; deterministic transport callback counts accepted
  FLT1 UDP datagram messages without a real WebSocket, relay, DNS lookup or OS
  network transfer.
- Socket fan-out: 1, 2, 4 and 8 concurrent virtual UDP sockets.
- Payload sizes: 16, 256 and 1200 bytes.
- 1,000 datagrams per socket and three rounds per point.
- Channel setup and initial bind are excluded from the timed region.
- Reports average elapsed milliseconds, datagrams/second and MiB/second.
- Informational only: no machine-dependent pass/fail performance threshold.

## Test integration

- `test/cases/perf/032_udp_tunnel_client/` contains the native benchmark and
  `case.toml` in the existing `perf` category.
- `test/bench/udp_tunnel_perf.sh` builds through the Makefile and runs the
  benchmark binary using the existing `bin/run_tests` infrastructure.
- `test/bench/README.md` documents the measurement boundary and invocation.

## Limitations and follow-up

This does not measure WebSocket serialization, FLEditor's JavaScript bridge,
relay scheduling, network latency, inbound event dispatch, p50/p95/p99 latency,
or long-running soak behavior. Those require separate E2E and latency-focused
benchmarks. Do not compare results across different machines/build flags as if
they were controlled measurements.

## Validation

- `make test-tunnel-runtime-udp-perf TEST_BIN=/tmp/udp_tunnel_perf`
- `bin/run_tests perf[32] --categ=perf -v -e`
