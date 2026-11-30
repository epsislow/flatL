# FlatRuntime socket backend contract — Phase 0 audit

## Status

**Phase 0 audit and design contract complete (archive 470).** This is a
contract/specification checkpoint only. It does not add a backend vtable, alter
the native TCP/UDP registries, or enable TCP/UDP in browser WASM. The next
implementation phase is the standalone tunnel gateway and its wire protocol,
after the user confirms this contract.

## 1. Current implementation findings

### Public FlatL API and task bridge

The FlatL `sockets.tcp*` and `sockets.udp*` natives are not directly coupled to
POSIX/Winsock. `src/lib/mod_sockets.c` calls optional function pointers in
`FlatTaskNativeBridge` (`include/flat_task_native.h`). `src/common/flat_runtime.c`
installs those callbacks for native builds. This is already a useful host
boundary and should remain stable: the FlatL syntax and native-module contract
do not need to know whether a socket is native or tunneled.

The task bridge is not, however, a transport backend abstraction. Its current
TCP/UDP callbacks point directly to `flat_runtime_tcp_*()` and
`flat_runtime_udp_*()` functions.

### Native runtime ownership

- `FlatRuntimeTcp` in `src/common/flat_runtime_tcp.c` owns TCP listeners,
  connected/accepted peers, descriptors, resolver jobs/workers, connect timer,
  output buffers, receive retention and a dedicated `FlatIoService`.
- `FlatRuntimeUdp` in `src/common/flat_runtime_udp.c` owns UDP sockets,
  descriptors, resolver jobs/workers, pending datagrams, bounded send queues
  and a dedicated `FlatIoService`.
- The TCP and UDP registries have separate transport-local socket/listener ID
  spaces. Event source IDs are allocated separately through
  `flat_runtime_allocate_socket_source_id()` and therefore use the runtime-wide
  source namespace.
- Native registry creation is lazy. Runtime teardown destroys the registries
  and joins their I/O/resolver workers before releasing transport state.
- `FlatIoService` and the native descriptor reactor are not browser primitives
  and must not be made a dependency of the browser tunnel adapter.

### Browser WASM boundary

Browser WASM currently has no raw TCP/UDP backend:

- `flat_runtime_tcp_get()` and `flat_runtime_udp_get()` return `NULL` under
  `FLAT_WASM_BUILD`.
- The TCP/UDP task-bridge callback assignments and native callback wrappers in
  `flat_runtime.c` are compiled only for non-WASM builds. Consequently the
  optional TCP/UDP bridge slots remain unset in browser WASM and the FlatL
  natives report the existing runtime-capability failure.
- The browser WebSocket implementation in
  `src/fleditor_wasm/flat_ws_event_client_browser.c` is a separate adapter. It
  calls browser `WebSocket` APIs and publishes events into the shared runtime
  event broker. It does not provide raw TCP/UDP, and application WebSocket
  socket IDs/registries must not be reused for the tunnel's infrastructure
  connection.

This boundary is intentional and was previously protected by the WASM gate
regression. The tunnel must add a deliberate browser backend rather than
removing the existing compile-time/native-only guards around POSIX/Winsock
registries.

## 2. Existing event contract to preserve

All TCP/UDP event sources use `sourceKind = "socket"` and publish through
`flat_runtime_socket_event_publish()`. Source IDs must be allocated from the
runtime-wide source allocator; tunnel channel IDs are private protocol IDs and
must never be exposed as FlatL source IDs.

### TCP

| Event | Existing payload/ordering |
|---|---|
| `open` | `null`; a client peer opens after the gateway/native connect succeeds. An accepted peer's listener `connection` event precedes the peer's `open`. |
| `connection` | Listener source receives an object containing `transport`, `listenerId`, `socketId`, `sourceId`, and local/remote address and port metadata. |
| `receive` | `{transport: "tcp", data, eof}`. `data` is a binary-safe FlatL STRING; TCP is a byte stream, not message framed. `eof` reports read-side FIN independently of local full close. |
| `error` | `{transport: "tcp", operation, category, message}`. A failed connect publishes `error` then `close`. |
| `close` | `null`; terminal and explicit close behavior follows the existing registry lifecycle. |

