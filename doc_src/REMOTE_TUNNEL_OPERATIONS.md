# Remote Tunnel — Operations, Configuration and Lifecycle

> **Implementation status in archive 485:** the remote tunnel is not yet a
> runnable feature. The repository currently contains the `FLT1` frame codec
> and the `FlatTunnelSession` / channel-lifecycle primitives only. There is no
> WebSocket tunnel client, relay listener/forwarder, FLEditor Connect/Disconnect
> control, relay configuration parser, or relay executable. Consequently,
> there is no real command or setting that can start or stop a remote tunnel
> today. This document defines the operator workflow and safety contract that
> the implementation must satisfy; it must not be read as instructions for a
> currently available command.

This document is deliberately operational: it describes who starts which
component, where connection settings belong, what stop means, how credentials
are handled, and how failures should be diagnosed. The local virtual-network
simulator remains independent and fully usable without any remote relay.

## 1. Two separate networking modes

| Mode | What runs | External service required? | Intended use |
|---|---|---:|---|
| **Local Simulator** | In-memory `FlatVirtualNet` inside the FLEditor WASM module | No | Offline development, examples, deterministic local TCP/UDP tests |
| **Remote Tunnel** | FLEditor tunnel client plus a remote relay/peer | Yes | Connect virtual endpoints across browser tabs, browsers, machines or a native peer |

Turning the remote tunnel off must never turn off the local simulator. If the
remote connection is unavailable, the user can still select Local Simulator
and run programs that communicate inside the same virtual network.

A tunnel is not the same as the application's `sockets.wsConnect()` API. The
transport WebSocket is private runtime infrastructure; it must not appear as a
FlatL application socket or consume an application socket source ID.

## 2. Who starts and stops what

There are two independently managed sides.

### FLEditor side

The planned controls live in **Settings → Networking → Remote Tunnel**:

1. Enable **Remote Tunnel**.
2. Select or enter the relay endpoint (`wss://...`).
3. Select the relay/network namespace supplied by the relay operator, if the
   deployment uses named networks.
4. Enter or paste the access token when connecting. The token is a secret and
   is not a normal persistent preference.
5. Press **Connect** and wait for an authenticated/connected status.
6. Run FlatL programs using the existing `sockets.tcp*` and `sockets.udp*`
   APIs. The remote adapter routes only the endpoints and operations authorized
   by the relay.
7. Press **Disconnect** to stop using the remote tunnel. The local simulator
   remains available if enabled.

**Connect** is the FLEditor-side start action; **Disconnect** is its stop
 action. Closing the editor tab also closes its WebSocket session, but users
 should use Disconnect for an orderly shutdown when possible.

The UI must show at least: Disabled, Disconnected, Connecting, Authenticating,
Connected, Reconnecting (only if enabled), Disconnecting and Error. It must
also show the selected endpoint and a concise last-error message without ever
showing the token.

### Relay/operator side

The relay is a separate service, not part of the static FLEditor page. Its
operator is responsible for provisioning it and keeping it available.

The intended deployment choices are:

- **Hosted relay:** the provider runs and operates the service. The FLEditor
  user only configures the supplied `wss://` endpoint, network/tenant identifier
  if required, and their credential.
- **Self-hosted relay:** an advanced user or organization runs the native relay
  service on infrastructure they control. The service is started and stopped
  with that host's service manager or container orchestrator. The final FlatL
  relay executable name, command-line flags and configuration-file schema are
  intentionally **not specified yet** because the relay executable does not
  exist in archive 485. Do not copy or rely on guessed commands.

When implemented, the relay must provide a documented foreground mode for
local development, a validated configuration check, a health/readiness signal,
and graceful service shutdown. Production deployments should use a service
manager (for example systemd or a container orchestrator) rather than keeping
an interactive shell open.

## 3. Configuration contract

Configuration is split between the browser client and the relay. The browser
must not be allowed to choose arbitrary relay-side forwarding destinations
unless the authenticated relay policy explicitly permits them.

### FLEditor client settings

