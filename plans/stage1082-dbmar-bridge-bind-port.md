# Stage1082 — DBMAR Bridge configurable bind address and port

## Scope

Make the existing DBMAR HTTP bridge listener configurable without changing the
protocol or the FLEditor URL field. Keep loopback and port 8765 as defaults.

## Configuration

- `FLAT_DBMAR_BRIDGE_BIND`: IP address or OS-resolvable hostname; default
  `127.0.0.1`.
- `FLAT_DBMAR_BRIDGE_PORT`: decimal TCP port 1–65535; default `8765`.
- Existing positional `[port]` remains supported and overrides the environment
  port for compatibility with the current shell tests and callers.
- Resolve the bind address with `getaddrinfo()` and bind an IPv4 or IPv6
  stream socket according to the resolved address.

## Security

A non-loopback bind makes the listener reachable from other network interfaces.
The default remains loopback. Strong client/admin bearer tokens and firewall
restrictions remain required. `0.0.0.0` is a bind address only; clients should
connect using a reachable host IP or DNS name. CORS is not authentication.

## Validation

- Compile the bridge target.
- Run transport and live bridge smoke tests where the environment supports
  their prerequisites.
- Verify environment-configured bind and port, including invalid port input.
- Verify legacy positional port override remains functional.
