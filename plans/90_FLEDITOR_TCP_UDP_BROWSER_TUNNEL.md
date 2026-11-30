# FLEditor TCP/UDP browser tunnel — architecture and implementation roadmap

## Status

**Phase 0 complete (archive 470); gateway implementation not started.** The
native runtime/task-bridge/event audit and backend contract are recorded in
[plan 91](91_SOCKET_BACKEND_CONTRACT.md). This plan follows the native TCP/UDP
runtime work and UDP/reactor fairness checks in archives 467–470. The tunnel
must not assume that FLEditor has a server-side component.

## Problem and browser boundary

FLEditor is a static browser application. It runs the FlatL compiler/runtime in
WASM and has no application server. Browser JavaScript cannot create arbitrary
TCP sockets, bind public TCP/UDP ports, or use raw UDP sockets. The existing
browser WebSocket support is therefore the available network path from WASM to
an external service.

Native FlatL builds continue to use native TCP/UDP transports directly. Browser
WASM gains an alternate backend that reaches real network sockets through an
independent gateway. The gateway is not part of FLEditor and must be reusable
by other FlatL WASM hosts.

## Agreed architecture

```text
FlatL program
    |
FlatRuntime socket API and event contract
    |
Socket backend selection
    |------------------------------|
Native backend                 Browser tunnel backend
POSIX / Winsock                WebSocket client in browser
    |                              |
Real TCP and UDP sockets       TLS WebSocket connection
                                   |
                         FlatL Tunnel Gateway (standalone)
                                   |
                           Real TCP and UDP sockets
                                   |
                             External network
```

The tunnel's internal WebSocket connection is infrastructure. It must remain
separate from application-level `sockets.wsConnect()` sockets, their IDs,
registries and events. The tunnel has its own connection/session and channel-ID
space. Both backends should map transport activity into the existing FlatRuntime
socket event model wherever the semantics are compatible.

### Components

1. **Socket backend contract** — internal runtime interface for create/bind,
   connect, send, close, readiness and event delivery. Native POSIX/Winsock
   remains the default native implementation. Browser WASM selects the tunnel
   adapter when configured.
2. **Browser tunnel adapter** — browser WebSocket client integrated with the
   existing WASM WebSocket event bridge / runtime event publication path. It
   multiplexes multiple logical TCP/UDP sockets over one gateway session.
3. **FlatL Tunnel Gateway** — standalone native service, independently built,
   configured and deployed. It authenticates sessions, creates permitted native
   sockets, forwards frames and enforces resource/policy limits. It can run on a
   user's machine, a private server, a container or a hosted machine.
4. **FLEditor Settings** — browser-side preferences and diagnostics only. It
   configures the gateway endpoint and per-transport policy; it does not host,
   proxy or implement the gateway.

## Transport semantics

### TCP client

- FlatL requests a logical outbound connection with host, port and timeout.
- The gateway performs DNS resolution and opens the real TCP connection.
- `open`, byte-stream `receive`, write/half-close, error and close are mapped to
  the existing TCP event contract.
- Partial TCP writes, ordering, bounded output queues and backpressure must be
  preserved. The browser adapter must not report `open` before the gateway
  confirms the native connection.

### TCP server / reverse listener

- A browser cannot bind a public TCP port. `tcpListen()` in tunnel mode asks
  the gateway to create a listener on an explicitly permitted gateway host/port.
- The gateway accepts external TCP peers and announces logical peer IDs over
  the WebSocket session. Each accepted peer is a channel; byte streams are
  forwarded in both directions.
- Listener and peer close/error events follow the native runtime ordering and
  cleanup contract. Gateway-side port allocation and exposure must be explicit;
  no implicit public listener is allowed.

### UDP client

- FlatL sends one logical datagram with destination host/port and payload.
- The gateway performs native UDP send/receive and returns one response
  datagram per tunnel datagram event, including sender metadata and empty
  payloads.
- Datagram boundaries, maximum payload validation, per-socket queue bounds,
  truncation reporting and error events must match the FlatL UDP API contract.

### UDP server / reverse binding

- `udpBind()` in tunnel mode requests an explicitly allowed gateway-side UDP
  bind. Incoming native datagrams are relayed to the browser with source
  address/port metadata; replies are sent to the selected peer.
- Peer identity and datagram destination metadata must be explicit in the
  protocol. Do not infer a peer from a global or most-recent sender slot.

### Important UDP limitation

UDP carried inside WebSocket is **not end-to-end native UDP**. WebSocket runs
on TCP, so tunnel delivery is reliable and ordered at the WebSocket layer and
can experience TCP head-of-line blocking. The adapter can preserve datagram
boundaries and FlatL API shape, but cannot preserve UDP's loss, reordering,
latency or congestion characteristics. This difference must be documented and
visible in Settings/help. Native builds remain the choice when true UDP
semantics are required.

## Tunnel protocol requirements

- One authenticated WebSocket session multiplexes multiple logical channels;
  do not create one WebSocket connection per FlatL socket.