| Setting | Purpose | Persistence rule |
|---|---|---|
| Remote Tunnel enabled | Allows the client to attempt a remote connection | Persistent boolean preference |
| Relay endpoint | WebSocket URL of the relay | Persistent, non-secret URL |
| Network / tenant name | Selects an isolated virtual network, when supported | Persistent identifier; authorization is still server-side |
| Access token | Authenticates the user/session | Session-only input; never store in `localStorage`, project files or logs |
| Connect timeout | Bounds handshake time | Persistent bounded numeric preference |
| Reconnect policy | Off or bounded retry with backoff | Persistent preference; default Off until explicitly enabled |

The client must reject non-secure `ws://` endpoints except an explicit
loopback-only development mode. Production and non-loopback deployments use
`wss://`.

### Relay service settings

The relay configuration must cover the following policy and resource controls
before forwarding is enabled:

| Setting | Required behavior |
|---|---|
| Listen/bind address | Explicit interface and port; do not bind publicly by accident |
| TLS / reverse-proxy mode | Secure WebSocket termination and trusted proxy configuration |
| Authentication provider | Token verifier or external identity integration; no plaintext token logging |
| Network/tenant isolation | Prevent channels from crossing tenant/network boundaries |
| Allowed operations and destinations | Explicit TCP/UDP policy, destination/port allowlists and private/link-local address policy |
| Session and channel limits | Bound concurrent sessions and channels per session |
| Queue budgets | Bound outbound/inbound bytes, datagram counts and aggregate memory |
| Timeouts and heartbeat | Expire idle sessions and detect dead peers |
| Rate limits | Bound connect attempts, datagrams, stream throughput and control frames |
| Logging | Record lifecycle/diagnostics while redacting tokens and payload secrets |

No open-proxy behavior is allowed. A relay that can reach real native TCP/UDP
endpoints must enforce destination policy after DNS resolution as well as
before it, to prevent DNS rebinding or access to loopback, link-local and
private infrastructure unless explicitly authorized by the operator.

## 4. Start, stop and reconnect semantics

### Starting a client connection

The expected sequence is:

1. FLEditor opens one internal WebSocket connection to the configured relay.
2. Client and relay negotiate the `FLT1` protocol version using HELLO.
3. The client authenticates using AUTH; the relay returns AUTH_OK or a
   structured error.
4. Only after authentication may TCP/UDP channel operations be sent.
5. The client exposes Connected status only after the handshake succeeds.

The current `FlatTunnelSession` primitive implements version negotiation,
authentication state transitions, a three-failure lockout and bounded channel
registry. The WebSocket transport, response serialization and relay policy are
not implemented yet.

### Stopping a client connection

Disconnect must be an orderly session close:

- reject new channel opens immediately;
- stop accepting new application writes for remote channels;
- send channel close / listener stop operations where the transport is still
  usable;
- close all TCP and UDP channel mappings on both sides;
- fail pending operations with a clear disconnected/closed error;
- close the WebSocket and clear session/channel IDs;
- retain no stale channel that could be reused by a later connection.

If the WebSocket is already broken, local teardown still runs and all remote
handles are treated as lost. The local in-memory simulator is not destroyed by
Disconnect.

### Unexpected loss and reconnect

A lost WebSocket invalidates the entire remote session. Reconnect creates a
new session with new channel IDs. **Existing TCP streams, UDP bindings and
listeners are never silently resurrected.** Programs receive close/error
notifications for the old handles and must explicitly create new sockets.

Automatic reconnect is optional and defaults to Off. If enabled, it uses
bounded exponential backoff and applies only to the session connection; it
does not replay arbitrary application payloads or recreate old channels.

### Stopping the relay service

A graceful relay shutdown must:

1. stop accepting new WebSocket sessions;
2. notify connected clients that the service is shutting down when possible;
3. close all channels and native sockets owned by those sessions;
4. flush bounded lifecycle logs/metrics;
5. close WebSocket connections and exit.

An operator restart creates fresh sessions. No channel IDs or TCP stream state
survive a relay process restart. A forced process termination has the same
client-visible effect as an unexpected network loss.

