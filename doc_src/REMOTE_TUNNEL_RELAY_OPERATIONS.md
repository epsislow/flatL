# Remote Tunnel Relay — Health, Metrics and Operations

The standalone POSIX `flat-tunnel-relay` optionally exposes a small HTTP
administration listener for process health and operational metrics.

## Loopback-only administration listener

Set `admin_port` to a non-zero TCP port to enable it:

```ini
# Optional; disabled when omitted.
# The service binds this listener to 127.0.0.1 only.
admin_port = 9876
```

The administration listener is separate from the public WebSocket listener.
It is always bound to IPv4 loopback (`127.0.0.1`); the bind address is not
configurable. Do not expose it through a reverse proxy or port forwarding.
Omitting `admin_port` disables the HTTP listener.

Available endpoints:

- `GET /health` — liveness response (`200`, JSON `{"status":"ok"}`).
- `GET /ready` — readiness response (`200`, JSON `{"status":"ready"}`) while
the relay is running and its event loop is serving requests.
- `GET /metrics` — Prometheus text exposition format.
- Other paths return `404`.

The HTTP parser is intentionally small and bounded. It accepts one request per
connection, limits the request header buffer, applies short socket I/O timeouts,
and closes the connection after the response. It does not implement keep-alive,
request bodies, authentication, or remote administration.

## Metrics

The metrics endpoint reports values available from the relay's live statistics:

- `flat_tunnel_up`
- `flat_tunnel_peers_active`
- `flat_tunnel_pending_upgrades`
- `flat_tunnel_rejected_connections_total`
- `flat_tunnel_tcp_channels`
- `flat_tunnel_tcp_buffered_bytes`
- `flat_tunnel_udp_sockets`
- `flat_tunnel_udp_pending_bytes`
- `flat_tunnel_queued_bytes` and `flat_tunnel_queued_frames`
- `flat_tunnel_queued_control_bytes` and `flat_tunnel_queued_control_frames`
- `flat_tunnel_backpressure_events_total`

When multi-tenant authentication is configured, the endpoint additionally emits
`flat_tunnel_tenant_peers_active{tenant="..."}` for each configured tenant.
Tenant identifiers are restricted to safe label characters (`A-Z`, `a-z`, digits,
underscore, dot and hyphen). The current bridge statistics do not expose TCP/UDP
byte counters partitioned by tenant; no per-tenant traffic totals are fabricated.

Metrics are snapshots of the single-threaded relay event loop. They are intended
for local monitoring and troubleshooting, not as a high-cardinality accounting
or billing interface.

## Service lifecycle

The service remains a foreground process. `SIGINT` and `SIGTERM` initiate
shutdown; the main loop exits, the WebSocket relay closes its listener and peer
sessions, and the bridge releases TCP/UDP resources before process exit. The
optional admin listener is closed as part of the same cleanup path. `SIGHUP`
continues to reload security-only configuration; transport and admin listener
settings require a process restart.

`SIGUSR1` prints a compact snapshot of current relay statistics to stderr.
The HTTP endpoints are suitable for local liveness/readiness probes, while
`SIGUSR1` remains useful for operator-triggered diagnostics.

## Security boundary

The administration listener has no authentication because it is bound strictly
to loopback. Local processes able to connect to the host may read operational
metadata, including configured tenant identifiers and active peer counts. Keep
the service host trusted and do not tunnel or proxy this port to untrusted
networks. The WebSocket listener still requires the configured token or tenant
authentication and should be exposed externally only behind a trusted TLS
reverse proxy until native TLS termination is implemented.
