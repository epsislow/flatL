# Remote Tunnel runtime security management

The standalone POSIX relay supports security-policy reload without restarting its listener or rebuilding the TCP/UDP bridge. Send `SIGHUP` to the relay process after atomically replacing its mode-0600 configuration file:

```sh
# Write a complete new file, validate it, then atomically replace the active file.
install -m 600 /etc/flatl/relay.conf.new /etc/flatl/relay.conf.next
bin/flat-tunnel-relay --config /etc/flatl/relay.conf.next --check-config
mv /etc/flatl/relay.conf.next /etc/flatl/relay.conf
kill -HUP $(cat /run/flat-tunnel-relay.pid)
```

A reload parses and validates the complete file and constructs all replacement destination policies before changing active state. If parsing, policy construction or immutable-setting validation fails, the old configuration and policies remain active. A successful reload changes the legacy token or tenant tokens/rules and the destination address-class policy. Listener address/port, peer/frame/queue capacities, TCP/UDP capacities, protocol feature switches and resolver worker count are immutable during reload and require a process restart.

For safety, a successful security reload closes **all currently connected peers** before swapping authentication identities and destination policies. This intentionally forces every client to authenticate again and prevents established sessions from retaining permissions removed by the new policy. A failed reload does not close peers.

The relay writes sanitized audit events to stderr for authentication acceptance/rejection, peer closure, destination authorization denial and successful security reload. Audit records include peer IDs and tenant IDs where known; bearer tokens are never logged. `SIGUSR1` continues to print operational statistics. `SIGINT`/`SIGTERM` perform graceful shutdown.

## Current boundaries

- Runtime token rotation and revocation are performed by replacing the configuration and sending `SIGHUP`; per-token administrative API and selective single-peer revocation are not provided.
- A successful reload disconnects all peers rather than only peers affected by a changed token or rule.
- Per-tenant byte-rate/request-rate limiting is not implemented. Existing per-tenant concurrent peer admission and global/per-channel resource limits remain in force.
- Built-in WebSocket Origin validation is not implemented; enforce an explicit Origin allowlist at the trusted TLS-terminating reverse proxy.
- External identity-provider integration is not implemented.
- TLS remains delegated to a trusted reverse proxy.

The reload path is covered by `flvm#168`, which starts the service, sends `SIGHUP`, and verifies that a valid security configuration is applied while the service remains running.
