# Native WebSocket server — implementation notes

## Current foundation

The native build now contains a small TCP listening-endpoint primitive in
`flat_ws_server_transport.h` / `flat_ws_server_transport.c`:

- bind an IPv4/IPv6 address and listen on a requested port;
- request port `0` and retrieve the actual ephemeral port selected by the OS;
- accept a peer with a finite timeout or wait indefinitely;
- close accepted peer descriptors and release the listener.

The transport now also provides `flat_ws_server_peer_accept_upgrade()`. It reads
one bounded HTTP request header block, validates the WebSocket HTTP/1.1 upgrade
(`Upgrade`, `Connection`, version `13`, and a canonical 16-byte Base64 key),
computes `Sec-WebSocket-Accept` using the existing SHA-1 implementation, and
returns the RFC 6455 `101 Switching Protocols` response. It reads through
`CRLFCRLF` one byte at a time, so bytes belonging to the first WebSocket frame
are not consumed by the handshake layer. The accepted peer remains owned by the
caller whether the upgrade succeeds or fails.

The native protocol layer now also exposes frame operations through
`flat_ws_server_peer_send()` and `flat_ws_server_peer_receive()`:

- server text/binary and control frames are written without masking;
- client frames are required to be masked and RSV bits/opcodes are validated;
- 7-bit, 16-bit and 64-bit payload lengths are decoded, including canonical
  length checks and rejection of the reserved high bit;
- fragmented text/binary messages are reassembled, with control frames allowed
  between fragments;
- ping is answered with pong, pong is ignored, and close is validated and
  echoed before the receive call returns the close status;
- text payloads and close reasons are checked for valid UTF-8;
- receive allocation is bounded by the caller-provided maximum message size.

`flat_ws_server_peer_receive()` returns `0` for a complete message, `1` for a
read timeout, `2` after acknowledging a close frame, and `-1` for protocol or
I/O errors. The caller releases returned data with
`flat_ws_server_message_free()`. The accepted peer remains caller-owned.

The server is now owned by `FlatRuntime` and monitored by one `FlatIoService`
thread. Listener acceptance and HTTP Upgrade are readiness-driven; upgraded
peers are also decoded incrementally and incoming frame events are queued for
the host. The server remains native-only. Browser WASM cannot bind a TCP
listening socket; Node.js-hosted WASM support is not part of this implementation.

## Validation

`flvm[78]` validates masked client-frame parsing, fragmented text with an
interleaved ping/pong, 16-bit payload lengths, and unmasked server-frame writing.
`flvm[76]` opens a loopback listener on an OS-assigned ephemeral port, verifies
a non-blocking accept timeout, connects a local TCP peer, accepts it, and closes
both sides. It validates the listening socket lifecycle. `flvm[77]` runs a loopback HTTP
Upgrade using the RFC 6455 sample key and checks the exact expected
`Sec-WebSocket-Accept` value.

Run it with:

```sh
bin/run_tests 'flvm[76-78]' -v -e
```

## Remaining layers

- Route automatic PONG/CLOSE responses through the outbound queue and add
  close-after-flush handling.
- Publish peer lifecycle and message events through the runtime socket event
  broker so FlatL handlers can consume them.
- Add FlatL `sockets.wsListen()` / `sockets.wsStop()` and server/client E2E tests.


## Native server registry (archive 391)

`FlatWsServerRegistry` in `flat_ws_server_registry.h` owns native listener and
accepted-peer handles. The host opens listeners and accepts peers through the
registry, then performs HTTP Upgrade and RFC 6455 message I/O using numeric IDs.
IDs are monotonic within one registry lifetime.

Close first rejects new operations, shuts down the underlying socket to
interrupt blocking I/O, waits for active operations, and only then releases the
descriptor. Registry destruction applies the same sequence to all remaining
listeners and peers. Receive operations are serialized per peer; explicit sends
and automatic PONG/CLOSE replies share the peer's send lock. The host must stop
new calls before destroying the registry.

This registry is a transport ownership layer, not a FlatRuntime registry. It
does not yet publish `socket` event-source events, run a background accept/I/O
reactor, or provide `sockets.wsListen()` / `sockets.wsStop()`. The host currently
drives accept and receive. See `plans/70_WEBSOCKET_SERVER_REGISTRY_LIFECYCLE.md`.

