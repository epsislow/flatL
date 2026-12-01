# Remote Tunnel UDP DNS resolution and destination pinning

Archive 511 extends `FlatTunnelUdpBridge` to resolve exact-allowlisted UDP destination hostnames asynchronously. It reuses `FlatTunnelResolver` and the existing destination policy; FLT1 `UDP_DATAGRAM` payloads and protocol version do not change.

## Configuration

DNS is opt-in. Set `FlatTunnelUdpBridgeConfig.dns_workers` to 1..4 and `dns_max_pending` to 1..1024. `dns_timeout_ms` defaults to 5000 and is capped at 300000. With `dns_workers=0`, numeric IPv4/IPv6 destinations continue to work and hostnames are rejected. The resolver uses datagram (`SOCK_DGRAM` / `IPPROTO_UDP`) hints, separate from the stream resolver used by TCP_OPEN.

The resolver queue bounds queued plus active requests. Each UDP channel can own at most one unresolved/resolved-but-unsent DNS datagram. The datagram payload and hostname are copied before the inbound WebSocket callback returns. If the resolver queue is full, the bridge returns `-2` without consuming the message; the gateway retains the original complete message and retries it.

## Policy and pinning

The requested hostname and port must pass the exact hostname/port allowlist before DNS is queued. Every unique numeric address returned by `getaddrinfo` must also pass `FlatTunnelDestinationPolicy`; a mixed permitted/denied answer set is rejected conservatively. Scoped IPv6 answers are not returned by the shared resolver. The bridge selects an answer matching the family of the bound UDP socket when available, then sends to that exact numeric address.

After the first successful send, the selected numeric address is pinned to the hostname and port for that UDP channel. Host matching is ASCII case-insensitive and ignores one trailing dot. Repeated datagrams to that same host/port reuse the pinned address and do not perform another DNS lookup. A different hostname resolved on the same channel replaces the channel's single active DNS pin. Closing the channel or peer releases the pin and pending DNS storage. This prevents a second DNS lookup between policy validation and `sendto` for a pinned destination; it is not a DNS TTL cache or a multi-host pin table.

While a lookup or a resolved `sendto` is pending, subsequent datagrams on the same channel return `-2`, preserving inbound FIFO order through the gateway's one-message retry buffer. Resolver completions and retry sends are driven by `flat_tunnel_udp_bridge_poll()` on the serialized relay loop. `udp_pending_bytes` includes both native-receive backpressure storage and DNS-pending payload storage. `flat_tunnel_udp_bridge_dns_lookups()` exposes the cumulative number of admitted DNS requests, allowing a host to verify that repeated sends to a pinned hostname do not trigger another lookup.

UDP remains best-effort. DNS success and local `sendto` acceptance do not imply remote delivery; no retransmission, stream ordering, or TCP `WINDOW_UPDATE` semantics are added.

## Tests

`flvm#164` exercises the bridge with real loopback UDP sockets, including asynchronous `localhost` resolution and reuse of its pinned numeric result. `flvm#165` validates datagram resolver hints, bounded queue admission, allowlist rejection before DNS, and policy validation of every returned numeric address.