## 5. TCP and UDP behavior over the tunnel

- TCP remains a byte stream. One `TCP_DATA` frame is a transport chunk, not an
  application message boundary. Application code must frame its own messages.
- TCP half-close must remain directional. A write-half shutdown does not
  prevent the opposite side from sending its response.
- UDP remains one datagram per tunnel frame, preserving datagram boundaries
  and zero-length datagrams at the FlatL API boundary.
- **UDP over WebSocket is not native UDP on the wire.** It is carried over the
  WebSocket's TCP connection and therefore inherits reliable ordered delivery,
  head-of-line blocking and TCP congestion behavior. It must not be marketed as
  preserving native UDP latency/loss semantics.
- Every stream/datagram path must have bounded queues and explicit backpressure.
  The relay must not acknowledge bytes/datagrams it has not accepted into its
  bounded forwarding queue.

## 6. Security and credential handling

- Require `wss://` outside explicit loopback development mode.
- Authenticate before opening any logical channel.
- Do not persist bearer tokens in browser `localStorage`, editor projects,
  exported settings or URLs/query strings.
- Never write tokens, AUTH payloads or application payloads to ordinary logs.
- Validate WebSocket Origin according to the deployment's browser policy.
- Enforce per-user/network authorization for every listen, connect, bind and
  send operation; authentication alone is not destination authorization.
- Bound frame size, per-channel queues, aggregate memory, channels, sessions,
  rate and lifetime.
- A session disconnect closes all channels and all native sockets it owns.
- Keep local simulator operation available even if tunnel authentication fails
  or the relay is offline.

## 7. Troubleshooting checklist

| Symptom | Checks |
|---|---|
| Connect button unavailable | Remote Tunnel enabled; simulator/protocol policy; WASM build includes tunnel client once that feature exists |
| WebSocket connection fails | Endpoint spelling, DNS, TLS certificate, reverse-proxy WebSocket upgrade and firewall |
| Authentication rejected | Token validity/expiry, relay identity provider, clock skew and server-side account/network permission |
| Connected but TCP open fails | Relay TCP policy, allowed destination/port, channel/session capacity and listener state |
| UDP send reports backpressure | Client and relay queue limits, rate limits and remote receive progress |
| Connection drops after idle | Heartbeat/idle timeout and reverse-proxy timeout configuration |
| Reconnect succeeds but old socket is closed | Expected behavior: reconnect creates a new session; recreate the FlatL socket explicitly |
| Local examples stop working after tunnel disconnect | Confirm Local Simulator is enabled; tunnel disconnect must not disable local mode |

## 8. Current implementation boundary

Available in the repository as of archive 492:

- `FLT1` v1 binary frame codec and strict control/TCP/UDP operation payload schemas;
- `FlatTunnelSession` HELLO/version negotiation, AUTH verifier callback,
  bounded channel lifecycle and authentication lockout;
- `FlatTunnelWsAdapter` client state machine and `FlatTunnelWsGateway` server
  handshake/operation state machine;
- native and browser client bindings, plus the native upgraded-peer binding;
- `FlatTunnelWsRelay`, an in-process native listener/peer manager with bounded
  active peers and pending HTTP upgrades, incremental WebSocket frame parsing,
  peer IDs, per-peer AUTH verification and lifecycle callbacks;
- C tests `flvm#141`–`#156`, including two real loopback clients, a deliberately
  incomplete HTTP Upgrade, split TCP writes within one WebSocket frame,
  authentication and peer-limit/shutdown coverage. The libcurl-backed native
  client portion of `flvm#154` may be skipped if libcurl lacks `ws`/`wss`.

Not available yet:

- standalone relay executable/service, CLI, configuration schema, health/status
  endpoint or tested operational start/stop commands;
- destination authorization policy and actual TCP/UDP destination forwarding;
- WINDOW_UPDATE send/receive credit accounting and bounded per-peer/aggregate
  outbound queues with write-readiness scheduling;
- heartbeat/reconnect timers and relay metrics;
- FLEditor Remote Tunnel settings and Connect/Disconnect controls.

