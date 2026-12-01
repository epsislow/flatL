# FLEditor Independent TCP/UDP Transport Policy

## Decision

The browser-local virtual network and Remote Tunnel are independent transports.
Enabling, disabling or disconnecting Remote Tunnel must not mutate or stop the
local simulator. The same applies in reverse: disabling local TCP/UDP must not
change the remote session.

## User configuration

- Remote Tunnel has a separate enabled flag and independent TCP/UDP availability
  toggles.
- TCP and UDP have separate exact hostname/IP + inclusive port-range rule sets.
- Each rule explicitly selects `local` or `remote` transport.
- Unmatched destinations use a configurable default transport (`local` or
  `remote`).
- If the selected transport is unavailable, fallback is one of `strict`,
  `local` or `remote`.
- Fallback is only an open-time decision. An established stream/datagram socket
  is never migrated, replayed or silently reconnected on another transport.
- Existing TCP rules without an explicit transport retain their previous
  meaning (`remote`) when loaded from older settings.

## Availability decision

The pure `FleditorTheme.resolveNetworkRoute()` helper accepts protocol, host,
port, local simulator preferences, remote preferences and authenticated remote
connection status. It returns `local`, `remote` or `unavailable`, with a reason,
matched rule and fallback marker. Unsupported protocols are rejected.

A remote route is available only when Remote Tunnel is enabled, the matching
protocol is enabled, and the FLT1 client is authenticated. Local availability
requires the simulator and matching local protocol to be enabled.

## Current implementation boundary — archive 519

- Persist and validate independent Remote Tunnel enable/TCP/UDP settings.
- Add TCP and UDP route editors with exact host/IP matching, inclusive port
  ranges and explicit Local/Remote actions.
- Add default transport and Strict/Local/Remote fallback settings.
- Add deterministic policy tests for matching, defaults, disabled transports,
  strict failure and fallback selection.
- Keep runtime socket forwarding separate; the next phase wires the policy into
  TCP connect and UDP bind/send operations and carries traffic over FLT1.

## Safety and compatibility

No wildcard or suffix matching is supported. A remote route never silently
falls back unless the user explicitly selects a fallback policy. Fallback must
not occur after a connection has been established or after application data
has been transferred. Remote relay destination allowlists remain an independent
server-side security boundary.
