# Remote Tunnel tenant authentication and destination isolation

The standalone relay supports either legacy single-token authentication or a
multi-tenant static bearer-token configuration. These modes are mutually
exclusive.

## Configuration

```ini
listen_host = 127.0.0.1
listen_port = 8765
tenant = alpha|replace-alpha-token-0001|api.alpha.example|8000-8005
tenant = alpha|replace-alpha-token-0001|db.alpha.example|9000-9005
tenant = beta|replace-beta-token-0002|api.beta.example|8000-8005
```

A tenant record is `id|token|exact-host|first-last-port`. Repeated records add
exact host/port rules to the same tenant. Tokens must be 16..256 bytes and
unique across tenants. Tenant IDs are case-sensitive. Repeated records for one
ID must use the same token. Wildcards and suffix matching are not supported.

Bounds are 32 tenants, 32 rules per tenant and 16 concurrent authenticated
peers per tenant. The relay's global `max_peers` remains an additional limit.
The configuration file must have POSIX permissions 0600 or stricter.

## Authorization behavior

The relay's identity-aware `verify_auth_peer` callback receives the stable peer
ID. The standalone service binds the accepted tenant identity to that peer only
after constant-time token verification. On peer teardown, the identity mapping
is cleared.

TCP_OPEN, TCP_LISTEN and UDP_BIND are checked against the exact host/port pairs
configured for the authenticated tenant, then against the common destination
policy. Pair matching is intentional: permitting `api.example:8000` and
`db.example:9000` does not implicitly permit `api.example:9000`.
Resolved numeric addresses continue to pass through the common address policy
and DNS pinning path.

The legacy `FlatTunnelWsRelayCallbacks.verify_auth` callback remains available
for source compatibility. Hosts requiring identity-aware authorization should
provide `verify_auth_peer`; when both are set, the identity-aware callback is
used.

## Current limitations

Tenant tokens and rules are static for the process lifetime. Token rotation or
revocation currently requires restarting the service. There is no external
identity provider, per-tenant byte-rate quota, or built-in per-tenant WebSocket
Origin policy. Enforce strict Origin checks at the trusted TLS reverse proxy.