- Binary framing with protocol version, frame type, channel ID, payload length
  and operation-specific metadata. Initial frame families: session/auth,
  TCP open/opened/data/half-close/close, TCP listener create/created/accepted,
  UDP bind/bound/datagram/close, and structured error.
- TCP data frames carry arbitrary byte chunks; UDP datagram frames carry exactly
  one datagram and its destination/source metadata.
- Validate lengths before allocation; define maximum frame/datagram sizes;
  reject unknown versions/types and malformed channel transitions.
- Bound every queue: session output, per-TCP-channel output, UDP pending
  datagrams, accepted inbound peers and gateway-side socket buffers.
- Define flow-control/backpressure signals, connect/bind deadlines, idle
  timeouts, heartbeat/ping, session disconnect behavior and cleanup semantics.
- A dropped WebSocket session closes all logical channels deterministically;
  reconnect does not silently resurrect old sockets. Reconnect is a new
  session unless a future protocol version explicitly specifies resumption.
- Channel IDs are scoped to a session, never reused while active, and stale
  frames for closed channels are ignored or rejected without affecting others.

## Security and operational requirements

The gateway is a network proxy and must not become an open proxy.

- TLS (`wss://`) for non-loopback deployments; loopback `ws://` may be allowed
  for local development with a clear warning.
- Session authentication with short-lived credentials or an explicit token
  exchange. Do not persist long-lived secrets in browser `localStorage`.
- Destination host/IP and port allowlists for outbound TCP/UDP; separate
  permissions for inbound TCP listeners and UDP binds.
- Explicit bind-address/port exposure policy; no `0.0.0.0` public listener by
  default without an intentional gateway configuration.
- Per-session and global limits for concurrent TCP channels, listeners, UDP
  sockets, datagram size, queued bytes/items, connection rate and bandwidth.
- DNS rebinding/private-network policy: validate resolved addresses against
  configured policy, not only the original hostname. Make private/LAN access a
  deliberate gateway setting.
- Structured logs and counters without logging payloads or credentials by
  default. Clear shutdown and stale-session cleanup.

## FLEditor Settings proposal

Add a **Networking** section to the existing Settings modal. The settings are
browser preferences; they do not start a server inside FLEditor.

### Tunnel connection

- Simulator tunnel: ON/OFF (master switch; default OFF).
- Gateway WebSocket URL (`ws://` for loopback development, `wss://` otherwise).
- Connect timeout and optional reconnect policy.
- Connect / Disconnect action and status: Disconnected, Connecting, Connected,
  Reconnecting, Error.
- Session diagnostics: active TCP channels, TCP listeners, UDP sockets,
  queued bytes/datagrams and last gateway error.

### TCP

- TCP tunnel: ON/OFF.
- Outbound client permission: ON/OFF.
- Inbound listener permission: ON/OFF.
- Per-session maximum connections, send-queue limit and idle timeout.
- Allowed destination hosts/ports and allowed listener ports are primarily
  gateway-enforced; the UI may expose a local profile/editor for the policy but
  cannot be treated as the security boundary.

### UDP

- UDP tunnel: ON/OFF.
- Outbound datagram permission: ON/OFF.
- Inbound UDP bind permission: ON/OFF.
- Maximum datagram size, pending datagram count/bytes and rate limit.
- Explicit notice that tunneled UDP is datagram-shaped traffic over TCP/WebSocket
  and is not equivalent to native UDP.

Preferences may follow the existing FLEditor settings/localStorage pattern.
Authentication secrets must be session-only by default and excluded from
Reset All Settings diagnostics/logging. If a future remember-token option is
ever added, it needs an explicit security decision and must not be enabled by
default.

## Phased implementation roadmap

### Phase 0 — backend and event-contract audit

- [x] Map current TCP/UDP runtime registry, callbacks, native dispatch and WASM
  build exclusions.
- [x] Define the internal backend boundary without changing public FlatL
  sockets API or native behavior.
- [x] Specify the split between transport-local FlatL handles, runtime-wide
  source IDs and session-scoped tunnel channel IDs.
- [x] Specify capability and disconnected-gateway behavior.
- [x] Record event payloads, ordering, backpressure and teardown rules.
- [ ] Implement the backend interface and lifecycle/design tests alongside the
  first real transport integration; avoid introducing an unused vtable.

**Exit:** written contract complete in plan 91. Backend implementation is staged
with the first gateway transport integration.

### Phase 1 — gateway skeleton and protocol

#### Phase 1A — versioned frame codec (archive 472)

- [x] Define the fixed 16-byte `FLT1` header, network byte order, version/type,
  reserved flags, channel ID and exact payload length.
- [x] Assign initial control, TCP, UDP, flow-control and error frame type IDs.
- [x] Implement allocation-free C encode/decode with a 1 MiB absolute frame
  payload ceiling and strict rejection of malformed/unknown frames.
- [x] Add `flvm#141` for binary-safe round trips, empty payloads, invalid headers,
  unsupported versions/types, reserved flags, length mismatches and oversize.
