# Plan 120 — Remote Tunnel UDP forwarding

## Goal

Add bounded native UDP forwarding to the authenticated Remote Tunnel relay,
reusing the existing FLT1 UDP operation schema and destination policy.

## Delivered

- Added `FlatTunnelUdpBridge`, composed into the existing TCP bridge attachment.
- Implemented `UDP_BIND` / `UDP_BOUND`, `UDP_DATAGRAM`, and `UDP_CLOSE` using
  the existing FLT1 payloads without changing protocol version or wire schema.
- Added nonblocking IPv4/IPv6 UDP bind and send/receive integration.
- Added global and per-peer socket quotas, maximum datagram size, and per-poll
  receive work limits.
- Preserved datagram boundaries, including valid zero-length datagrams.
- Retained one complete received datagram per socket when relay outbound
  backpressure occurs; retries it before receiving another datagram.
- Returned inbound `sendto` WOULD_BLOCK as gateway backpressure so the original
  complete WebSocket message is retried.
- Applied destination host and numeric-address policy checks before sending.
- Added deny-by-default relay `authorize_udp_bind` callback.
- Added relay statistics for active UDP sockets and retained datagram bytes.
- Added `flvm#164` real loopback UDP tests and extended `flvm#156` for UDP
  forwarding through an authenticated WebSocket relay.

## Follow-up delivered in archive 511

As a follow-up, Plan 121 adds opt-in asynchronous DNS resolution for UDP destination hostnames and per-channel numeric destination pinning. The numeric-only mode remains the default when `dns_workers=0`.

## Boundaries

- UDP destinations are numeric IPv4/IPv6 only; DNS resolution is not part of
  this stage.
- UDP remains best-effort and does not use TCP `WINDOW_UPDATE` credit or
  retransmission. Successful `sendto` means local OS acceptance only.
- One pending outbound datagram is retained per socket. Memory is bounded by
  `max_sockets * max_datagram_bytes`.
- Oversized/truncated received datagrams are explicitly dropped and reported;
  partial payloads are never forwarded.
- Host deployment must explicitly authorize UDP bind addresses and ports.

## Validation

- `make -j2 all`
- `bin/run_tests 'flvm[141-164]' -v -e`
- `make docs`
- `make fleditor-smoke`
- `make fleditor-examples-smoke`
