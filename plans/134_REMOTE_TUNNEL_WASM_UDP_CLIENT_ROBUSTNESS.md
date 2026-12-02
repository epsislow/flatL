# Plan 134 — Remote Tunnel WASM UDP client robustness

## Goal

Harden the per-run `FlatTunnelRuntimeUdpClient` adapter between FlatL virtual UDP sockets and the persistent FLEditor FLT1 session. The focus is deterministic handling of successful event publication, outbound relay backpressure, datagram boundaries, runtime event-queue saturation, socket close, and transport loss.

## Finding and fix

`flat_runtime_virtual_udp_remote_receive()` forwards the return value of `flat_runtime_socket_event_publish()`. The event API returns a positive value when an event is successfully published. The tunnel UDP client previously treated only `0` as success and interpreted a positive publication count as a protocol error. The client now accepts every non-negative result as successful delivery while preserving `-2` as the event-queue backpressure signal.

## Regression coverage

Added `flvm#172` and `make test-tunnel-runtime-udp-client`. The test verifies:

- lazy `UDP_BIND` and that outbound datagrams wait for `UDP_BOUND`;
- an outbound datagram remains queued across one transient relay `-2` backpressure response and is retried intact;
- empty and consecutive outbound datagrams retain their message boundaries;
- 257 inbound datagrams are delivered in order when the runtime receive-event queue holds 256, with the final datagram retained and replayed after event consumption;
- socket close sends `UDP_CLOSE` and removes the channel;
- transport loss clears active channels and pending bytes.

## Validation

Passed individually in the host environment:

- `flvm#164` — native UDP bridge forwarding/backpressure/policy/cleanup;
- `flvm#165` — UDP DNS resolver policy and pinning;
- `flvm#171` — runtime TCP client regression guard;
- `flvm#172` — runtime UDP client robustness.

The FLEditor WASM end-to-end UDP test remains the separate Termux validation for the compiled WASM + production WebSocket bridge + real relay + real UDP endpoint path.