Run the focused native server tests with `bin/run_tests 'flvm[76-79]' -v -e`.

## Portable I/O reactor and runtime event wakeup (archive 392)

`flat_io_reactor.h` introduces a reusable readiness abstraction for native
networking. The initial backend uses `poll()` on POSIX and `WSAPoll()` on
Windows. It supports add/modify/remove, READ/WRITE/ERROR/HANGUP notifications,
and a private wake channel (nonblocking pipe on POSIX, loopback UDP socket pair
on Windows). Registrations carry opaque 64-bit tokens rather than exposing
file descriptors as application identities. A caller must validate returned
tokens against its live registry because a removal racing with an in-progress
wait may produce one already-snapshotted stale event. The owner must join the
wait thread before destroying the reactor.

The reactor is deliberately readiness-only: it does not execute FlatL code or
publish runtime values. The future networking loop will translate readiness
into transport work, then publish through the generic runtime event broker.
The scheduler remains responsible for creating and running handler tasks.

The event-source audit also found that publishing a runtime event did not wake
worker-mode schedulers blocked on the ready queue. `flat_runtime_event_publish()`
now wakes workers after successful queue publication and after releasing the
runtime lock. Registering a persistent handler also wakes workers because the
subscription may receive replayed `open`/`receive` events. `flvm[81]` verifies
that a worker waiting idle is woken by an external producer and dispatches the
handler without an unrelated task wake.

The `poll`/`WSAPoll` backend is a portable baseline. Linux `epoll`, BSD/macOS
`kqueue`, and Windows IOCP remain possible optimized implementations behind
the same API; none is claimed by this increment.

Run the focused checks with:

```sh
bin/run_tests 'flvm[76-81]' -v -e
```

## FlatRuntime ownership boundary (archive 393)

When native WebSocket support is enabled, each `FlatRuntime` now owns one
`FlatWsServerRegistry` and one `FlatIoReactor`. Runtime-scoped host operations
are declared in `flat_runtime_ws_server.h`: listen, accept, upgrade, send,
receive, close peer and close listener. The runtime destroys the registry
before destroying the reactor, so any descriptors still owned by the registry
are closed before the reactor's wake channel and registration storage are
released. The host must continue to prevent new API calls from racing with
`flat_runtime_destroy()`, consistent with the general runtime lifetime contract.

This increment is intentionally an ownership/API-boundary step, not the
asynchronous server loop. These runtime wrappers still call the synchronous
registry operations; the reactor does not yet monitor the listener or peers.
There is no background I/O thread, no server-generated socket event publication,
and no FlatL `sockets.wsListen()` / `sockets.wsStop()` implementation yet.
New listener/accept and peer I/O operations are rejected once runtime shutdown
starts, while close operations remain available to release resources.

`flvm[82]` verifies runtime-owned listener creation, explicit close, repeated
ephemeral binds, and implicit cleanup of a listener left open at runtime
destruction. Run focused checks with:

```sh
bin/run_tests 'flvm[76-82]' -v -e
```

## Build separation: native server vs browser WebSocket client (archive 395)

The WebSocket client and native WebSocket server now have separate build
capabilities. `FLAT_WITH_WEBSOCKET` continues to control the WebSocket client
(including the browser WASM JavaScript-backed client). `FLAT_WITH_WS_SERVER`
controls only the native listening server, registry and reactor ownership.

`FLAT_WITH_WS_SERVER` defaults to enabled for native WebSocket builds and is
forced off when `FLAT_WASM_BUILD` is defined. This is intentional: browser
WASM can initiate WebSocket connections through the browser API, but it cannot
own native listening sockets. The runtime server API remains linkable and
returns `-1` when the native server capability is unavailable.

`flvm[84]` compiles the runtime with the browser-WASM feature combination and
checks the object has no undefined references to the native reactor or server
registry, while confirming that the browser WebSocket client remains present.


## Runtime I/O service and nonblocking listener accept (archive 396)

Native `FlatRuntime` now owns a `FlatIoService` rather than directly owning a
bare `FlatIoReactor`. The service is created with the runtime but its owner
thread starts lazily when the first server listener is registered. It is
stopped and joined before the WebSocket registry is destroyed.

