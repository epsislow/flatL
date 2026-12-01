# FlatL Remote Tunnel — operation payload schemas (FLT1 v1)

This document defines the operation payloads layered on the 16-byte FLT1 frame
header. It is the shared wire contract for a future FLEditor tunnel client and
native relay. The schemas are implemented by `flat_tunnel_messages.c`; they do
not, by themselves, implement a WebSocket client, relay listener or forwarding.

All integers are unsigned big-endian. The outer FLT1 frame already carries the
message type, channel ID and exact payload length. Every payload must consume
the entire frame payload; trailing bytes are rejected. Frame flags must be zero.

## General rules

- Control messages `HELLO`, `HELLO_ACK`, `AUTH`, `AUTH_OK`, `AUTH_ERROR`, `PING` and `PONG`
  use channel ID zero.
- Socket operations use a nonzero channel ID. `ERROR` may be session-scoped
  (channel zero) or channel-scoped. `WINDOW_UPDATE` may be either.
- Host values are ASCII presentation names (IDNA for internationalized DNS
  names), IPv4 literals or IPv6 literals (bracketed or unbracketed). They are length-prefixed byte strings,
  not NUL-terminated strings. Embedded NUL, whitespace and control bytes are
  rejected. Maximum host length is 255 bytes. The codec performs lexical/length
  checks only; the relay must still parse/resolve the address and enforce its
  resolved-IP allow/deny policy before opening any native socket.
- An empty host is permitted only for bind/listen requests and means wildcard
  address. A zero port means request an ephemeral local port for bind/listen;
  destination ports must be nonzero.
- A successful result has status code zero, a nonzero bound/local port and no
  error text. A failed result has nonzero status and nonempty error text. Error
  text is diagnostic UTF-8 by convention, maximum 1,024 bytes; clients must not
  parse it as a stable machine interface.
- `TCP_DATA` is a nonempty stream chunk, not an application message. Empty
  writes are omitted. TCP half-close is represented by a separate frame.
- `UDP_DATAGRAM` represents exactly one datagram. Zero-length datagrams are
  valid. Maximum datagram payload is 65,507 bytes.

## Control messages

| Frame | Payload | Rules |
|---|---|---|
| `HELLO` | `min_version:u16, max_version:u16` | Exactly 4 bytes; min is nonzero and <= max. |
| `HELLO_ACK` (type 7) | `selected_version:u16` | Exactly 2 bytes; v1 is currently the only accepted selection. |
| `AUTH` | `token_length:u16, token:bytes` | Length 1–256 and exact payload match. Tokens are opaque bytes. |
| `AUTH_OK` | empty | Authentication succeeded. |
| `AUTH_ERROR` | `status:u16, text_length:u16, text:bytes` | Nonzero status and 1–1,024 text bytes. |
| `PING` / `PONG` | `nonce:u64` | Exactly 8 bytes; response echoes nonce. |
| `ERROR` | `status:u16, text_length:u16, text:bytes` | Nonzero status and 1–1,024 text bytes; channel zero or nonzero. |

## TCP messages

| Frame | Payload | Rules / meaning |
|---|---|---|
| `TCP_OPEN` | `host_len:u16, host:bytes, port:u16` | Client requests an outbound connection on this channel. Host nonempty, port nonzero. |
| `TCP_OPENED` | `status:u16, local_port:u16, error_len:u16, error:bytes` | Result of `TCP_OPEN`; successful `local_port` is the relay-side local port. |
| `TCP_DATA` | `data:bytes` | Nonempty ordered stream bytes; maximum outer frame payload applies. |
| `TCP_SHUTDOWN_WRITE` | empty | Sender will send no more stream bytes on this channel; reverse direction remains usable. |
| `TCP_CLOSE` | empty | Abort/close the peer channel. |
| `TCP_LISTEN` | `host_len:u16, host:bytes, port:u16, backlog:u16` | Requests a relay-side listener. Empty host means wildcard; zero port requests ephemeral port; backlog must be nonzero. |
| `TCP_LISTENED` | `status:u16, bound_port:u16, error_len:u16, error:bytes` | Listener creation result. |
| `TCP_ACCEPTED` | `peer_channel_id:u32, host_len:u16, host:bytes, peer_port:u16` | Sent on the listener channel; announces a new accepted peer channel and its remote endpoint. Peer channel ID must be nonzero and unique in the session. |
| `TCP_STOP_LISTENER` | empty | Stops accepting new connections; accepted peer channels remain independent. |

