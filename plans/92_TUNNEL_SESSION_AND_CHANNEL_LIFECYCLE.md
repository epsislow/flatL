# Optional Remote Tunnel — Session and Channel Lifecycle

## Status after architecture pivot

The C `FlatTunnelSession` and `FLT1` frame codec implemented in archives
472–473 are retained as optional remote-relay protocol groundwork. They are
not the primary socket simulator, do not provide local virtual networking,
and do not imply that a standalone gateway executable is required or already
exists.

Local FLEditor WASM sockets must work through the in-memory virtual network
without HELLO/AUTH, a WebSocket, a relay or an external service. Only the
optional remote tunnel needs session negotiation and authentication.

## Existing primitives

- `include/flat_tunnel_protocol.h` / `src/tunnel/flat_tunnel_protocol.c`:
  allocation-free `FLT1` frame encode/decode, 16-byte header, version 1,
  big-endian fields, zero reserved flags and 1 MiB payload ceiling.
- `include/flat_tunnel_session.h` / `src/tunnel/flat_tunnel_session.c`:
  HELLO version negotiation, AUTH token validation, verifier callback,
  constant-time byte comparison, bounded channel registry and TCP half-close
  lifecycle.
- `flvm#141` and `flvm#142` cover codec and session primitive behavior.

## Deferred remote-relay work

Before these primitives are connected to a WebSocket transport, specify:

- whether the remote peer is another FlatRuntime/WASM instance or a native
  relay that can optionally reach real TCP/UDP endpoints;
- endpoint naming and virtual network namespace isolation;
- authentication provider and credential lifetime;
- operation payload schemas and authorization per endpoint/port;
- bounded stream/datagram queues and flow control;
- reconnect and stale-channel rules;
- two-browser and browser-to-native integration tests.

No standalone gateway server or local installation is in scope for the default
FLEditor simulator experience. Relay deployment remains optional and separate.


## Operational workflow and documentation contract

Archive 486 adds `doc_src/REMOTE_TUNNEL_OPERATIONS.md` and plan 101. They define the required separation between FLEditor Connect/Disconnect and relay service start/stop, hosted versus self-hosted relay configuration, token handling, graceful shutdown, reconnect semantics, security policy and troubleshooting. These are target behaviors, not currently available commands: the WebSocket client, relay executable, CLI/config schema and FLEditor remote controls are still unimplemented. Exact operational commands must be documented only after the actual relay interface is implemented and tested.
