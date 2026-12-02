# 139 — Remote Tunnel UDP End-to-End Performance

## Goal

Add an informational end-to-end latency baseline for the real FLEditor UDP
path: FlatL program → WASM runtime → JavaScript bridge → WebSocket → FLT1 relay
→ loopback UDP echo server → return path.

## Measurement

- Runs the existing FlatL UDP echo example through the production WASM module.
- Runs both one-socket and two-socket multiplex scenarios.
- Collects five wall-clock samples per scenario using a monotonic Node.js clock.
- Reports minimum, median and maximum milliseconds for a complete FlatL
  request/reply program execution, including runtime/task setup and cleanup.
- Uses an isolated relay and loopback UDP echo service for each scenario.

## Interpretation and limitations

These are end-to-end smoke-benchmark samples, not a network capacity benchmark.
They include FlatL program execution and task lifecycle overhead, and use a
loopback relay/server. They do not represent WAN latency or maximum UDP
throughput. The native adapter benchmark remains `perf#32`; this case complements
it by measuring the complete WASM/bridge/relay path. No hardware-dependent
pass/fail thresholds are imposed.

## Run

```sh
make rebuild
bin/run_tests perf[33] --categ=perf -v -e
```

The test requires `make flat-tunnel-relay`, `make fleditor-wasm`, and Node.js
with a global WebSocket implementation (Node.js 22+).