Each WebSocket listener socket is placed in nonblocking mode and registered
for READ readiness with the runtime I/O service. The registration token is the
registry's monotonic listener ID, not the native descriptor. On readiness, the
I/O callback accepts at most 32 connections per callback invocation, creates
registry-owned peer records, and queues `(listener_id, peer_id)` pairs for the
host. It never executes VM code and does not publish FlatValues.

The pending-connection queue is bounded to 1024 peers. If it is full, newly
accepted peers are closed instead of allowing unbounded memory growth. The
host can consume accepted peers through:

```c
int flat_runtime_ws_server_next_peer(
    FlatRuntime *runtime,
    uint64_t *out_listener_id,
    uint64_t *out_peer_id
);
```

This is nonblocking and returns 1 when an accepted peer is available, 0 when
the queue is empty, and -1 for invalid/unsupported use. The existing
`flat_runtime_ws_server_accept()` API is preserved as a queue-backed waiting
wrapper: it waits for the runtime I/O service to accept a connection and then
returns its peer ID. It no longer calls `accept()` itself.

The runtime removes a listener from the service before closing its registry
entry. Runtime destruction stops/joins the I/O service before destroying the
registry, so no callback can access the runtime or registry after teardown.

This increment makes listener accept asynchronous, but does not yet make the
whole WebSocket protocol asynchronous. Accepted peer sockets remain on the
existing synchronous upgrade/frame I/O path. Incremental HTTP Upgrade and
frame parsing, peer READ registrations, outgoing queues/backpressure, and
socket event-broker publication remain future work.

`flvm[85]` covers real loopback TCP connections, readiness-driven accept,
peer-ID queue delivery, duplicate suppression, the compatibility accept
wrapper, and explicit peer/listener close. Focused validation:

```sh
bin/run_tests 'flvm[76-85]' -v -e
```


## Peer mutex lifetime correction (archive 397)

Closed peer records remain linked in `FlatWsServerRegistry` until registry
destruction. `flat_ws_server_registry_close_peer()` shuts down and closes the
native descriptor, marks the record's descriptor invalid, and waits for active
operations to finish. It deliberately does **not** destroy the record's
send/receive mutexes. `flat_ws_server_registry_destroy()` owns their single
final destruction for every peer record, including records explicitly closed
earlier.

This avoids destroying the same pthread mutex twice when a caller closes a
peer and subsequently destroys the runtime. Android bionic's fortified
`pthread_mutex_destroy()` detects that misuse and aborts with
`FORTIFY: pthread_mutex_destroy called on a destroyed mutex`. The regression
path is covered by `flvm[85]`: it explicitly closes two accepted peers, leaves
a third peer open, closes the listener, and then destroys the runtime.


## Incremental HTTP Upgrade state machine (archive 399)

The transport now also exposes an opaque `FlatWsServerUpgrade` state through
`flat_ws_server_upgrade_begin()`, `flat_ws_server_upgrade_step()` and
`flat_ws_server_upgrade_destroy()`. `begin()` temporarily makes the peer socket
nonblocking. Each `step()` call consumes only currently available request bytes
and advances as much of the `101 Switching Protocols` response write as the
socket accepts. It returns `0` while more READ/WRITE readiness is needed, `1`
when the handshake is complete, and `-1` for invalid requests or I/O errors.

The parser retains the 16 KiB header limit and the existing RFC 6455 validation.
It reads through `CRLFCRLF` without consuming bytes that may already belong to
the first WebSocket frame. `destroy()` restores the socket's previous blocking
mode; it does not close or own the peer descriptor. The caller must serialize
step/destroy and release the state before closing the peer.

The synchronous `flat_ws_server_peer_accept_upgrade()` API remains available.
The new state machine is not yet registered with `FlatIoService`; this increment
establishes the nonblocking transport primitive that the next runtime integration
step will drive from peer READ/WRITE events.

`flvm[86]` checks that an empty step returns immediately, a split request
remains pending until complete, the sample accept key is correct, the socket's
blocking mode is restored, and pipelined bytes remain available to the frame
layer. Run the focused suite with:

```sh
bin/run_tests 'flvm[77-86]' -v -e
```