The native relay peer manager is an in-process host component, not yet a
production service. Its native peer sends are synchronous and can block on a
slow peer; bounded outbound queue/backpressure handling is a prerequisite for
production use. The next implementation step is outbound queueing and
readiness-driven writes, then destination authorization and TCP forwarding,
followed by UDP forwarding and flow-credit accounting. Only after those
components exist should we add the relay executable/configuration and FLEditor
connection controls. The Local Simulator remains the primary offline network
and must not depend on the optional tunnel.

## 9. Native WebSocket binding — archive 490

The native client wrapper opens a real `ws://` or `wss://` connection, starts
HELLO, and processes one WebSocket event per `poll()` call. The native gateway
wrapper is created only after the host has accepted a TCP peer and completed
the RFC 6455 HTTP Upgrade; it owns that upgraded descriptor until destruction.
Both wrappers are serialized and preserve the application callback context.
See [Native Tunnel WebSocket Binding](TUNNEL_WEBSOCKET_NATIVE.md).

## Related documentation

- [Virtual Network](VIRTUAL_NETWORK.md) — offline in-memory simulator.
- [Tunnel Gateway Protocol](TUNNEL_GATEWAY_PROTOCOL.md) — FLT1 frame and session primitives.
- [FLEditor](FLEDITOR.md) — browser IDE build and operation.


## WebSocket protocol adapters status — archive 489

The repository now includes two transport-independent adapters:
`FlatTunnelWsAdapter` for the client and `FlatTunnelWsGateway` for the server
side. Together they perform HELLO / HELLO_ACK / AUTH / AUTH_OK, verify the
credential through a gateway callback, dispatch authenticated operations and
handle FLT1 PING/PONG. `flvm#153` exercises the paired adapters, including
accepted and rejected authentication and bidirectional operations. See
[Tunnel WebSocket Adapter](TUNNEL_WEBSOCKET_ADAPTER.md) and
[Tunnel WebSocket Gateway](TUNNEL_WEBSOCKET_GATEWAY.md).

This does **not** yet connect either adapter to FLEditor's browser WebSocket
client, the native WebSocket transport, or accepted native WebSocket peers. It
also does not provide a relay executable, TCP/UDP forwarding, flow-credit
accounting, executable start/stop commands, or Connect/Disconnect UI. The
operator workflow remains a design contract until those components and real
transport integration tests exist.

### Destination authorization boundary (archive 494)

Client authentication and destination authorization are independent. The
native relay exposes `authorize_tcp_open`, called after AUTH and before the
host receives a TCP_OPEN operation. Configure a deny-by-default exact hostname
and port allowlist. Private, loopback and link-local destinations are denied
unless separately enabled. The host must authorize resolved numeric IP
addresses and connect to the exact checked address; resolving the hostname a
second time after authorization would reintroduce DNS-rebinding risk. Current
archive 494 provides the policy helper and relay gate, not DNS resolution or
TCP forwarding yet.


### Asynchronous DNS resolver boundary (archive 495)

The native `FlatTunnelResolver` now performs bounded DNS work off the relay poll
thread, checks the hostname/port before enqueue, validates every returned
numeric IPv4/IPv6 address and delivers completions through caller-thread polling.
A mixed public/private DNS answer is rejected in full. The returned numeric
address is the one a future connector must use directly. The resolver is not
yet wired into relay `TCP_OPEN` and does not open sockets. OS `getaddrinfo()`
cannot be interrupted; cancellation discards its result and shutdown joins the
worker. The paired FLEditor TCP server/client sample is a local virtual-network
demo, not a Remote Tunnel connection.


## FLEditor execution cancellation

The FLEditor Run control becomes Stop while a program is active. Stop requests cooperative cancellation of the scheduler-owned root task and its child tasks. Cancellation is observed between scheduler quanta; pending terminal input is woken with the cancellation status. Browser execution cannot forcibly interrupt a synchronous native/WASM call that never yields to the browser event loop. The UI returns to idle after runtime cleanup completes.
