# Native FLT1 WebSocket relay peer manager

Archive 492 adds `FlatTunnelWsRelay`, a native in-process listener and peer
manager around `FlatTunnelWsNativePeer` and `FlatTunnelWsGateway`. It is the
first listener/peer-management layer for the optional Remote Tunnel. It is not
a standalone relay executable and does not forward destination traffic.

## Ownership and lifecycle

`flat_tunnel_ws_relay_start(host, port, config, &relay, &bound_port, ...)`
opens and owns the WebSocket listener. A port of zero requests an ephemeral
port. The configuration supplies the required `verify_auth` callback and may
set:

| Setting | Default | Maximum |
|---|---:|---:|
| Listen backlog | 32 | OS dependent |
| Active WebSocket peers | 64 | 4096 |
| Pending HTTP upgrades | 16 | 4096 |
| Maximum WebSocket message | 1 MiB | FLT1 header + 1 MiB payload |
| Outbound bytes per peer | 2 MiB | 1 GiB |
| Outbound frames per peer | 128 | 65,536 |
| Aggregate outbound bytes | 16 MiB | 1 GiB |

A slot is reserved for each accepted TCP peer while its RFC 6455 HTTP Upgrade
is incomplete. The manager uses the incremental, nonblocking upgrade API, so
one client that sends a partial HTTP request does not block upgrades or reads
for other peers. Once upgraded, the manager transfers descriptor ownership to
one `FlatTunnelWsNativePeer` and creates a separate gateway/session for it.

Peer IDs are monotonic, nonzero identifiers and are not reused during one
relay lifetime. `on_peer_open` means the WebSocket upgrade completed; it does
not mean FLT1 AUTH has succeeded. `on_peer_message` is called only for
operations accepted by the gateway after authentication. `verify_auth` is
called independently for every peer. Error and close callbacks include the
peer ID.

The host drives `flat_tunnel_ws_relay_poll()`. It accepts at most one new
connection per call, advances every pending upgrade, and services each active
peer with a stateful incremental RFC 6455 frame reader. Partial frame headers,
mask keys, payloads and fragmented messages survive across polls; a TCP packet
boundary is never treated as a WebSocket message boundary. Each peer processes
at most eight completed WebSocket events per poll for fairness. When no peers
exist, a positive timeout (or -1) may wait for a new connection; with
active/pending peers, polling is nonblocking so existing peers continue to be
serviced. A host should call poll repeatedly from one serialized event loop.

Use `flat_tunnel_ws_relay_send()` to enqueue an authenticated FLT1 operation
to a peer, `flat_tunnel_ws_relay_close_peer()` to remove one peer, and
`flat_tunnel_ws_relay_get_stats()` for active/pending/rejected counts and
aggregate queued bytes/frames/backpressure events. `send()` returns 0 when the
frame is accepted into the bounded queue, -2 when queue capacity is exhausted,
and -1 for an invalid peer/message or transport/encoding failure. A -2 result
does not disconnect the peer; the host can retry after subsequent `poll()`
calls drain queued data. Queue limits apply both per peer (bytes and frame
count) and across the relay (bytes).

Outbound WebSocket frames are encoded into owned queue entries. The relay flushes
partial writes through the nonblocking raw-send primitive, retaining each frame
and byte offset until complete. Each peer receives a bounded write budget per
poll so one continuously writable peer cannot monopolize the relay loop. A
would-block result leaves the frame queued for a later poll; no socket is switched
back to blocking mode. WebSocket PONG and CLOSE replies use the same queue. A
received CLOSE is echoed and the peer is released after the close frame drains.
Queue memory and counters are reclaimed on peer close, send failure, stop and
destroy.

`stop()` closes the listener and every peer; `destroy()` also frees the manager.
The relay owns all accepted peer descriptors after their slot is created.

## Callback and threading contract

All calls and callbacks are serialized. Do not call relay methods, destroy the
relay, or re-enter the gateway from callbacks; queue such actions for the host
event loop. The callback context is supplied by the host and is not owned by
the relay. Peer message data is borrowed for the duration of the callback.

The manager uses bounded per-peer and aggregate outbound queues with
nonblocking incremental writes. A peer that cannot accept more data produces
an explicit backpressure result (`-2`) rather than blocking the host event loop.
The host must continue driving `poll()` to make progress. This is still an
in-process relay manager, not a production public relay service: destination
authorization, forwarding, rate limits, reconnect policy, and WINDOW_UPDATE
credit accounting remain future work.

## Security and forwarding boundary

