# 102 — Remote Tunnel operation payload schemas

## Goal

Freeze and test the version-1 binary payload contract for every assigned FLT1
operation before implementing a relay or browser tunnel client.

## Archive 487 implementation

- Added `include/flat_tunnel_messages.h` and
  `src/tunnel/flat_tunnel_messages.c`.
- Added typed, binary-safe encode/decode views for HELLO/AUTH, auth results,
  PING/PONG, TCP open/listen/accepted/data/half-close/close, UDP bind/bound/
  datagram/close, WINDOW_UPDATE and ERROR.
- Decoded payload pointers borrow the input frame; the codec does not allocate
  or retain credentials or application bytes.
- Enforced control-vs-channel ID rules, exact payload lengths, ASCII/IDNA host
  bytes, host length, destination/bind port rules, nonzero TCP chunks,
  zero-length UDP datagrams, maximum UDP datagram size, bounded error text and
  positive flow-control credit.
- Documented the schemas in `doc_src/TUNNEL_OPERATION_MESSAGES.md`.
- Added `flvm#151` for operation round trips and malformed-input rejection.

## Deliberate deferrals

- Numeric error codes are not yet a stable registry. A production relay must
  define and document them before compatibility is promised.
- `WINDOW_UPDATE` has a byte-credit schema. TCP bridge per-channel send/receive
  credit accounting and enforcement are now implemented in plan 117; session-
  aggregate credit and UDP datagram flow control remain unimplemented.
- The codec does not open sockets, authorize destinations, perform DNS policy,
  manage WebSockets, or forward traffic.
- The relay CLI/configuration schema and FLEditor Connect/Disconnect controls
  remain future implementation work. No start/stop commands are claimed yet.

## Acceptance criteria

- All operation payload types round-trip without data loss.
- Exact lengths and all bounds are checked before exposing borrowed fields.
- Zero-length UDP datagrams survive; zero-length TCP chunks are rejected.
- C11 strict warning build and ASan/UBSan tests pass.
- Protocol and operations documentation agree with the code.

## Next

Implement the bounded WebSocket tunnel peer/session adapter and relay-side
message dispatcher. Destination authorization must be explicit and deny by
default; the first relay milestone should support authenticated session and
control/heartbeat lifecycle before enabling arbitrary TCP/UDP forwarding.
