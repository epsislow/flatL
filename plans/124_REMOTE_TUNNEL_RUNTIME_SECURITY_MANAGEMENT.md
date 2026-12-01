# Plan 124 — Remote Tunnel runtime security management

## Goal

Allow the standalone POSIX relay to rotate/revoke bearer credentials and update tenant destination policy without restarting the WebSocket listener or TCP/UDP bridge.

## Delivered in archive 514

- Added `SIGHUP` handling; the signal handler only sets a `sig_atomic_t` flag and reload work runs on the relay event-loop thread.
- Added complete config reload and validation before applying changes.
- Added replacement policy construction before active-state mutation; parse/policy failures preserve the previous active configuration.
- Restricted reload to security configuration: legacy/tenant credentials, exact tenant host/port rules and destination IP-class policy. Listener and transport limits/features remain immutable and require restart.
- A successful reload closes every active peer before swapping policy and identity state, forcing re-authentication and ensuring revoked permissions cannot survive in established sessions.
- Added sanitized audit events for auth accepted/rejected, peer closure, destination authorization denial and successful reload; tokens are never logged.
- Added `flvm#168` to exercise live `SIGHUP` reload while the relay remains running.
- Updated relay service documentation and documentation index.

## Explicit limitations

- Successful reload currently closes all peers, not only peers whose credentials or rules changed.
- No admin API or selective peer/token revocation endpoint.
- Per-tenant byte/request-rate limiting is not implemented; concurrent peer and transport resource limits remain active.
- Built-in WebSocket Origin policy and external identity-provider integration remain deferred; Origin must be enforced at the trusted TLS reverse proxy.
- TLS remains delegated to the reverse proxy.

## Validation — archive 514

- `make -j2 all`: PASS.
- `flvm[141-155]`: 15/15 PASS.
- `flvm[157-168]`: 12/12 PASS.
- `flvm#156` is not counted: the supplied 513 archive is missing its referenced `test/cases/flvm/156_tunnel_ws_relay_manager/tunnel_ws_relay_test.c` source.
- Standalone relay compiled separately with `-std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror`: PASS.
- `make docs`: PASS, 80 sections.
- `make fleditor-smoke`: PASS.
- `make fleditor-examples-smoke`: PASS, 35 examples.
- Documentation JSON parsed successfully.
- Archive ZIP integrity: PASS.
