# Plan 118 — Remote Tunnel session-aggregate TCP flow control

## Scope

Add a second, peer-session-wide byte-credit limit on top of Plan 117's
per-channel TCP `WINDOW_UPDATE` windows. A peer can open multiple channels,
but their combined in-flight and queued destination-to-peer data must not
exceed the session credit, and peer-to-destination input must share one
session receive budget.

## Delivered

- Added `FlatTunnelTcpForwardConfig.session_window_bytes` (zero disables the
  aggregate layer; nonzero is bounded to 256 MiB and requires per-channel
  `window_bytes`).
- Track one aggregate credit ledger per active peer session, shared by all its
  TCP channels. Session state is allocated on the first channel and released
  after the last channel closes or the peer disconnects.
- `WINDOW_UPDATE` with `channel_id=0` grants session credit; nonzero channel IDs
  continue to grant channel credit. Both must be available before a destination
  read can stage bytes, and both are consumed only after the peer queue accepts
  the data.
- Route authenticated `WINDOW_UPDATE` frames through the attached WebSocket relay TCP bridge, including the session-scoped zero channel ID.
- Advertise the session receive window once per peer after the first successful
  `TCP_OPENED`, then advertise each channel's receive window as before.
- Peer-to-destination `TCP_DATA` consumes both channel and session receive
  credit. Successful destination writes replenish both ledgers. Pending input
  discarded during a channel close is returned to the session window when
  other channels for that peer remain active.
- Session and channel queue accounting remain independent of the WebSocket
  outbound reservation and inbound pause/retry safeguards.

## Validation

- `flvm#161`: forwarder validates both channel and session credit grants,
  rejects over-window grants and exercises loopback forwarding with aggregate
  credit enabled.
- `flvm#162`: bridge sends initial channel and session credit and routes
  channel-scoped and session-scoped `WINDOW_UPDATE` messages.
- Focused networking tests: `bin/run_tests 'flvm[141-162]' -v -e`.

## Protocol semantics

The existing FLT1 `WINDOW_UPDATE` payload remains unchanged (`credit:u32`).
`channel_id=0` denotes the peer session aggregate window; nonzero IDs denote
individual TCP channels. The same semantics apply in both directions. Zero
credit, unknown peer/channel, and grants that exceed the configured remaining
window are rejected.

## Boundaries

This plan adds session aggregate TCP flow control only. UDP datagram flow
control, TCP listener/accept channels, a standalone relay configuration/CLI,
and FLEditor Remote Tunnel Connect/Disconnect controls remain separate work.
