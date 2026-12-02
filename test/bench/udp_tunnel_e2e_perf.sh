#!/bin/sh
# End-to-end UDP latency samples through the real FLEditor WASM bridge and FLT1 relay.
set -eu
ROOT="${1:?repo root}"
RUNNER="$ROOT/test/fleditor/remote_tunnel_wasm/udp_e2e_runner.mjs"
printf '%s\n' 'UDP Remote Tunnel E2E benchmark (WASM + JS bridge + WebSocket + relay)'
FLAT_TUNNEL_WASM_UDP_BENCH=1 node "$RUNNER" "$ROOT"
FLAT_TUNNEL_WASM_UDP_MULTIPLEX=1 FLAT_TUNNEL_WASM_UDP_BENCH=1 node "$RUNNER" "$ROOT"
printf '%s\n' 'udp_tunnel_e2e_perf: ok'