TCP send is queued and nonblocking at the runtime boundary. A return of `1`
means bounded backpressure and that the bytes were not accepted; `0` means the
runtime accepted the bytes into its queue, not that the remote peer received
them. Partial underlying writes must retain and retry the exact unwritten
suffix. `tcpShutdownWrite()` sends a write-half close after already queued
bytes.

### UDP

| Event | Existing payload/ordering |
|---|---|
| `receive` | `{transport: "udp", data, remoteAddress, remotePort, localAddress, localPort}`; exactly one complete datagram per event, including a valid empty `data` string. |
| `error` | `{transport: "udp", operation, category, message}`. Resolver candidate failures are aggregated; transient candidate failures must not be published if a later candidate succeeds. |
| `close` | `null`. |

UDP bind is synchronous and does not currently publish an `open` event. UDP
send preserves datagram boundaries and has bounded pending-datagram queues.
Zero-length datagrams consume queue slots. The maximum portable payload is
65,507 bytes. Truncation consumes the datagram and publishes an error; partial
bytes are never reported as a successful receive. Receive-event publication
must preserve the existing pause/retry and bounded-queue behavior.

The shared event broker's ownership, subscription policy, `WAIT` backpressure,
`ERROR` overflow and consumer wakeup semantics remain authoritative. Backend
callbacks must never enter the FlatL VM directly; they publish events only.

## 3. Backend boundary decision

Keep three layers distinct:

1. **FlatL native/task bridge** — public language API and stable function-pointer
   contract in `FlatTaskNativeBridge`. No tunnel protocol details leak here.
2. **Runtime TCP/UDP facades and event contract** — own FlatL-visible logical
   IDs, source IDs, lifecycle ordering, validation and event publication. They
   translate between the public API and a selected transport implementation.
3. **Transport backends** — perform native descriptor I/O (POSIX/Winsock) or
   browser tunnel channel I/O (WebSocket). They do not execute FlatL code and
   do not allocate FlatL source IDs.

The first implementation should introduce an internal backend interface behind
the existing runtime TCP/UDP facades, not replace `FlatTaskNativeBridge` and not
rewrite `mod_sockets.c`. TCP and UDP retain separate typed operations because
stream and datagram semantics differ; a single untyped `send/receive` interface
would hide important behavior.

### Required operation families

The internal interface must cover the operations already required by the
runtime:

- TCP: connect, listen/create reverse listener, send bytes, shutdown write,
  close peer, stop listener, query peer/listener state, and asynchronous
  completion/accepted-peer/data/error/close callbacks.
- UDP: bind, send one datagram to a destination, close, query state, and
  asynchronous datagram/error/close callbacks.
- Both: initialize, report supported capabilities, begin shutdown, cancel or
  invalidate pending work, and destroy only after callbacks can no longer
  reference the runtime.

The native backend initially wraps the existing POSIX/Winsock implementation
without changing its behavior. The browser backend is selected only when the
runtime is built for browser WASM and tunnel configuration explicitly enables
it. It uses a single internal WebSocket session to the gateway and multiplexes
private channel IDs over that session.

### Identity and ownership mapping

- FlatL TCP peer/listener IDs and UDP socket IDs remain transport-local public
  handles as they are today; do not assume TCP and UDP numeric IDs are globally
  unique across registries.
- FlatL event source IDs remain runtime-wide and unique. Each logical listener,
  peer or UDP socket gets its own source ID according to the existing event
  model.
- Gateway channel IDs are scoped to one authenticated WebSocket session. A
  backend-owned mapping associates `(transport, logical handle)` with
  `(session, channel ID)`; the gateway ID is never returned to FlatL.
- A stale frame for a closed/replaced channel must not publish an event for a
  newly allocated FlatL handle. Session teardown invalidates all mappings
  before freeing runtime-owned records.
- The internal tunnel WebSocket has its own lifecycle and bookkeeping. It is
  not an application `wsConnect()` socket and must not consume application
  socket IDs or appear as a user socket event source.

## 4. Selection, failure and lifecycle rules

- Native POSIX/Winsock builds keep the native backend as the default and retain
  current behavior when tunnel configuration is absent or disabled.