The host must provide a strong `verify_auth` implementation. Successful AUTH
only establishes the FLT1 peer session; it does not authorize arbitrary
network destinations. Destination allowlists, DNS/IP policy, private/link-local
address restrictions, connection quotas and per-peer rate limits are not yet
implemented. No TCP or UDP destination sockets are opened by this manager.
`WINDOW_UPDATE` credit accounting and UDP-over-WebSocket behavior also remain
future work.

## Build and tests

The relay is native-only and is included in `HTTP_SRC`, not in the browser WASM
source list. Build the focused test with:

```sh
make test-tunnel-ws-relay TEST_BIN=/tmp/tunnel_ws_relay_test
/tmp/tunnel_ws_relay_test
```

`flvm#156` starts a loopback listener on an ephemeral port, leaves one client
with an incomplete HTTP Upgrade while two other clients connect, completes
HELLO/HELLO_ACK/AUTH/AUTH_OK for both, verifies peer-specific operation
dispatch and a WebSocket frame split across several TCP writes, checks
active/pending/rejected counters, rejects an additional peer at the configured
active limit, and exercises client close and relay shutdown cleanup.

## Integrated TCP bridge (archive 504)

The relay can now drive a borrowed `FlatTunnelTcpBridge` directly. Create the
bridge after starting the relay so its `send_message` callback can use
`flat_tunnel_ws_relay_tcp_bridge_send` with the relay as callback context, then
attach it with `flat_tunnel_ws_relay_attach_tcp_bridge()`. The bridge and its
destination policy must outlive the attachment. Call
`flat_tunnel_ws_relay_detach_tcp_bridge()` before destroying the bridge; detach
closes all channels owned by currently active peers. The relay does not own or
destroy the bridge.

When attached, authenticated `TCP_OPEN`, `TCP_DATA`, `TCP_SHUTDOWN_WRITE` and
`TCP_CLOSE` messages are consumed by the bridge instead of the generic
`on_peer_message` callback. Other operations continue to reach the host
callback. The existing `authorize_tcp_open` callback remains an earlier gate;
the bridge independently applies its hostname/port and resolved-address
policy. The relay invokes `flat_tunnel_tcp_bridge_poll()` on every relay poll
and calls `flat_tunnel_tcp_bridge_peer_closed()` before releasing an
authenticated WebSocket peer. Relay stats include `tcp_channels` and
`tcp_buffered_bytes` while the bridge is attached.

The adapter `flat_tunnel_ws_relay_tcp_bridge_send()` queues FLT1 messages in
the peer's bounded WebSocket outbound queue. Relay queue saturation (`-2`) is
translated to the forwarder's retryable backpressure result for TCP_DATA and
TCP_SHUTDOWN_WRITE, preserving unsent destination bytes for a later relay
poll. Control messages such as TCP_OPENED and TCP_CLOSE must fit in the
configured outbound queue; hosts should reserve sufficient queue capacity for
control traffic. An inbound TCP_DATA frame that exceeds the bridge's bounded
input capacity cannot be replayed by the current gateway callback contract;
the relay closes that channel explicitly instead of silently dropping data.

`flvm#156` now additionally attaches the bridge to the native WebSocket relay,
performs HELLO/AUTH, sends a wire-decoded TCP_OPEN with a length-delimited
(non-NUL-terminated) hostname, receives TCP_OPENED, transfers `ping` to a real
loopback TCP listener, receives `pong` back as TCP_DATA, and verifies channel
and buffer counters return to zero after TCP_CLOSE. This validates the
WebSocket → gateway → relay → bridge → DNS/connect → forwarder → destination
path rather than only testing the bridge in isolation.

The relay remains a native in-process host. It is not yet a standalone
production service: listener/accept channels, WINDOW_UPDATE credit accounting,
UDP forwarding, rate limiting, configuration/CLI and deployment hardening
remain separate stages. The offline FLEditor Local Simulator remains
independent.

## Next steps

1. Add destination authorization and TCP connect/listen forwarding.
2. Add UDP bind/datagram forwarding and explicit UDP-over-WebSocket semantics.
3. Add WINDOW_UPDATE credit accounting and quotas.
4. Add relay executable, configuration, CLI, health/status and FLEditor controls.

The offline Local Simulator remains independent and does not require this relay.

## Destination authorization gate

Archive 494 adds an optional `authorize_tcp_open` callback to relay configuration.
It is invoked only after successful FLT1 AUTH and before `on_peer_message`.
A nonzero result prevents host dispatch and queues a `TCP_OPENED` failure for
the requested channel. See `TUNNEL_DESTINATION_POLICY.md` for the exact host,
port and IP-range policy helper.

