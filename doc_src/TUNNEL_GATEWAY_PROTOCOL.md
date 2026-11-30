# FlatL Tunnel Gateway protocol — version 1 framing

This document describes the first implemented protocol primitive. It is not a
claim that the standalone gateway, authentication exchange, or TCP/UDP relay is
already available.

## WebSocket message boundary

Each FlatL tunnel protocol frame is carried in exactly one WebSocket **binary
message**. WebSocket fragmentation is handled by the existing RFC 6455 server
transport; the tunnel codec receives one complete binary message. Text messages
are not valid tunnel protocol messages.

## Fixed 16-byte frame header

All integer fields are unsigned and encoded in network byte order (big-endian).

| Offset | Size | Field | Version 1 rule |
|---:|---:|---|---|
| 0 | 4 | Magic | ASCII `FLT1` |
| 4 | 1 | Version | `1` |
| 5 | 1 | Frame type | Must be assigned below |
| 6 | 2 | Flags | Must be zero; reserved for future versions |
| 8 | 4 | Channel ID | `0` for session/control frames; nonzero for logical channels |
| 12 | 4 | Payload length | Exact number of following bytes |

The message length must equal `16 + payload_length`. Trailing bytes, truncated
headers/payloads, unknown frame types, unknown versions, nonzero reserved flags
and payload lengths greater than 1 MiB are rejected before any payload copy or
allocation. The 1 MiB framing ceiling is a hard upper bound, not the permitted
size for every operation. Operation-specific limits are smaller (for example,
UDP payload <= 65,507 bytes plus its metadata).

## Assigned frame types

| Value | Name | Intended channel |
|---:|---|---|
| 1 | HELLO | control |
| 2 | AUTH | control |
| 3 | AUTH_OK | control |
| 4 | AUTH_ERROR | control |
| 5 | PING | control |
| 6 | PONG | control |
| 16 | TCP_OPEN | new TCP channel |
| 17 | TCP_OPENED | TCP channel |
| 18 | TCP_DATA | TCP channel |
| 19 | TCP_SHUTDOWN_WRITE | TCP channel |
| 20 | TCP_CLOSE | TCP channel |
| 21 | TCP_LISTEN | listener request |
| 22 | TCP_LISTENED | listener channel |
| 23 | TCP_ACCEPTED | accepted TCP peer channel |
| 24 | TCP_STOP_LISTENER | listener channel |
| 32 | UDP_BIND | new UDP channel |
| 33 | UDP_BOUND | UDP channel |
| 34 | UDP_DATAGRAM | UDP channel; one datagram per frame |
| 35 | UDP_CLOSE | UDP channel |
| 48 | WINDOW_UPDATE | control or channel-scoped flow control |
| 49 | ERROR | control or channel-scoped structured error |

Unknown values are rejected in version 1. New frame types or nonzero flags
require a protocol version change or a separately negotiated extension; they
must not be silently interpreted by an older peer.

## Implemented codec boundary

`include/flat_tunnel_protocol.h` and `src/tunnel/flat_tunnel_protocol.c`
implement the fixed header encoder/decoder. The decoder accepts exactly one
complete frame and returns a borrowed pointer into the caller's input buffer.
It does not allocate, copy, authenticate, interpret operation payloads, or
mutate session/channel state. The caller must keep the input alive while using
the decoded payload.

`flvm#141` validates binary-safe round trips, zero-length payloads, network
byte order, insufficient output capacity, unsupported versions/types, reserved
flags, truncated/trailing bytes, and oversized declared lengths.

## Security and state-machine work still required

The codec is not a security boundary by itself. The gateway must enforce the
following before enabling forwarding:

- `wss://` for non-loopback endpoints; plain `ws://` is restricted to explicit
  loopback development mode.
- Authentication before any TCP/UDP operation. Credentials are never logged;
  browser long-lived secrets are not persisted in `localStorage`.
- Session/control frames use channel ID zero; logical channel operations use
  nonzero IDs. Channel ownership and legal state transitions are validated by
  the session layer, not this framing codec.
- Per-type payload lengths, destination allowlists, resolved-IP policy,
  connection limits, queue budgets, timeouts and rate limits are enforced by
  the gateway before creating native sockets.
- A WebSocket session loss invalidates all channel mappings and closes all
  gateway sockets; reconnect creates a new session.

The next implementation slice defines operation-specific payload schemas,
authentication/version negotiation and the session/channel state machine, then
uses the existing native WebSocket server transport for the standalone gateway.
