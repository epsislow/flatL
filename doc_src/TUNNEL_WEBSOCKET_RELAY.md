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
