# Remote Tunnel — Operations, Configuration and Lifecycle

The native FLT1 relay is available as a standalone POSIX executable. FLEditor
exposes a separate Remote Tunnel endpoint profile and Connect/Disconnect
controls in Settings → Networking: protocol (`ws`/`wss`), hostname or IP
address, port, connection timeout, maximum frame size and a session-only
authentication-token field. The browser client owns a dedicated persistent
runtime, performs FLT1 HELLO/AUTH negotiation, and reports connection and
handshake status. This runtime is separate from the short-lived runtime used
for each FlatL program execution and from the browser-local simulator.

The current FLEditor integration establishes and authenticates the relay
control connection. Settings also persist a unified transport policy: Remote
Tunnel can be enabled independently, TCP and UDP can be enabled separately,
and each protocol has its own exact host/IP plus port-range rules. A rule can
select either Local Simulator or Remote Tunnel. Unmatched destinations use a
configurable default transport. If that transport is unavailable, the
fallback can be Strict, Local or Remote. Fallback is evaluated only while
opening a connection; an established stream or socket is never migrated.

The settings and pure routing decision helper are implemented, but actual
mapping of program TCP/UDP sockets to FLT1 channels is still pending. The Local
Simulator remains an independent offline in-memory network and does not
require the relay.

## 1. Two separate networking modes

| Mode | What runs | External service required? | Intended use |
|---|---|---:|---|
| **Local Simulator** | In-memory `FlatVirtualNet` inside the FLEditor WASM module | No | Offline development, examples and deterministic local TCP/UDP tests |
| **Remote Tunnel** | FLT1 client plus standalone native relay | Yes | Connect virtual endpoints across browser tabs, browsers, machines or native peers |

Disconnecting or losing the remote relay must never disable the Local Simulator.
The internal tunnel WebSocket is separate from application
`sockets.wsConnect()`.

## 2. Build and operate the native relay

On POSIX hosts:

```sh
make flat-tunnel-relay
bin/flat-tunnel-relay --version
cp examples/remote_tunnel/relay.conf.example /etc/flatl/relay.conf
# Edit the shared token, exact destination hosts and port ranges.
chmod 600 /etc/flatl/relay.conf
bin/flat-tunnel-relay --config /etc/flatl/relay.conf --check-config
bin/flat-tunnel-relay --config /etc/flatl/relay.conf
```

The relay runs in the foreground. `SIGINT` and `SIGTERM` stop admission,
close connected peers and their TCP/UDP/listener channels, and exit after
synchronous cleanup. `SIGUSR1` prints a sanitized one-line status snapshot to
stderr (peer counts, TCP/UDP resources, queue occupancy and backpressure
counters). The process never prints the shared token. Use systemd or a
container/service supervisor for restart and process monitoring.

`--check-config` validates the configuration without binding a socket.
`--version` and `--help` do not require a configuration file. Port `0` asks
the operating system for an ephemeral port; the selected port is printed at
startup.

## 3. Configuration and policy

The complete example is
[`examples/remote_tunnel/relay.conf.example`](../examples/remote_tunnel/relay.conf.example).
The parser accepts strict `key = value` lines, `#` comments, repeated
`allow_host` and `allow_port` entries, and rejects unknown settings, malformed
values and overlong lines. On POSIX, the config file must not be accessible by
group or other users because it contains the shared authentication token. The
token must contain 16..256 bytes. Do not commit a live token or use the
example placeholder in production.

| Key | Meaning |
|---|---|
| `listen_host`, `listen_port` | Native WebSocket bind address and port |
| `auth_token` | Shared FLT1 AUTH token |
| `allow_host` | Exact hostname or IP literal; repeatable, no wildcard matching |
| `allow_port` | Inclusive `first-last` port range; repeatable |
| `allow_private_addresses` | Permit private/ULA destination classes |
| `allow_loopback_addresses` | Permit loopback addresses |
| `allow_link_local_addresses` | Permit link-local addresses |
| `allow_ip_literals` | Permit numeric IP literals subject to address policy |
| `enable_tcp_listen` | Enable remote TCP_LISTEN operations |
| `enable_udp` | Enable UDP_BIND and UDP_DATAGRAM |
| `enable_udp_dns` | Enable asynchronous UDP hostname resolution; requires UDP |
| `tcp_max_channels` | Maximum TCP channels in the bridge |
| `tcp_channel_buffer`, `tcp_total_buffer` | Per-channel and aggregate TCP buffering |
| `tcp_window_bytes`, `tcp_session_window_bytes` | Per-channel and per-session TCP receive credit |
| `max_listeners`, `max_accepted_sockets` | TCP listener and accepted socket limits |
| `udp_max_sockets`, `udp_max_sockets_per_peer` | Aggregate and per-peer UDP socket limits |
| `udp_max_datagram_bytes` | Maximum UDP datagram payload |
| `dns_workers` | UDP DNS resolver worker count (1..4 when DNS enabled; default 2) |
| `max_peers`, `max_frame_bytes` | Relay peer and frame limits |
| `peer_queue_bytes`, `peer_queue_frames`, `total_queue_bytes` | Bounded WebSocket outbound queue limits |

Defaults and a loopback development example are in the example file. It
explicitly enables loopback/private access for local testing. Production
configurations should remove those allowances unless required and replace the
example token.

## 4. Security and deployment boundary

