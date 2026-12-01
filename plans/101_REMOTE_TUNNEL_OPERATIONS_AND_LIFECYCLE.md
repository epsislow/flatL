# 101 — Remote Tunnel Operations and Lifecycle Contract

## Goal

Make the optional remote WebSocket tunnel operable by both ordinary FLEditor
users and relay operators. The feature is incomplete until the repository
contains exact start/stop/configuration instructions matching the shipped
client and relay interfaces.

## Product boundary

- Local Simulator remains the default, offline, same-tab/module in-memory
  network. It never requires the relay.
- Remote Tunnel is opt-in and connects a FLEditor WASM client to a hosted or
  self-hosted relay/peer.
- Client Connect/Disconnect and relay service start/stop are separate
  lifecycle operations.
- Application `sockets.wsConnect()` remains separate from the internal tunnel
  WebSocket.

## Required FLEditor controls

Settings → Networking → Remote Tunnel:

- enabled toggle;
- `wss://` endpoint (allow `ws://` only for explicit loopback development);
- network/tenant identifier when supported by relay;
- session-only access-token entry (never persist in localStorage/project/export);
- bounded connect timeout;
- reconnect Off by default, or bounded exponential backoff;
- Connect and Disconnect actions;
- status: Disabled, Disconnected, Connecting, Authenticating, Connected,
  Reconnecting, Disconnecting, Error;
- endpoint and sanitized last-error/status detail, never token material.

Tunnel disconnection must not disable or destroy the local simulator.

## Required relay operator interface

The native relay service must eventually provide:

- foreground/development mode;
- validated configuration check;
- explicit listen/bind and TLS/reverse-proxy settings;
- auth verifier/provider configuration;
- network/tenant isolation;
- destination and port allowlists;
- session/channel/queue/rate/timeout limits;
- health/readiness reporting;
- graceful stop and service-manager/container deployment guidance;
- exact executable name, CLI flags, config schema and examples documented
  from the actual implementation (never guessed ahead of time).

## Lifecycle invariants

1. HELLO/version negotiation and AUTH complete before channel operations.
2. Disconnect prevents new opens, closes all mapped channels/sockets, clears
   session IDs and fails pending operations.
3. WebSocket loss invalidates all channels. Reconnect creates a fresh session;
   old TCP streams, UDP bindings and listeners are never resurrected.
4. Graceful relay stop stops admission, closes sessions/channels/sockets and
   exits after bounded cleanup.
5. Local simulator continues to work independently of relay availability.
6. All queues and resources remain bounded; backpressure is explicit.
7. UDP tunnel traffic is datagram-framed at the FlatL boundary but travels over
   TCP/WebSocket and therefore has head-of-line blocking/reliable ordering.

## Security gates

- `wss://` except loopback-only development;
- authentication before channel creation;
- token never stored in localStorage or logged;
- Origin policy and per-operation authorization;
- destination allowlists and post-DNS resolved-IP checks;
- bounded frame/channel/session/memory/rate/time resources;
- no unrestricted open-proxy mode.

## Documentation acceptance criteria

Before declaring the tunnel usable, documentation must include:

- exact FLEditor Connect/Disconnect workflow and each setting;
- exact relay install/build/start/stop/restart commands;
- complete example relay configuration with every field explained;
- hosted-relay configuration workflow;
- TLS, authentication and secret-rotation guidance;
- graceful and forced shutdown behavior;
- reconnect semantics and the fact that old channels are not restored;
- firewall/reverse-proxy requirements;
- troubleshooting table and health/status interpretation;
- a clear statement that Local Simulator does not need the relay.

## Current status — archive 486

This plan is a design/operations contract only. Archive 485 contains the FLT1
frame codec and FlatTunnelSession state primitive (`flvm#141`/`#142`), but no
WebSocket tunnel client, relay service, CLI, configuration schema or FLEditor
remote controls. Therefore no real start/stop command can be documented yet.
The current user-facing operational guide is
`doc_src/REMOTE_TUNNEL_OPERATIONS.md`; it explicitly separates the future
workflow from currently available functionality.

## Implementation sequence

1. Finalize operation payload schemas, authorization and destination policy.
2. Implement WebSocket transport adapter and bounded session I/O.
3. Implement native relay service, CLI, config validation and health reporting.
4. Implement FLEditor client settings, Connect/Disconnect and sanitized status.
5. Add lifecycle, auth, reconnect, resource-limit and security tests.
6. Replace provisional operational guidance with exact tested commands and
   full hosted/self-hosted deployment examples.
7. Validate browser-to-browser and browser-to-native TCP/UDP use.


## Status update — archive 512

The native standalone relay is now implemented as `bin/flat-tunnel-relay`
on POSIX. Build with `make flat-tunnel-relay`; validate with
`bin/flat-tunnel-relay --config FILE --check-config`; run in the foreground
with `bin/flat-tunnel-relay --config FILE`. The current config schema and
security boundary are documented in
`doc_src/REMOTE_TUNNEL_RELAY_SERVICE.md`. The service composes the existing
WebSocket relay, TCP bridge and destination policy, supports optional TCP
listeners and UDP/DNS, uses a shared constant-time-checked token, and shuts
down on SIGINT/SIGTERM. SIGUSR1 prints sanitized resource statistics.

Remaining: built-in TLS, tenant-aware auth/provider and token rotation, HTTP
health endpoint, Windows service integration, and FLEditor Remote Tunnel
settings/Connect/Disconnect. The service is plain WebSocket and must remain
behind a trusted TLS-terminating reverse proxy outside loopback development.
The Local Simulator remains independent. See Plan 122.
