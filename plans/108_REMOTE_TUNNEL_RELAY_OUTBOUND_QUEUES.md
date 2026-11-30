# 108 — Remote Tunnel Relay Outbound Queues and Backpressure

## Goal

Prevent a slow WebSocket peer from blocking the serialized relay event loop.
Outbound FLT1 messages and WebSocket control replies must be queued and flushed
incrementally using nonblocking socket writes.

## Implementation

- [x] Add per-peer FIFO queues with owned encoded WebSocket frames and partial-write offsets.
- [x] Add configurable per-peer byte/frame limits and an aggregate relay byte limit.
- [x] Return `-2` from `flat_tunnel_ws_relay_send()` when queue capacity is exhausted; retain the authenticated peer so the host can retry.
- [x] Use the existing nonblocking raw-send primitive; never switch a peer descriptor to blocking mode.
- [x] Bound bytes and completed frames flushed per peer per `poll()` for fairness.
- [x] Route WebSocket PONG and CLOSE replies through the same bounded queue.
- [x] Echo CLOSE and release the peer only after queued close bytes drain.
- [x] Expose aggregate queued bytes/frames and backpressure event counters.
- [x] Release queued allocations and counters on peer close, failure, stop and destroy.
- [x] Test aggregate and per-peer saturation, retry after drain and queue accounting.

## Defaults

| Setting | Default | Maximum |
|---|---:|---:|
| Per-peer queued bytes | 2 MiB | 1 GiB |
| Per-peer queued frames | 128 | 65,536 |
| Aggregate queued bytes | 16 MiB | 1 GiB |
| Flush budget per peer per poll | 256 KiB | fixed |
| Completed frames per peer per poll | 16 | fixed |

## Semantics

`flat_tunnel_ws_relay_send()` returns 0 when accepted into the queue, -2 when
queue capacity is exhausted, and -1 for other failures. Queue-full does not
close the peer for host-originated sends. A control response that cannot be
queued during an inbound protocol exchange causes that exchange to fail closed,
since the protocol response cannot be delivered. The host must continue calling
`flat_tunnel_ws_relay_poll()` to flush queued bytes and may retry after observing
capacity become available.

## Validation

`flvm#156` covers aggregate and per-peer backpressure, retained peer state,
retry after drain and queue counter cleanup. Run `make test-tunnel-ws-relay`
and `bin/run_tests 'flvm[141-156]' -v -e`.

## Next

Destination authorization and TCP connect/listen forwarding, followed by UDP
forwarding and WINDOW_UPDATE credit accounting. The Local Simulator remains
independent and offline.
