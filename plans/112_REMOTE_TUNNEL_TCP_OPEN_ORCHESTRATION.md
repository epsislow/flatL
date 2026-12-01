# Plan 112 — Remote Tunnel TCP_OPEN orchestration

**Status:** implemented in archive 501; forwarding remains separate.

## Goal

Connect the authenticated relay TCP_OPEN callback to bounded asynchronous DNS
and the pinned nonblocking TCP connector, preserving one channel lifecycle and
one end-to-end deadline.

## Delivered

- `FlatTunnelTcpOpenManager` owns a bounded `(peer_id, channel_id)` registry.
- Host/port policy is checked before resolver submission.
- Resolver completion is consumed on the caller/event-loop thread.
- The pinned connector receives only checked numeric resolver results and
  receives the remaining time from the original DNS+connect deadline.
- Duplicate channel opens are rejected while pending or established.
- `TCP_CLOSE`, peer disconnect and manager destruction cancel pending DNS,
  destroy pending connectors and notify the host about established channel
  teardown.
- Successful socket ownership transfers to the host callback, while the
  manager retains channel identity until explicit close.
- Added `flvm#160` for localhost resolution, real loopback connect, callback
  delivery, duplicate rejection, socket transfer, close cleanup and late DNS
  completion suppression.

## Host wiring contract

The native relay host must call `submit` from its authenticated TCP_OPEN message
callback, call `close_channel` on TCP_CLOSE, and call `peer_closed` before peer
state is destroyed. Its `on_result` callback queues TCP_OPENED through the relay
and retains a successful descriptor. Its `on_channel_close` callback closes
that retained descriptor. All calls are serialized on the relay owner thread.

## Next

Implement bounded bidirectional forwarding between FLT1 TCP_DATA and the
connected destination socket, including partial writes, read readiness,
per-channel and aggregate byte quotas, TCP_CLOSE/half-close semantics and
cleanup on either side closing. Keep UDP forwarding and WINDOW_UPDATE as
separate follow-up work. Do not mix the local FLEditor virtual network with the
optional native Remote Tunnel path.
