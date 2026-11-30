> **Architecture note:** this protocol is retained for an optional remote relay.
> It is not required by the local WASM virtual-network simulator, and FLEditor
> users do not need to install or run a standalone gateway. See
> [Virtual Network](VIRTUAL_NETWORK.md) and `plans/90_FLEDITOR_TCP_UDP_BROWSER_TUNNEL.md`.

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
| 7 | HELLO_ACK | control; selected protocol version:u16 |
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

The operation payload schemas and server-side session/channel state primitive
are implemented. Archive 488 adds the transport-independent client adapter;
archive 489 adds the paired gateway adapter and an in-memory client/gateway
interoperability test for HELLO/HELLO_ACK/AUTH/AUTH_OK and authenticated
operations. Neither adapter is yet bound to the native/browser WebSocket
implementations or a runnable relay server.

## Session handshake and authentication payloads

The version-1 server-side session state machine accepts the following sequence
on control channel `0`:

1. Client `HELLO`: exactly four payload bytes: `min_version:u16` and
   `max_version:u16`, both big-endian. The range must include version 1.
2. Server selects version 1. The negotiated version is retained in the
   session; an unsupported or malformed range is rejected without advancing
   state. The server replies with `HELLO_ACK` (frame type 7), whose payload is
   the selected version as a two-byte big-endian value.
3. After validating `HELLO_ACK`, client sends `AUTH`: `token_length:u16`
   followed by exactly that many token bytes.
   Token length is 1–256 bytes. No trailing bytes are permitted.
4. The gateway-provided verifier validates the borrowed token bytes. On
   success the session becomes authenticated; on failure it remains in the
   negotiated state and counts the failed attempt. The third failed attempt
   moves the session to CLOSING. The session layer never stores or logs token
   bytes. The gateway verifier must use
   `flat_tunnel_constant_time_equal()` when comparing a configured credential.
5. Server `AUTH_OK` has an empty payload. `AUTH_ERROR` carries a nonzero
   status, diagnostic length and diagnostic bytes as defined in
   `TUNNEL_OPERATION_MESSAGES.md`.

All handshake frames must use protocol version 1, channel ID 0 and zero flags.
AUTH before successful HELLO, duplicate HELLO, and any channel operation before
authentication are rejected by the session layer. The caller owns response
serialization and WebSocket writes; these session functions do not send frames.

## Session and channel lifecycle primitive

`FlatTunnelSession` is per WebSocket connection and is driven by one serialized
event loop. Its API is deliberately not internally synchronized. Session
states are `NEW`, `VERSION_NEGOTIATED`, `AUTHENTICATED`, `CLOSING` and `CLOSED`.
A session close prevents new channels, marks all existing channels closing,
then finalizes all channels as closed before the session reaches CLOSED.

The current implementation bounds a session to 256 active channels. Channel
IDs are nonzero, strictly increasing for the session lifetime and never reused;
closed registry slots may be reused internally, but an old channel ID cannot
be rebound. Exhausting the 32-bit channel ID space requires a new session.
Channel kinds are TCP peer, TCP listener and UDP socket. Their common states
are OPENING, OPEN, HALF_CLOSED_LOCAL, HALF_CLOSED_REMOTE, CLOSING and CLOSED.
TCP peer write shutdown and remote EOF are tracked independently; after both
halves close the channel enters CLOSING. UDP sockets and TCP listeners do not
support TCP half-close. Closed channel records remain queryable until their
registry slot is reused.

The state primitive does not yet interpret TCP_OPEN/UDP_BIND/etc. frame
payloads, create OS sockets, perform WebSocket I/O, implement heartbeat or
serialize ERROR frames. Those responsibilities remain in subsequent gateway
slices. The caller must reject data frames unless their channel exists and is
in an operation-appropriate open state.

`flvm#142` covers version-range negotiation, malformed handshake payloads,
authentication success/failure and three-attempt lockout, constant-time
credential comparison contract, TCP half-close transitions, UDP/listener close,
unknown/stale channel IDs, active-channel capacity, monotonic channel IDs and
session-wide teardown.


For the native transport wrappers added in archive 490, see [Native Tunnel WebSocket Binding](TUNNEL_WEBSOCKET_NATIVE.md). The browser event-client adapter and runnable relay remain separate future steps.