The callback is optional for API compatibility. A production relay must wire a
deny-by-default policy. After DNS resolution, the host must authorize every
candidate numeric address and connect to the exact checked address; the policy
helper itself does not perform DNS or TCP forwarding.


## Inbound backpressure (archive 506)

The gateway callback contract now has an optional result-bearing callback
(`on_message_result`). Returning
`FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE` (`-2`) does not fail or de-authenticate
the gateway session. The caller must retain and retry the same complete
WebSocket message. The legacy void `on_message` callback remains supported.

The relay uses the result-bearing callback for bridge dispatch. When the TCP
bridge reports bounded input backpressure, the relay copies the complete
WebSocket payload into per-peer pending storage, records its opcode and length,
and stops consuming any later frames. Each subsequent relay poll drains the
bridge first, retries the retained message, and only resumes parsing buffered
WebSocket bytes after the retry succeeds. Peer teardown frees pending storage.
This preserves FIFO ordering and byte-exact delivery without growing an
unbounded queue: at most one complete inbound message is retained per peer.

`flvm#153` verifies gateway-level retry semantics and that a backpressure
result leaves the authenticated session alive. `flvm#156` exercises the real
WebSocket relay and TCP bridge with a saturated one-frame bridge buffer, then
verifies the complete ordered byte stream reaches the loopback destination and
the channel remains open.


## TCP flow control update (archive 507)

The TCP bridge now supports the existing FLT1 channel-scoped `WINDOW_UPDATE`
operation when `FlatTunnelTcpForwardConfig.window_bytes` is nonzero. After a
successful `TCP_OPENED`, it sends the initial receive credit to the peer.
Incoming `WINDOW_UPDATE` grants destination-to-peer send credit; the forwarder
limits destination reads to the available credit and consumes it only after
its outbound callback accepts the bytes. For peer-to-destination traffic,
`TCP_DATA` consumes receive credit and the bridge replenishes exactly the
number of bytes written to the destination socket. Over-window grants and
`TCP_DATA` beyond granted credit are rejected. Local queue bounds and the
inbound full-message pause/retry mechanism remain independent safeguards.

This implementation is per TCP channel. Session-aggregate credit, UDP flow
control, listener/accept channels and a standalone production relay remain
future work. See `TUNNEL_TCP_FORWARDER.md`, `TUNNEL_TCP_BRIDGE.md` and Plan 117.


## Session-aggregate TCP flow control (archive 508)

When `session_window_bytes` is configured on the attached TCP bridge, the
relay uses `WINDOW_UPDATE` with `channel_id=0` for the aggregate credit shared
by all TCP channels of one authenticated peer. The attached relay bridge dispatches authenticated `WINDOW_UPDATE` frames, including `channel_id=0`, rather than passing them to the generic peer callback. Each channel retains its own
nonzero-channel window as well. A sender must have both credits before sending
or staging TCP stream bytes; both are consumed on accepted delivery and
replenished as the destination consumes inbound bytes. Session state is
released after the peer's last TCP channel closes. This does not change the
`WINDOW_UPDATE` payload (`credit:u32`) and does not add UDP flow control.


## TCP listener authorization and accepted channels (archive 509)

The relay routes `TCP_LISTEN` and `TCP_STOP_LISTENER` to an attached TCP bridge.
A `TCP_LISTEN` request is denied unless `FlatTunnelWsRelayCallbacks.authorize_tcp_listen`
is present and explicitly returns allow for the requested bind address and port.
The callback must enforce the deployment's address/port policy; do not authorize
public wildcard binds unless that exposure is intentional. Accepted channels
are relay-assigned from the high-bit channel ID range and are forwarded through
the attached TCP bridge.


## UDP forwarding (archive 510)

The attached bridge now routes authenticated `UDP_BIND`, `UDP_DATAGRAM`, and
`UDP_CLOSE` operations to its bounded native UDP manager. `UDP_BIND` is
deny-by-default at the relay and requires `authorize_udp_bind`. Datagram
destinations are checked against the destination policy and must be numeric
IPv4/IPv6 addresses in this stage. UDP receive backpressure retains one complete
datagram per socket and retries it before reading another datagram. See
`TUNNEL_UDP_BRIDGE.md` for limits, semantics and test coverage.

The bounded outbound queue classifies both `TCP_DATA` and `UDP_DATAGRAM` as
bulk traffic. Both consume the non-reserved budget, leaving capacity for control
operations such as `TCP_CLOSE`, `TCP_LISTENED` and `UDP_BOUND`.
