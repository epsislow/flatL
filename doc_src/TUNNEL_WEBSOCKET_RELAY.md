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

Use `flat_tunnel_ws_relay_send()` to send an authenticated FLT1 operation to a
peer, `flat_tunnel_ws_relay_close_peer()` to remove one peer, and
`flat_tunnel_ws_relay_get_stats()` for active/pending/rejected counts.
`stop()` closes the listener and every peer; `destroy()` also frees the manager.
The relay owns all accepted peer descriptors after their slot is created.

## Callback and threading contract

All calls and callbacks are serialized. Do not call relay methods, destroy the
relay, or re-enter the gateway from callbacks; queue such actions for the host
event loop. The callback context is supplied by the host and is not owned by
the relay. Peer message data is borrowed for the duration of the callback.

The manager currently uses synchronous native WebSocket sends through the
existing peer wrapper. The peer table and inbound message sizes are bounded,
but there are not yet application-level per-peer/aggregate outbound queues or
write-readiness scheduling. A slow destination/peer can therefore block a
send callback. Do not expose this first manager as a production public relay
service until the outbound queue/backpressure phase is complete.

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

1. Add bounded per-peer and aggregate outbound queues with write readiness.
2. Add destination authorization and TCP connect/listen forwarding.
3. Add UDP bind/datagram forwarding and explicit UDP-over-WebSocket semantics.
4. Add WINDOW_UPDATE credit accounting and quotas.
5. Add relay executable, configuration, CLI, health/status and FLEditor controls.

The offline Local Simulator remains independent and does not require this relay.
