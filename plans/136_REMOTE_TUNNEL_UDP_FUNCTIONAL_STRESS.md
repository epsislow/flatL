# Plan 136 — Remote Tunnel UDP functional stress coverage

## Goal

Exercise the existing Remote Tunnel UDP client under deterministic concurrent
load without turning correctness tests into performance benchmarks. Throughput,
latency percentiles, CPU and memory measurements remain the responsibility of
a separate `perf` benchmark stage.

## Native functional stress test

Added `flvm#174` and `make test-tunnel-runtime-udp-stress`. The test creates
eight virtual UDP sockets concurrently, confirms each receives a distinct FLT1
channel, and exchanges 512 four-byte datagrams per direction across the eight
channels. Payloads encode socket identity and sequence number with a checksum.
The inbound burst is interleaved across channels; each socket's receive queue is
then drained and checked for exact ordering, payload integrity and isolation.

The test finally closes alternating sockets while the others remain active,
sends more traffic through the surviving sockets, and closes the remaining
channels. It uses a deterministic transport callback and no wall-clock timing,
network dependency or performance threshold.

## Validation

- `make -s test-tunnel-runtime-udp-stress TEST_BIN=/tmp/udp_stress_174` — PASS;
- `bin/run_tests 'flvm[174]' -v -e` — PASS;
- `bin/run_tests 'flvm[174]' -q` repeated 10 times — 10/10 PASS.

## Deliberately deferred

- UDP throughput/latency/CPU/memory benchmarks in the `perf` category;
- transport reconnection while multiple UDP channels are active;
- long-running soak tests and external relay/network stress.

These require separate benchmark methodology and explicit reconnect semantics;
they are not inferred from this deterministic native test.
