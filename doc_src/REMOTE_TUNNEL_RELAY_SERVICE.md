# Standalone Remote Tunnel relay service

`make flat-tunnel-relay` builds the native `bin/flat-tunnel-relay` process on POSIX hosts. It composes the existing FLT1 WebSocket relay, authenticated session gateway, destination policy and TCP/UDP bridge. It does not change the FLT1 wire format.

## Build and configuration validation

```sh
make flat-tunnel-relay
bin/flat-tunnel-relay --version
cp examples/remote_tunnel/relay.conf.example /etc/flatl/relay.conf
# Edit the token, exact destination hosts and port ranges first.
chmod 600 /etc/flatl/relay.conf
bin/flat-tunnel-relay --config /etc/flatl/relay.conf --check-config
```

The config parser accepts strict `key = value` lines, `#` comments, repeated `allow_host` and `allow_port` entries, and rejects unknown settings, malformed values and overlong lines. On POSIX, the config file must not be accessible by group or other users because it contains the shared authentication token. The token must contain 16..256 bytes. Do not commit a live token or use the example placeholder in production.

## Start, status and stop

```sh
bin/flat-tunnel-relay --config /etc/flatl/relay.conf
```

The process runs in the foreground. `SIGINT` or `SIGTERM` stops admission, closes peers and their TCP/UDP/listener channels, then exits. `SIGHUP` reloads authentication tokens, tenant rules and destination address policy after validating the complete replacement configuration. A successful security reload closes all active peers so they must authenticate again; invalid reloads leave the old configuration active. Listener and transport capacities remain immutable and require restart. `SIGUSR1` prints a sanitized one-line status snapshot to stderr (peer counts, TCP/UDP resources, queue occupancy and backpressure counters); it never prints the token. Sanitized audit events are written to stderr for authentication, peer closure, destination denials and successful reloads.

## Security and deployment boundary

This executable currently serves plain WebSocket (`ws://`) and does **not** terminate TLS. For non-loopback deployments, bind it to a private interface and put it behind a trusted TLS-terminating reverse proxy configured for WebSocket upgrade, strict Origin policy and appropriate connection/frame timeouts. Do not expose the plain listener directly to the Internet. The built-in authentication supports either one shared bearer token or configured tenant-specific bearer tokens checked in constant time. Tenant identity is bound to the peer and destination rules are isolated per tenant. Runtime token rotation/revocation is supported by validated config replacement plus `SIGHUP`; successful reloads disconnect all peers. Per-tenant rate limiting and external identity-provider integration are not yet implemented.

TCP_OPEN, TCP_LISTEN and UDP_BIND are checked against the exact host and port allowlists. DNS destination checks and resolved-address pinning remain in the existing bridges. Private, loopback and link-local address classes are denied unless explicitly enabled. There is no wildcard hostname matching and no unrestricted open-proxy mode.

## Configuration keys

| Key | Meaning |
|---|---|
| `listen_host`, `listen_port` | Native WebSocket bind address and port |
| `auth_token` | Legacy shared FLT1 AUTH token (16..256 bytes); mutually exclusive with `tenant` |
| `tenant` | Repeatable `id|token|exact-host|first-last-port` tenant rule (16..256-byte token) |
| `allow_host` | Exact hostname or IP literal; repeatable |
| `allow_port` | Inclusive `first-last` port range; repeatable |
| `allow_private_addresses` | Permit private/ULA destination classes |
| `allow_loopback_addresses` | Permit loopback addresses |
| `allow_link_local_addresses` | Permit link-local addresses |
| `allow_ip_literals` | Permit numeric IP literals subject to address policy |
| `enable_tcp_listen` | Enable remote TCP_LISTEN operations |
| `enable_udp` | Enable UDP_BIND and UDP_DATAGRAM |
| `enable_udp_dns` | Enable asynchronous UDP hostname resolution; requires UDP |
| `tcp_max_channels` | Maximum TCP channels per bridge |
| `tcp_channel_buffer`, `tcp_total_buffer` | Per-channel and aggregate TCP buffering |
| `tcp_window_bytes`, `tcp_session_window_bytes` | Per-channel and per-session receive credit; both zero disables explicit windows |
| `max_listeners`, `max_accepted_sockets` | TCP listener and accepted socket limits |
| `udp_max_sockets`, `udp_max_sockets_per_peer` | Aggregate and per-peer UDP socket limits |
| `udp_max_datagram_bytes` | Maximum UDP datagram payload |
| `dns_workers` | UDP DNS resolver worker count (1..4 when DNS enabled) |
| `max_peers`, `max_frame_bytes` | Relay peer and frame limits |
| `peer_queue_bytes`, `peer_queue_frames`, `total_queue_bytes` | Bounded WebSocket outbound queue limits |

Defaults and a loopback-only example are in `examples/remote_tunnel/relay.conf.example`. The example explicitly enables loopback/private access for local testing; production deployments should remove those allowances unless required and replace the example token.

## Current limitations

- POSIX native service target only; Windows service integration is not included.
- TLS is delegated to a reverse proxy; no built-in TLS listener.
- Tenant-specific bearer tokens can be rotated/revoked by replacing the config and sending `SIGHUP`; a successful reload disconnects all peers. Per-tenant rate limiting and external identity-provider integration remain deferred.
- Tenant peer admission is limited to 16 concurrent peers per tenant; per-tenant byte-rate quotas are not yet implemented.
- Built-in Origin policy is not implemented; enforce strict Origin checks at the trusted TLS reverse proxy. Per-tenant byte/request-rate quotas are also not implemented.
- No HTTP health endpoint or daemonization. `--check-config`, foreground process status and `SIGUSR1` statistics are provided.
- FLEditor Connect/Disconnect controls are a separate client-side roadmap item; the local simulator remains independent and offline-capable.

## Validation

`flvm#166` builds the executable, checks version and valid config, and verifies rejection of unknown config keys. The service uses the same relay/bridge integration exercised by the existing `flvm#141`..`#165` protocol, networking and transport tests.
