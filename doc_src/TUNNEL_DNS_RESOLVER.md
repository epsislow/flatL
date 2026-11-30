# Remote Tunnel asynchronous DNS resolver

Archive 495 adds `FlatTunnelResolver` as a bounded native helper between
hostname authorization and numeric TCP connection setup.

## Contract

- `flat_tunnel_resolver_submit()` first checks the requested hostname and port
  against the caller-owned `FlatTunnelDestinationPolicy`. Denied names/ports
  never enter the resolver queue.
- The resolver owns a bounded queue and 1–4 native workers. `max_pending`
  counts queued, active and completed-but-not-polled requests.
- DNS uses `getaddrinfo(AF_UNSPEC, SOCK_STREAM, IPPROTO_TCP)` on a worker,
  never on the relay event-loop caller.
- IPv4/IPv6 results are normalized into `FlatTcpAddress`, deduplicated and
  checked individually against the destination policy.
- If any returned numeric address is denied, the entire DNS result is rejected.
  The resolver does not silently keep only the public subset of a mixed
  public/private answer.
- Completion callbacks run only from `flat_tunnel_resolver_poll()` on the
  caller's thread. The worker never calls relay/VM callbacks directly.
- Each successful result contains the exact numeric addresses that passed the
  policy check. Archive 496 adds `FlatTunnelConnector`, which accepts these
  numeric addresses directly, rechecks them against the policy, and never
  resolves the hostname again.

## Limits and lifecycle

`worker_count` is 1–4, `max_pending` is 1–1024, `max_addresses` is 1–16 and
connect-resolution deadlines are limited to 300 seconds. A full queue returns
`1` from submit; policy/argument failures return `-1`. Request IDs are
monotonically increasing and nonzero. Cancellation is best effort: an active
OS `getaddrinfo()` call cannot be interrupted, but its result is discarded and
never delivered. The timeout is reported when resolution returns after the
request deadline; it cannot forcibly interrupt a blocked system resolver.
Consequently `destroy()` joins workers and may wait for an in-progress OS DNS
call to return. The policy object is borrowed and must outlive the resolver.

This resolver is not yet wired to relay `TCP_OPEN`. Archive 496 adds the
standalone pinned nonblocking connector, but resolver completion and connector
lifecycle are not yet associated with relay channels. Stream forwarding,
half-close and quotas remain future work. The browser/WASM build does not include this native worker resolver.

## FLEditor paired server/client sample

`docs/fleditor_site/examples/tcp_server_client/` contains separate
`server.fl` and `client.fl` modules plus `main.fl`, which imports and runs both
against the in-memory virtual network. This is intentionally a browser-runnable
TCP teaching example, not a Remote Tunnel relay and not an OS network listener.