## Runtime-driven incremental HTTP Upgrade (archive 400)

The runtime I/O service now owns the progression of the HTTP Upgrade handshake
for every accepted TCP peer. `FlatWsServerRegistry` stores the per-peer upgrade
state, and the runtime registers each peer descriptor with the reactor using a
separate high-bit token namespace (registry IDs remain below bit 63). READ
readiness advances bounded request parsing; once the request is complete, the
registration switches to WRITE readiness while the `101 Switching Protocols`
response is partially written.

A peer is published through `flat_runtime_ws_server_next_peer()` or the
queue-backed `flat_runtime_ws_server_accept()` only after the complete 101
response has been written. This keeps the host-facing accepted-peer queue
protocol-ready while preserving the explicit `flat_runtime_ws_server_upgrade()`
API as an idempotent compatibility check. Invalid or disconnected handshakes
are removed from the reactor and closed without blocking the I/O thread.

The callback performs only native registry and reactor work. It does not execute
VM code or publish FlatValues. Peer close is serialized against the final
registry-step/reactor-interest update so a stale readiness callback cannot
re-register a descriptor after explicit close. Runtime destruction still joins
the I/O service before destroying registry-owned upgrade states and descriptors.

`flvm[87]` verifies that a partial handshake is not published, a second peer can
complete while the first is waiting for more bytes, both 101 responses are
valid, and a peer left mid-handshake is cleaned up during runtime teardown.
Focused validation:

```sh
bin/run_tests 'flvm[85-87]' -v -e
```

Incremental WebSocket frame parsing/writing, handshake deadlines, bounded
outgoing queues/backpressure, event-broker publication, and FlatL server APIs
remain future work.


## Incremental frame decoder (archive 401)

The transport now exposes an opaque `FlatWsServerFrameReader` for incremental
RFC 6455 client-frame decoding. It is deliberately independent of sockets and
readiness: the caller supplies each available byte slice to
`flat_ws_server_frame_reader_feed()`. The decoder reports the exact prefix
consumed and emits at most one event per call, so any unconsumed suffix can be
retained by the caller. A return value of 0 means more bytes are needed, 1
means one event is ready, and -1 means the reader has entered a failed state.

The decoder requires client masking, rejects RSV bits and unsupported opcodes,
validates canonical extended payload lengths and control-frame constraints,
checks the configured message limit, and reassembles continuation frames.
Control frames may be interleaved with fragmented data messages. Completed text
messages are UTF-8 validated; CLOSE payloads are checked for valid close codes
and UTF-8 reasons. TEXT/BINARY events carry complete messages, while PING, PONG
and CLOSE are exposed as control events. The decoder does not send PONG or
CLOSE responses: those will be queued by the runtime's future nonblocking
writer so partial writes and backpressure remain centralized.

`flvm[88]` covers byte-at-a-time delivery, fragmented text with an interleaved
PING, 16-bit payload lengths, exact consumed-byte boundaries, and malformed
frames. The existing synchronous `flat_ws_server_peer_receive()` API remains
unchanged. The next step is to attach a reader to each upgraded registry peer,
drive it from READ readiness, and queue emitted events without executing VM
code on the I/O thread. See `plans/76_RUNTIME_WS_INCREMENTAL_FRAMES.md`.

## Runtime-driven incremental frame input (archive 402)

After the runtime-driven HTTP Upgrade completes, each peer is armed with its own
`FlatWsServerFrameReader` and remains registered with `FlatIoService` for READ
readiness. The socket is switched to nonblocking mode for this phase. The I/O
callback reads available bytes, preserves any unconsumed suffix, and feeds the
incremental decoder until the socket would block. The callback keeps draining
already-buffered frame bytes so a partial suffix cannot be stranded after the
kernel receive buffer becomes empty.

Complete TEXT/BINARY messages and PING/PONG/CLOSE control frames are copied into
a runtime-owned event queue. The queue is bounded to 1024 events and 16 MiB of
queued payload. If it fills, the affected peer is closed rather than allowing
unbounded memory growth. The
I/O thread performs no VM execution and creates no `FlatValue` objects.

The host can retrieve one event without blocking:

```c
uint64_t peer_id = 0;
FlatWsServerFrameEvent event;
int rc = flat_runtime_ws_server_next_event(runtime, &peer_id, &event);
if (rc == 1) {
    /* inspect event.opcode, event.data and event.length */
    flat_ws_server_frame_event_free(&event);
}
```

The event's payload ownership transfers to the caller; release it with
`flat_ws_server_frame_event_free()`. `next_event()` returns 1 for an event, 0
when the queue is empty, and -1 for invalid use. Events are globally ordered by
the runtime queue and carry their peer ID.

The legacy `flat_runtime_ws_server_receive()` wrapper consumes this same queue
for one peer: it returns TEXT/BINARY messages in the original
`FlatWsServerMessage` shape, ignores PONG, skips PING because the I/O service
has already queued its matching PONG, and returns 2 when it consumes CLOSE.
The I/O service echoes CLOSE and closes the descriptor only after the queued
CLOSE response (and any earlier queued frames) has been flushed. The wrapper
polls the runtime queue using the provided timeout. Hosts should use either
`next_event()` or `receive()` for a given peer, not both concurrently, because
both APIs consume from the same queue. `flat_runtime_ws_server_send()` remains
synchronous for compatibility. New code can use
`flat_runtime_ws_server_send_queued()` to copy a frame into the bounded per-peer
queue and return immediately; the runtime I/O service performs partial writes
using WRITE readiness. See the archive 404 and 405 sections below.

PING/PONG/CLOSE remain visible as events through `next_event()`. Automatic
PONG and CLOSE responses are now handled by the I/O service using the same
nonblocking outbound queue as application sends; they no longer depend on a
host polling `receive()` or `next_event()`.

`flvm#89` exercises a complete runtime handshake, byte-at-a-time TEXT input,
PING event delivery, the compatibility receive path, and the automatic PONG
response. Run:

```sh
bin/run_tests 'flvm[85-89]' -v -e
```

## Runtime outbound queue (archive 404)

`flat_runtime_ws_server_send_queued()` copies and enqueues one unmasked server
frame for reactor-driven delivery. It returns immediately and does not wait for
the remote peer to read. The result is `0` when the frame is accepted, `1` when
bounded queue capacity applies backpressure, and `-1` for invalid arguments,
a closed peer, allocation failure, or reactor-registration failure. A successful
return means the frame was accepted for asynchronous delivery, not that all
bytes have reached the network.

Each peer has an outbound queue bounded to 4 MiB of encoded frame bytes and
256 frames. Frames larger than the queue's byte capacity are rejected before
the payload is copied. The I/O service enables WRITE readiness while a queue is
nonempty. Each readiness callback writes at most 64 KiB, retains the exact
partial-write offset, and disables WRITE interest once the queue drains. A
would-block result leaves the frame queued for the next WRITE notification.
Queue memory is released when the peer is closed or the registry is destroyed.

`flat_runtime_ws_server_send()` remains the synchronous compatibility API.
New event-driven integrations should prefer `send_queued()` so application
threads do not wait for socket writability. The I/O callback remains transport-
only and never executes FlatL code. `flvm#90` verifies oversized-frame
backpressure and delivery of a multi-megabyte BINARY frame while the client
initially delays reads and constrains its receive window.


## Automatic control replies and close-after-flush (archive 405)

The runtime I/O service now handles incoming PING and CLOSE control events
without requiring application polling. PING is answered with a matching PONG
queued on the peer's bounded outbound FIFO. CLOSE is echoed through that same
queue and marks the peer as closing: further sends are rejected, and the
runtime removes the descriptor from the reactor and closes it only after all
previously queued frames and the CLOSE response have been written. This keeps
control replies nonblocking and preserves FIFO ordering when application data
was already queued.

Control events are still published through `flat_runtime_ws_server_next_event()`.
The compatibility `flat_runtime_ws_server_receive()` consumes PING without
sending a duplicate response and returns 2 for CLOSE; it does not own the
transport close timing. If a control response cannot be queued or written, the
runtime closes the affected peer rather than leaving a half-closed connection.
`flvm#91` verifies immediate PONG delivery, CLOSE echo delivery, CLOSE event
publication, and EOF only after the close response has flushed.

## Runtime-wide outbound memory budget (archive 406)

