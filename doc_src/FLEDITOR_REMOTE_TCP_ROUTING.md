# FLEditor — Remote TCP destination routing rules

FLEditor can store an explicit list of outbound TCP destinations intended for
Remote Tunnel routing. These settings are under **Settings → Networking →
Remote Tunnel → Outbound TCP routing rules**.

## Configuration

Enable **Selected TCP routing**, then add one or more exact destination rules.
Each rule contains:

- **Destination host / IP** — an exact DNS hostname, IPv4 address or IPv6
  address. DNS matching is case-insensitive and ignores one trailing dot.
- **Port from / Port to** — an inclusive range from 1 through 65535. Set both
  values equal to match one port.

The table is limited to 64 rules. Duplicate rules are collapsed. Invalid hosts,
invalid ports, reversed ranges, wildcards and suffix patterns are rejected.

Example rules:

```json
[
  { "host": "api.example.com", "portStart": 443, "portEnd": 443 },
  { "host": "192.168.1.20", "portStart": 8000, "portEnd": 8010 },
  { "host": "2001:db8::1", "portStart": 9000, "portEnd": 9000 }
]
```

The matching contract is exact: `api.example.com:443` does not match
`sub.api.example.com:443` or `api.example.com:444`.

## Separation from the local simulator

The Remote Tunnel endpoint and its route table are independent from the local
TCP/UDP simulator. Disabling Remote Tunnel routing does not disable local
simulation. A destination that does not match a route is intended to remain on
the local simulator.

## Current implementation boundary

Archive 518 adds persistent settings, UI editing, normalization and a tested
pure route matcher. It does not yet connect FlatL program socket calls to the
FLT1 channels. Until that transport bridge is implemented, all program TCP
connections continue to use their existing local simulator behavior; the route
rules are prepared configuration, not active traffic steering.
