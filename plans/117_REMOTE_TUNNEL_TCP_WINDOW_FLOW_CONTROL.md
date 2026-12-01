# Plan 117 — Remote Tunnel TCP WINDOW_UPDATE flow control

## Scope

Enforce the existing FLT1 `WINDOW_UPDATE` byte-credit schema on each established
TCP channel. Keep local bounded queues and inbound pause/retry as independent
safety mechanisms.

## Delivered

- Added `FlatTunnelTcpForwardConfig.window_bytes`; zero preserves legacy
  unlimited-credit behavior, while a nonzero value enables bounded per-channel
  flow control and cannot exceed the per-channel queue capacity.
- Destination-to-peer reads are limited by peer-granted credit, including bytes
  already staged in the outbound queue. Credit is consumed only after the
  outbound callback accepts the bytes, so callback backpressure retains both
  bytes and credit.
- Incoming peer-to-destination `TCP_DATA` consumes local receive credit.
  Exceeding granted credit is a protocol/state error; ordinary local queue
  saturation within credit remains retryable backpressure.
- The bridge sends initial receive credit after successful `TCP_OPENED`, and
  replenishes it only after bytes have been written to the destination socket.
- Incoming channel-scoped `WINDOW_UPDATE` grants outbound credit. Zero,
  unknown-channel and over-window grants are rejected. Session aggregate credit
  and UDP flow control are deliberately not implemented here.
- The forwarder requires a `send_window_update` callback when flow control is
  enabled. Control delivery must be synchronously queued by the host.

## Validation

- `flvm#161`: loopback TCP forwarder, bounded windows, credit exhaustion,
  overflow rejection, receive-window replenishment and callback backpressure.
- `flvm#162`: bridge emits initial receive credit and accepts peer credit for
  destination-to-peer traffic.
- `bin/run_tests 'flvm[141-162]' -v -e`

## Boundaries

- Existing FLT1 `WINDOW_UPDATE` payload remains unchanged (`credit:u32`).
- Credit is channel-scoped; `channel_id=0` session aggregate accounting is not
  enabled in this implementation.
- UDP datagram flow control, TCP listener/accept forwarding and FLEditor remote
  tunnel controls remain separate work.