Outbound queue limits now apply both per peer and across the complete
`FlatWsServerRegistry` owned by a runtime. Each peer remains limited to 4 MiB
of encoded frame buffers and 256 frames. The registry-wide aggregate is limited
to 16 MiB and 1024 frames. The aggregate reservation is acquired before the
encoded buffer is allocated, so simultaneous enqueue calls cannot exceed the
budget while constructing frames.

The aggregate byte count represents allocated encoded frame buffers, not only
unsent socket bytes. A partially written frame continues to count its full
allocation until the frame is completely flushed. Closing a peer releases all
remaining queued allocations immediately. If either the per-peer or global
limit is reached, `flat_runtime_ws_server_send_queued()` returns `1` to report
backpressure; the error text distinguishes the runtime-wide limit. The global
budget is per runtime, not process-wide across independent runtimes.

`flvm#92` creates five peers, fills four per-peer queues without reading from
the clients, verifies aggregate backpressure on the fifth peer, then closes
one queued peer and verifies that the released capacity can be reused.


## Archive 408 — FlatL listener API

The runtime task bridge now exposes `sockets.wsListen(host, port, backlog?)`
and `sockets.wsStop(listenerId)`. These map to the existing native runtime
listener operations and preserve the nonblocking I/O service. A listener ID
is not a peer event source ID; accepted peers still require the native host
API `flat_runtime_ws_server_next_peer_ex` until the next language-level step.
The existing `flvm#75` probe now exercises listener start/stop on loopback.


## Archive 409 — FlatL listener connection event source

FlatL now exposes `sockets.wsSource(listenerId)`, which returns a stable numeric
socket event source for a native server listener. Subscribe with
`task.spawnFor(sourceId, 'socket', 'connection', #onConnection)`. Each completed
HTTP Upgrade publishes an OBJECT payload containing `listenerId`, `peerId`, and
the accepted peer's own `sourceId`. The handler can immediately register
`task.spawnFor(peerSourceId, 'socket', 'receive', ...)` and related peer
subscriptions. Peer IDs remain transport handles; source IDs remain event
broker handles and are never interchangeable.

The runtime assigns listener and peer source IDs from the same allocator used
by WebSocket client connections. Listener connection events are queued by the
I/O thread as native-only broker records and converted to FlatValues by the
scheduler. If no listener connection subscription exists yet, the event is
retained in the bounded pre-subscription socket event queue (maximum 256 events
per source, 4096 total), so a client that connects immediately after `wsListen()`
will not be lost while the FlatL task installs its subscription.

`wsStop()` stops accepting new TCP peers but does not invalidate the listener
source mapping; already queued connection notifications can still be consumed.
The listener source can therefore be used to drain in-flight events after stop.

`flvm#94` exercises the FlatL listener/source APIs, performs a real loopback TCP
HTTP Upgrade, and verifies that the `connection` handler receives the listener,
peer, and peer-source numeric IDs. The test target links `FLVM_TEST_COMMON_OBJ`
to preserve the shared C harness compilation cache.


## Archive 411 — FlatL server peer send and graceful close

FlatL now exposes the runtime's nonblocking server-peer output operations:

- `sockets.wsServerSend(peerId, message)` queues a TEXT frame.
- `sockets.wsServerSendBinary(peerId, bytes)` queues a BINARY frame while
  preserving the STRING's stored byte length.
- `sockets.wsServerClose(peerId)` queues an empty CLOSE frame after earlier
  output and closes the peer only after the output queue flushes.

The send functions return `true` when queued and `false` when the bounded
per-peer (4 MiB / 256 frames) or per-runtime (16 MiB / 1024 frames) queue applies
backpressure. They do not wait for socket writability. Invalid or closed peer
IDs remain errors. TEXT payloads are validated as UTF-8. The task-native bridge
keeps these peer operations separate from the client socket operations.

`flvm#95` verifies the FlatL handler path against a loopback client and checks
that queued TEXT, BINARY and CLOSE frames are observed in FIFO order. See
`examples/websocket_server_echo.fl` and `doc_src/natives/sockets.md` for the
public FlatL API and complete usage example.


## Archive 413 — FlatL listener and peer lifecycle introspection

FlatL now exposes two read-only state queries:

- `sockets.wsListenerState(listenerId)` returns `listening`, `closing`,
  `closed`, or `unknown`.