- [x] Document the implemented wire header and explicitly mark operation payload
  schemas/authentication/session logic as not yet implemented.

#### Phase 1B — gateway session and standalone process (next)

- [ ] Define operation-specific payload schemas and version negotiation.
- [ ] Implement authentication before any channel operation, with constant-time
  credential comparison and loopback-only plaintext development mode.
- [ ] Implement session and per-channel state machines, stale-channel rejection,
  heartbeat, structured errors and deterministic session teardown.
- [ ] Add a standalone gateway executable/configuration and clean shutdown using
  the existing native WebSocket server transport primitives.
- [ ] Add two independent client sessions and lifecycle/security tests.
- [ ] Add local-only development mode and safe default allowlists.

**Exit:** two independent test clients can establish authenticated sessions,
exchange control frames and close cleanly; no TCP/UDP forwarding yet.

### Phase 2 — TCP outbound client tunnel

- [ ] Implement gateway TCP connect, DNS policy, connect deadline and byte
  forwarding.
- [ ] Implement browser WASM TCP backend and map `open`/`receive`/`error`/`close`.
- [ ] Preserve partial writes, bounded queues, backpressure and half-close.
- [ ] Add gateway-native and browser/WASM end-to-end echo tests.

**Exit:** a FlatL program in FLEditor can act as a TCP client to a permitted
external service using the existing TCP API/event shape.

### Phase 3 — TCP inbound listener tunnel

- [ ] Add explicitly configured gateway listener allocation and accepted-peer
  channel announcements.
- [ ] Map listener, accepted peer and source IDs into the FlatRuntime TCP model.
- [ ] Implement multiple inbound clients, peer isolation, close races and
  listener shutdown.
- [ ] Add E2E tests with a native external TCP client and two browser sessions.

**Exit:** external native TCP clients can connect to a FlatL listener hosted
through the gateway, with no server component in FLEditor.

### Phase 4 — UDP outbound datagram tunnel

- [ ] Implement gateway UDP socket lifecycle and one-frame-per-datagram relay.
- [ ] Preserve empty datagrams, sender metadata, payload boundaries, queue
  bounds and truncation/error reporting.
- [ ] Document TCP/WebSocket delivery differences and test behavior under
  delayed/backpressured WebSocket writes.
- [ ] Add E2E tests against a native UDP echo peer.

**Exit:** FlatL browser programs can exchange datagrams with permitted UDP
services while the semantic limitation is explicit.

### Phase 5 — UDP inbound bind tunnel

- [ ] Implement gateway-side UDP bind and peer-address-aware replies.
- [ ] Validate simultaneous peers, repeated datagrams, empty payloads, socket
  close and session loss.
- [ ] Add E2E tests with native UDP clients and multiple browser sessions.

**Exit:** a FlatL browser program can receive UDP datagrams on a gateway-bound
port and reply to the correct remote peer.

### Phase 6 — FLEditor Networking Settings and diagnostics

- [ ] Add Networking navigation and controls to the Settings modal.
- [ ] Persist non-secret preferences; keep credentials session-only.
- [ ] Add connection lifecycle/status and per-transport enable switches.
- [ ] Ensure Reset All Settings clears networking preferences but does not
  silently preserve or expose credentials.
- [ ] Add browser UI smoke tests and document local gateway setup.

**Exit:** users can configure and inspect the tunnel without a FLEditor backend.

### Phase 7 — hardening and compatibility matrix

- [ ] Run repeated connect/disconnect, socket churn, gateway restart and browser
  reload tests.
- [ ] Run ASan/UBSan and focused TSan on gateway/native runtime code where
  supported.
- [ ] Test Chromium/Firefox browser behavior and native Linux/Windows gateway
  builds; document unsupported platforms.
- [ ] Verify default native TCP/UDP behavior and existing WebSocket API remain
  unchanged when tunnel mode is OFF.

**Exit:** documented compatibility/security matrix and no regressions in native
socket or application WebSocket behavior.

## Non-goals for the first implementation

- No server-side FLEditor application or hosted mandatory service.
- No direct browser raw TCP/UDP support claim.
- No transparent UDP-equivalence claim over WebSocket.
- No public/open relay by default, automatic port forwarding or UPnP.
- No automatic restoration of logical sockets after browser reload or tunnel
  reconnect.
- No multiplexing of application WebSocket sockets through the internal
  tunnel session.

## Acceptance criteria for the complete feature

- The same FlatL TCP/UDP API and event lifecycle can be used in native builds
  and FLEditor WASM where the selected backend supports the operation.
- FLEditor remains static/browser-only; the gateway is a separate deployable
  service.
- TCP client and server/reverse-listener paths work with multiple simultaneous
  channels and bounded memory.
- UDP client and server/bind paths preserve datagram boundaries and metadata,
  while documenting the WebSocket/TCP delivery limitation.
- Gateway authentication, allowlists, quotas and session cleanup are tested.
- Existing native socket tests, WebSocket tests and FLEditor WASM tests pass
  with tunnel disabled.
