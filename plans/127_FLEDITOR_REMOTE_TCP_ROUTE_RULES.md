# Plan 127 — FLEditor Remote TCP route selection rules

## Goal

Let the user explicitly select which outbound TCP destinations should use the
Remote Tunnel. Unmatched destinations must continue using the local virtual
network simulator. The local simulator and the Remote Tunnel remain independent.

## Delivered in archive 518

- Added a persisted `tcpRoutingEnabled` switch to the Remote Tunnel profile.
- Added a bounded route table (maximum 64 entries) with exact hostname/IP and
  inclusive port ranges (`portStart`..`portEnd`).
- Normalize DNS names to lowercase and remove one trailing dot; bracketed IPv6
  is normalized to its unbracketed form for matching.
- Reject malformed hosts, wildcard/suffix patterns, invalid ports and reversed
  ranges. Duplicate exact rules are collapsed.
- Added Settings → Networking UI to enable/disable selected routing, add and
  remove rules, and display the effective saved rule list.
- Added a pure route matcher used by the UI-side policy tests. Matching requires
  routing enabled, exact host equality and a port inside the configured range.
- Existing endpoint host/port, token, connection lifecycle and local simulator
  settings remain separate.

## Rule semantics

A rule is an exact `(host, port range)` pair. For example:

```json
[
  { "host": "api.example.com", "portStart": 443, "portEnd": 443 },
  { "host": "192.168.1.20", "portStart": 8000, "portEnd": 8010 },
  { "host": "2001:db8::1", "portStart": 9000, "portEnd": 9000 }
]
```

No wildcard or suffix matching is supported. A rule for `api.example.com:443`
does not match `sub.api.example.com:443` or `api.example.com:444`.

## Validation

- `make fleditor-networking-smoke`
- `make fleditor-theme-smoke`
- `make fleditor-smoke`
- `make docs`

The networking smoke covers normalization, IPv6, case-insensitive exact DNS
matching, port-range matching, disabled routing, invalid entries, duplicate
rules and the 64-rule bound.

## Explicit boundary / next stage

Archive 518 stores and validates the selection policy but does **not yet route
program TCP socket operations** through the tunnel. This separation is
intentional: the next stage must connect the program runtime's virtual TCP peer
lifecycle to the persistent FLT1 client, including OPENED/ERROR, stream data,
WINDOW_UPDATE, half-close, backpressure and close. Until that transport bridge
is implemented, the rules are configuration only and existing connections
continue to use the local simulator.