- `sockets.wsPeerState(peerId)` returns `handshaking`, `open`, `closing`,
  `closed`, `failed`, or `unknown`.

Closed listener and peer records remain queryable until the owning runtime is
destroyed, so an application can distinguish a recently closed ID from an
unknown ID. `closing` is observable during asynchronous peer CLOSE-after-flush
and transport shutdown. State queries are snapshots and do not reserve a
resource or prevent concurrent lifecycle transitions. Client socket IDs,
server listener IDs, peer IDs, and event source IDs remain separate handle
spaces at the API level.

`flvm#97` checks the native string states from FlatL, including unknown IDs,
open peers, and closed peer/listener states after the CLOSE event and listener stop.
See `examples/websocket_server_state.fl` for a runnable state-inspection pattern.


## Archive 416 — Listener-wide graceful shutdown

`sockets.wsServerCloseAll(listenerId)` stops the listener before taking a live-peer
snapshot, so no new accepts are admitted after the shutdown boundary. It queues
WebSocket CLOSE for every upgraded peer and returns `false` if any queue reports
backpressure. Partial success is retained: accepted peers stay `closing`, and a
subsequent call retries peers that remain `open`. Handshaking/failed peers are
closed at the transport layer because they cannot receive a WebSocket control
frame. The listener ID remains queryable as `closed`.

Added `flvm#99` with three simultaneous loopback clients. Each receives an
independent server CLOSE frame; FlatL observes all three peer close events and
confirms the listener is closed. Added `examples/websocket_server_shutdown.fl`.


## Archive 418 — Listener shutdown concurrency stress

Added `flvm#100` to exercise listener-wide shutdown with twelve simultaneous
loopback peers. One client drops its TCP connection immediately before the
shutdown callbacks run; the remaining eleven must each receive a server CLOSE.
Every peer-open callback invokes `wsServerCloseAll()` so the test also checks
repeated/idempotent calls after the first callback has stopped the listener.
The test verifies all twelve peer-close events and the final `closed` listener
state. It is a regression test for disconnect-vs-shutdown races and concurrent
peer teardown; it does not change the public API or claim to force outbound
queue backpressure.

## Archive 421 — aggregate backpressure across listener shutdown

Added `flvm#104` to verify the runtime-wide 16 MiB outbound budget across
multiple simultaneous peers. The harness pauses WRITE readiness for six peers,
then fills four per-peer queues to exactly 4 MiB each (four 1 MiB encoded
frames per peer). A send to another peer and the first listener-wide shutdown
both report aggregate backpressure while the 16 MiB reservation is occupied.

The test closes two full peers and retries shutdown. Their queue allocations
are released immediately; the two previously empty peers can now accept CLOSE,
while the two still-full peers continue to report backpressure. A later retry
after closing the remaining full peers returns success without affecting the
two peers that already accepted CLOSE. The clients verify exactly two graceful
CLOSE frames, four transport EOFs, no duplicate frames, final closed states,
and runtime teardown.

The deterministic WRITE pause seam now supports multiple simultaneous peers,
but remains compiled only in `FLAT_RUNTIME_TESTING` builds. Production queue
limits and the public WebSocket API are unchanged.


## Archive 422 — runtime destruction and callback quiescence

Runtime teardown is a forceful ownership boundary, not a graceful WebSocket
shutdown protocol. `flat_runtime_destroy()` first verifies that task/runtime
work has stopped, then stops and joins the runtime I/O service. Only after the
I/O thread has exited (including any callback already in progress) does it
destroy the WebSocket registry, close remaining listener/peer descriptors, and
free queued outbound frames and their aggregate budget reservations. This order
prevents an I/O callback from accessing registry or runtime state after it has
been freed.

A runtime may therefore be destroyed with a listener still open, peers still
connected, queued output not yet flushed, or a partial `wsServerCloseAll()`
result. Those resources are closed during teardown; pending application frames
are discarded rather than flushed. If the remote application must receive a
WebSocket CLOSE frame, call `wsServerCloseAll()` and retry while it reports
backpressure, then wait for the peers to reach `closed` before destroying the
runtime.

