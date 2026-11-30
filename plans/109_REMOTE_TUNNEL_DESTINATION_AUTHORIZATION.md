# 109 — Remote Tunnel destination authorization

## Goal

Separate client authentication from authorization to reach a destination. A
valid FLT1 AUTH must never imply unrestricted network access.

## Archive 494 implementation

- [x] Add an owned destination-policy object with exact DNS hostname allowlist.
- [x] Add inclusive port-range allowlists; empty rules deny by default.
- [x] Normalize DNS names using ASCII case folding and one trailing-dot removal.
- [x] Add public/private/loopback/link-local IPv4 and IPv6 classification.
- [x] Deny unspecified, multicast, documentation and reserved ranges.
- [x] Handle IPv4-mapped IPv6 using the embedded IPv4 policy.
- [x] Add a relay `authorize_tcp_open` callback after AUTH and before operation dispatch.
- [x] Return a `TCP_OPENED` failure response for rejected requests without forwarding them to the host callback.
- [x] Add `flvm#157` policy unit tests and extend `flvm#156` with relay denial integration.

## Security contract

- Hostname allowlisting is exact; wildcard and suffix rules are not supported.
- DNS resolution is not performed by this policy module.
- The host must authorize every resolved numeric address and connect to the
  exact checked address, not resolve the name again. This is the required
  DNS-rebinding defense.
- Private, loopback and link-local destinations are independently opt-in.
  Documentation/reserved and multicast ranges remain blocked.
- The relay callback is optional for compatibility, but a production relay
  configuration must install a deny-by-default authorization callback.

## Remaining work

- [ ] Add bounded asynchronous DNS resolution for authorized TCP_OPEN requests.
- [ ] Pin the selected authorized numeric address for nonblocking connect.
- [ ] Add TCP channel lifecycle, bidirectional forwarding, half-close and quotas.
- [ ] Add per-user/per-peer destination policy configuration and operational CLI.

The Local Simulator remains independent and offline.
