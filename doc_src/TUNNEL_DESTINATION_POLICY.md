# Remote Tunnel destination authorization policy

Archive 494 adds an explicit destination-policy primitive and a relay gate for
`TCP_OPEN`. Authentication and destination authorization are separate: a valid
FLT1 AUTH does not grant access to arbitrary network destinations.

## Exact hostname and port allowlists

Create a `FlatTunnelDestinationPolicy` from `FlatTunnelDestinationPolicyConfig`.
The policy copies the supplied rules, so the caller may release its input arrays
and strings after creation. Host rules are exact DNS names, ASCII
case-insensitive, and ignore one trailing dot. Wildcards and suffix matching
are deliberately unsupported. Port rules are inclusive ranges; an empty host
or port allowlist denies all corresponding requests.

`flat_tunnel_destination_policy_check_host()` validates the requested host and
port. A DNS name must match an exact allowlist entry. Numeric IP literals are
denied unless `allow_ip_literals` is enabled, and then still pass the address
classification policy. The default configuration denies private, loopback,
link-local, unspecified, multicast, documentation and reserved destinations.
Private, loopback and link-local exceptions have separate explicit switches;
reserved, documentation and multicast ranges remain denied.

## DNS and rebinding boundary

The host must resolve a permitted DNS name asynchronously, then call
`flat_tunnel_destination_policy_check_address()` for every resolved candidate
before opening a socket. The actual TCP connect must use the exact checked
numeric `FlatTcpAddress`; do not resolve the hostname again after validation.
If a DNS answer set contains a disallowed address, the host should reject that
candidate and must never connect to it. This prevents a second DNS lookup from
silently changing the destination between authorization and connect.

The policy helper does not perform DNS, open sockets, or connect to a hostname.
The asynchronous resolver and pinned-address TCP forwarding path are the next
implementation stage.

## Relay integration

`FlatTunnelWsRelayCallbacks.authorize_tcp_open` is an optional gate invoked only
after successful FLT1 authentication and before `on_peer_message`. Return zero
to permit dispatch. A nonzero result causes a `TCP_OPENED` response with
nonzero status and a bounded diagnostic, and the request is not forwarded to
the host callback. The relay does not silently authorize destinations when a
policy callback is configured to deny them.

Hosts should wire this callback to `flat_tunnel_destination_policy_check_host`
and must additionally check every resolved numeric address before connecting.
The callback is serialized with relay polling and must not re-enter relay APIs.

## Validation

`flvm#157` covers exact hostname matching, trailing-dot/case normalization,
port ranges, public IPv4/IPv6, RFC1918/ULA, loopback, link-local, IPv4-mapped
IPv6, multicast, unspecified, documentation/reserved ranges and explicit
exceptions. `flvm#156` verifies that the relay denies a configured TCP_OPEN
before operation dispatch while another authenticated peer continues working.

This archive does not yet implement destination DNS resolution or TCP
forwarding. UDP forwarding, WINDOW_UPDATE credit accounting and relay service
configuration remain separate work. The offline Local Simulator is unchanged.