`flvm#105` covers repeated destruction with queued output and partially completed
listener shutdown. It also pauses an already-entered peer I/O callback, starts
`flat_runtime_destroy()` on another thread, verifies destruction waits, then
releases the callback and checks that teardown completes. The callback pause is
a test-only seam compiled under `FLAT_RUNTIME_TESTING`; it is not part of the
production API.


## Archive 423 — outbound allocation fault recovery

Added `flvm#106` with deterministic, one-shot allocation fault injection at the
two allocation boundaries in the queued-send path:

1. encoded WebSocket frame creation, after the runtime-wide byte/frame budget
   reservation has been acquired;
2. outbound queue-node allocation, after the encoded frame has been created
   and while the same reservation is still held.

For each injected failure, the registry releases the reserved aggregate bytes
and frame count, releases the peer operation reference, and returns an error.
The test retries a send on the same peer and sends successfully through a
second peer. Both peers remain `open`, demonstrating that an allocation error
does not poison the peer lifecycle or prevent another peer from making progress.

The injection entry point is an internal test seam. Its declaration is
available to `FLAT_RUNTIME_TESTING` harnesses only; it is not part of the
FlatL `sockets` API. Production queue limits and normal allocation behavior
are unchanged.


## TLS listener integration foundation (archive 766)

`FlatWsServerRegistry` now has an internal TLS-listener entry point,
`flat_ws_server_registry_listen_tls()`. It clones an immutable server
`FlatTlsContext` into the listener record. Each accepted peer receives an
independent server-role `FlatTlsStream`, owned by its
`FlatWsPeerTransport`; closing the listener releases the policy handle without
invalidating streams already created for accepted peers.

The runtime has a corresponding host-level
`flat_runtime_ws_server_listen_tls()` entry point. The existing WebSocket I/O
callback advances TLS readiness before starting HTTP Upgrade. The same
readiness-aware registry step feeds TLS ciphertext into the stream, advances
the handshake, and only then lets the incremental HTTP Upgrade parser consume
plaintext. A TLS peer is not reported as upgraded until the encrypted
`101 Switching Protocols` response has flushed to the socket.

This remains an internal runtime/registry integration layer: the public FlatL
`wss.listen()` native is not exposed yet. Post-upgrade TLS frame receive,
queued frame output, WebSocket close followed by TLS `close_notify`, and
end-to-end application data events remain the next integration layer. The
ordinary `ws.listen()` TCP path is unchanged. Builds with `tls=0` reject the
internal TLS-listener entry point without introducing OpenSSL dependencies.

`flvm#225` exercises a real loopback TCP connection, a nonblocking TLS
client/server handshake, the encrypted HTTP Upgrade request, and the encrypted
101 response. Run the focused checks with:

```sh
bin/run_tests 'flvm[225]' -v -e
bin/run_tests 'flvm[77,79,86,88,222-224]' -v -e
```


## Secure WebSocket server lifecycle (archive 768)

The WSS peer transport now follows a two-stage graceful close. The runtime
first drains the queued WebSocket CLOSE frame through the TLS plaintext write
path. Only after the corresponding TLS ciphertext has left the transport does
the registry start the TLS `close_notify` exchange. The runtime keeps WRITE
readiness enabled until the generated close-notify ciphertext is flushed, then
closes the accepted TCP descriptor and releases the peer's TLS stream.

This is an output-bounded shutdown: it guarantees that the local
`close_notify` alert is transmitted after the WebSocket CLOSE frame. It does
not wait indefinitely for the remote peer's reciprocal `close_notify`; the
remote close alert is observed normally if it arrives before local teardown.
Unexpected TCP EOF or TLS failure still follows the existing error/close path.

The public native API is `wss.listen(host, port, certificateFile,
privateKeyFile, backlog?)`. It creates a native WebSocket listener with a
listener-owned TLS context snapshot. It uses `sockets.wsSource()`,
`sockets.wsStop()`, the normal connection event, and the existing queued server
frame APIs. The listener does not expose a second set of WebSocket send/receive
operations. The native server remains unavailable in browser WASM and when
TLS is disabled.

`examples/wss/server_echo.fl` demonstrates the public API. `flvm#225` covers
WebSocket CLOSE followed by an authenticated TLS close_notify alert;
`flvm#226` compiles the public WSS server API and runnable example.
