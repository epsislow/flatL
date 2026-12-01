# 113 — Remote Tunnel bounded bidirectional TCP forwarder

## Scope

Implement a native-only bounded stream-forwarding primitive for established TCP_OPEN channels. Keep it separate from WebSocket relay wiring so its queueing, partial-write and half-close behavior can be validated independently.

## Contract

- Own the socket descriptor after successful attach.
- Identify channels by `(peer_id, channel_id)`; reject duplicates.
- Bound each directional queue, aggregate buffered bytes, channel count and per-poll I/O budget.
- Preserve bytes across partial socket writes and peer-transport backpressure.
- Propagate peer `TCP_SHUTDOWN_WRITE` after queued peer data drains.
- Propagate destination EOF as peer `TCP_SHUTDOWN_WRITE` after queued destination data is accepted by the peer transport.
- Close normally only after both half-closes and queues drain; explicit close/disconnect performs immediate cleanup.

## Non-goals

This milestone does not integrate callbacks into `FlatTunnelWsRelay`, implement WINDOW_UPDATE/credit-based flow control, UDP forwarding, listener/accept channels or a relay executable. Callback success means synchronous copy into the host's own bounded outbound queue.

## Validation

`flvm#161` uses a real loopback socket pair to verify peer-to-destination bytes, destination-to-peer bytes, one simulated callback backpressure event, both half-close directions, queue accounting and final socket cleanup.