The executable serves plain WebSocket and does **not** terminate TLS. For
non-loopback deployments, bind it to a private interface and put it behind a
trusted TLS-terminating reverse proxy configured for WebSocket upgrade, strict
Origin policy, connection/frame timeouts and appropriate request limits. Do
not expose the plain listener directly to the Internet. The current built-in
authentication is one shared bearer token checked in constant time; per-tenant
identity, token rotation/provider integration and independent user credentials
are not implemented yet.

TCP_OPEN, TCP_LISTEN and UDP_BIND are checked against exact host and port
allowlists. DNS destination checks and resolved-address pinning remain in the
bridges. Private, loopback and link-local address classes are denied unless
explicitly enabled. No unrestricted open-proxy mode is provided.

## 5. Client lifecycle and Local Simulator

The native relay can be started independently of FLEditor. The browser-side endpoint profile is available in Settings → Networking.
Host accepts DNS names, IPv4 literals (for example `127.0.0.1`) and IPv6
literals (for example `::1`, serialized in the URL as `[::1]`). Enter only the
host value: do not include a scheme, port or path. The port is a separate
integer field from 1 through 65535. The profile saves endpoint settings in
local storage; the bearer token is kept only in the current browser tab's
session storage and is not included in exported settings.

The URL preview and Copy WebSocket URL action do not establish a connection;
Connect does. Connect requires a 16..256 byte token and a valid endpoint. The
WASM module creates a dedicated runtime, allocates a socket event source, starts
the browser WebSocket transport, and polls the FLT1 adapter on the browser
thread. The UI distinguishes Connecting, Handshaking, Authenticating,
Connected, Disconnecting and Error. Connected is shown only after a valid
AUTH_OK response. Disconnect destroys the client and its dedicated runtime.
The current UI reports received application-message and PONG counts; it does
not yet expose TCP/UDP channel operations, automatic reconnect, periodic
heartbeat scheduling or relay admin/health metrics. A browser page reload also
ends the connection.

When the client integration is implemented, HELLO/version negotiation and
AUTH must complete before channel operations. Disconnect or WebSocket loss
invalidates the session and closes all mapped TCP streams, UDP sockets and
listeners; reconnect creates a fresh session and never resurrects old streams.
The Local Simulator remains available regardless of relay availability.

## 6. TCP and UDP behavior

- TCP is a byte stream; a `TCP_DATA` frame is a chunk, not an application
  message boundary. Application code must frame its own messages.
- TCP half-close is directional. The opposite side may continue sending.
- TCP flow control uses per-channel and optional per-session
  `WINDOW_UPDATE` credit, in addition to bounded local backpressure.
- UDP preserves datagram boundaries at the FlatL API boundary, including
  zero-length datagrams. It remains best-effort and has no retransmission.
- UDP tunnel datagrams travel inside WebSocket over TCP, so the tunnel path
  inherits reliable ordered delivery and head-of-line blocking; it is not
  native UDP latency/loss behavior.
- Queues, peers, channels, listeners, accepted sockets and UDP sockets are
  bounded. Destination policy is checked before operations and after DNS.

## 7. Current implementation boundary — archive 521

Available:

- FLT1 v1 frame codec, operation schemas, HELLO/AUTH and channel lifecycle;
- native WebSocket relay with bounded outbound queues, control reservation,
  inbound pause/retry and authenticated dispatch;
- TCP_OPEN, TCP forwarding, TCP_LISTEN/ACCEPT and per-channel/session flow
  control;
- UDP bind/datagram forwarding, bounded backpressure, asynchronous DNS and
  numeric destination pinning;
- standalone POSIX `bin/flat-tunnel-relay`, strict config validation,
  shared-token authentication, exact destination/port policy, optional TCP
  listener and UDP/DNS configuration, foreground operation, graceful signal
  shutdown and sanitized SIGUSR1 statistics;
- loopback and configuration/service coverage in `flvm#141`–`flvm#169`;
- FLEditor Local Simulator settings and live statistics, independent of the
  remote profile;
- FLEditor Remote Tunnel endpoint profile with host/IP validation, IPv6 URL
  formatting, separate port, `ws`/`wss`, timeout/frame limits and session-only
  token entry;
- FLEditor independent Local/Remote transport availability, TCP/UDP-specific
  exact routing rules with Local/Remote action, configurable default transport
  and Strict/Local/Remote connection-establishment fallback (archive 519);
- reusable runtime-to-FLT1 TCP client bridge core: TCP_OPEN/OPENED, ordered
  DATA, per-channel/session send credit, receive-window replenishment,
  bounded inbound FIFO, event-consumption backpressure, half-close and close
  (archive 521; native tests `flvm#170` and `flvm#171`).

Not yet available:

- built-in TLS termination, tenant-aware authentication provider or token
  rotation;
- HTTP health/readiness endpoint and daemonization;
- Windows service executable/integration;
- wiring the archive-521 TCP client bridge into the FLEditor browser client's
  `on_message` callback and active one-shot WASM runtime;
- transfer of persisted Host/Port rules, default transport and fallback
  policy into the runtime TCP route callback;
- browser-to-relay-to-destination TCP end-to-end verification (native bridge
  unit/integration coverage exists, but this is not yet a browser E2E);
- FLEditor UDP socket-to-FLT1 channel forwarding and enforcement of the
  configured UDP transport policy;
- automatic reconnect policy and end-to-end browser-to-relay flow validation.

See [Standalone Remote Tunnel relay service](REMOTE_TUNNEL_RELAY_SERVICE.md)
for the exact current CLI, configuration schema, security boundary and tests.