For `TCP_ACCEPTED`, the frame's channel ID identifies the listener and the
payload's `peer_channel_id` identifies the newly created TCP peer channel.

## UDP messages

| Frame | Payload | Rules / meaning |
|---|---|---|
| `UDP_BIND` | `host_len:u16, host:bytes, port:u16` | Requests a relay-side UDP socket bind. Empty host means wildcard; zero port requests ephemeral port. |
| `UDP_BOUND` | `status:u16, bound_port:u16, error_len:u16, error:bytes` | Bind result. |
| `UDP_DATAGRAM` | `host_len:u16, host:bytes, port:u16, data_len:u16, data:bytes` | One datagram and its peer endpoint. In client-to-relay direction host/port is the destination; in relay-to-client direction it is the original sender. |
| `UDP_CLOSE` | empty | Closes the UDP channel. |

A UDP datagram's data length is 0–65,507. The host is nonempty and the peer
port is nonzero. The datagram length must exactly match the remaining payload.

## Flow control

`WINDOW_UPDATE` carries `credit:u32`, which must be nonzero. Credit is measured
in payload bytes and is scoped to the frame's channel ID (zero means session
aggregate). A sender must not transmit more stream/datagram payload bytes than
its granted credit. The receiver grants credit only after bytes have left its
bounded receive queue. Implementations must still enforce local queue caps;
credit is not a replacement for per-channel and aggregate resource limits.

## Status/error codes

The wire field is a nonzero `u16` for failure. Version 1 intentionally does not
assign a global numeric error registry yet. The relay implementation must add a
stable registry before publishing a production client/server compatibility
promise. Human-readable error text is diagnostic only. This avoids silently
inventing permanent numeric meanings before authorization and destination
policy are implemented.

## Implementation and validation boundary

`include/flat_tunnel_messages.h` and `src/tunnel/flat_tunnel_messages.c`
provide binary-safe encode/decode views. Decoded host, token, data and error
pointers borrow the original frame payload and remain valid only while that
payload remains alive. The codec validates channel-zero rules, field lengths,
host bytes, operation-specific port/backlog constraints, zero-length UDP
messages, and datagram limits. It does not allocate or retain payloads.

`flvm#151` exercises successful round trips for the control, TCP, UDP and flow
control operations and rejects malformed lengths, invalid host bytes, invalid
channel IDs, invalid destination ports, empty TCP chunks, zero window credit
and oversized UDP datagrams.

Not yet implemented by this codec: WebSocket session management, authentication
policy, destination authorization, TCP/UDP socket creation/forwarding, relay
configuration/CLI, TLS termination, or FLEditor Connect/Disconnect controls.


The client-side WebSocket framing/session adapter and its HELLO_ACK handling
are documented separately in `TUNNEL_WEBSOCKET_ADAPTER.md`.

## Relay-assigned TCP_ACCEPTED channel IDs (archive 509)

Client-created channel IDs occupy `1..0x7fffffff`. The high-bit range
`0x80000000..0xfffffffe` is reserved for relay-assigned accepted TCP channels.
The relay rejects client-originated `TCP_OPEN`, `TCP_LISTEN`, and `UDP_BIND`
requests using the reserved range. Once a client receives `TCP_ACCEPTED`, it
uses the related channel ID for that accepted stream's `TCP_DATA`,
`TCP_SHUTDOWN_WRITE`, `TCP_CLOSE`, and channel-scoped `WINDOW_UPDATE` messages.