- Browser WASM does not fall back to raw OS sockets; those APIs do not exist in
  the browser. With tunnel disabled or unavailable, TCP/UDP operations fail
  through a clear capability/configuration error.
- Once a browser runtime selects tunnel mode, a disconnected or failed gateway
  is an explicit transport failure. Do not silently switch transport or claim
  that a connect/bind succeeded.
- A connect/open event is published only after the gateway confirms the native
  TCP connection. A tunnel listener is considered created only after the
  gateway confirms its actual bind address/port. A UDP bind similarly reports
  the gateway-assigned bound port, not a browser-local port.
- A WebSocket session loss closes all logical tunnel channels deterministically
  and publishes the appropriate terminal lifecycle. Reconnection creates a
  fresh session; existing logical sockets are not transparently resurrected.
- Backend shutdown must stop accepting new work, prevent new callbacks,
  invalidate mappings, close channels, and join/drain any native workers before
  runtime destruction completes.

## 5. Event-loop integration

The browser backend must use the existing browser WebSocket event adapter's
proven pattern: JavaScript callbacks copy bytes into WASM memory only for the
duration of the bridge call, call a narrow C event entry point, and let the C
side publish into the runtime event broker. The callback must not invoke a VM
or run task handlers synchronously.

The gateway adapter must account for browser callback reentrancy and
single-threaded WASM execution. Outbound frames need bounded queues and must
respect `WebSocket.bufferedAmount` (or an equivalent explicit high-water/low-water
policy). A successful JavaScript `send()` only means the browser accepted the
frame into its local WebSocket queue; it is not proof that the gateway or remote
socket received it.

Native and browser backends must preserve the existing event broker ownership
and backpressure rules. TCP receive backpressure must stop/limit further reads
or retain a bounded chunk; UDP must retain/drop only according to an explicit
bounded datagram policy and report failures rather than silently presenting a
partial datagram.

## 6. Capability model

The backend reports capabilities independently for:

- TCP outbound connect;
- TCP inbound/reverse listener;
- UDP outbound datagram send/receive;
- UDP inbound gateway bind/reply;
- half-close and peer-state inspection where applicable.

The first browser tunnel implementation may expose all four transport paths,
but configuration and gateway policy can disable any subset. The language API
must fail synchronously when an operation is unsupported or disabled. An
asynchronous network failure after accepted setup is delivered through the
existing socket event source.

## 7. Phase 0 exit criteria

- [x] Map native TCP/UDP registry ownership, callback bridge and event paths.
- [x] Confirm browser WASM currently leaves raw TCP/UDP bridge callbacks unset.
- [x] Define the identity split between FlatL handles, runtime source IDs and
      gateway channel IDs.
- [x] Define backend responsibilities and preserve the public FlatL/task API.
- [x] Record event payload, ordering, queue and lifecycle compatibility rules.
- [x] Record explicit capability and disconnected-gateway behavior.
- [ ] Implement backend vtable and design tests (implementation work begins in
      the next phase; this is intentionally not part of the Phase 0 audit).

## Next step

Proceed to Phase 1 in plan 90: specify and implement the independent gateway's
versioned binary WebSocket protocol, session authentication, channel state
machine, bounded framing and standalone build/run lifecycle. Keep the backend
vtable implementation staged with the first transport integration so it is
validated by real TCP/UDP paths rather than introducing an unused abstraction.


## Protocol framing checkpoint — archive 472

The first tunnel wire-format primitive is now implemented in C:
`include/flat_tunnel_protocol.h` and `src/tunnel/flat_tunnel_protocol.c`. The
version-1 frame has a 16-byte `FLT1` header, big-endian integer fields, zero
reserved flags, a session/channel ID and an exact payload length. Each frame is
one WebSocket binary message. The codec rejects unknown versions/types,
nonzero flags, truncated/trailing data and payloads above 1 MiB before copying
any payload. See `doc_src/TUNNEL_GATEWAY_PROTOCOL.md` for the assigned frame IDs
and the security/state-machine work still outstanding.

This codec deliberately does not implement authentication, payload schemas,
channel state, or socket forwarding. Those remain Phase 1B/transport work; the
codec must not be treated as an authenticated gateway or a complete protocol
implementation. `flvm#141` covers the codec's strict framing boundary.
