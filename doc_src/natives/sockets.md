# Native module `sockets`

The optional `sockets` module provides runtime-owned WebSocket **client connections** and a native **WebSocket server listener, peer event bridge, and nonblocking peer send/close API and listener-wide graceful shutdown**. Client transports are platform-specific: native builds use linked libcurl, while FLEditor WASM uses the browser JavaScript `WebSocket` API. The server listener is native-only. Client and server events use the same `FlatRuntime` socket event broker and the `task.spawnFor()` API.

Declare the modules in the source header:

```flat
use native sockets
use native task
```

Socket operations require FlatL code to run in a task owned by `FlatRuntime`. A standalone VM invocation (`bin/flvm`, `bin/flatl run`, or `bin/flatl crun`) does not install this task bridge. Use a runtime host that creates a `FlatRuntime` and drives its scheduler.

## API inventory

These are all functions currently registered by the `sockets` native module. The client functions operate on **client socket IDs**; server functions operate on **listener IDs** or **peer IDs**, while `wsSource()` returns an **event source ID**. These numeric handles are different resource types and are not interchangeable.

| Function | Arguments | Return value | Applies to | Summary |
|---|---|---|---|---|
| `sockets.wsSupported()` | none | BOOL | Client | Checks whether the active runtime has a WebSocket client transport (`ws` and `wss`). |
| `sockets.wsConnect(url, connectTimeoutMs?, maxFrameBytes?)` | URL STRING; optional timeout and frame limit NUMBERS | NUMBER — `socketId` | Client | Connects to a `ws://` or `wss://` endpoint. |
| `sockets.wsSend(socketId, message)` | client socket ID NUMBER, message STRING | BOOL | Client | Sends one TEXT frame. |
| `sockets.wsSendBinary(socketId, bytes)` | client socket ID NUMBER, bytes STRING | BOOL | Client | Sends one BINARY frame, preserving the stored byte length. |
| `sockets.wsClose(socketId)` | client socket ID NUMBER | BOOL | Client | Stops the client reader and closes the connection. |
| `sockets.wsListen(host, port, backlog?)` | bind host STRING, port NUMBER, optional backlog NUMBER | NUMBER — `listenerId` | Server | Starts a native, runtime-owned WebSocket listener. |
| `sockets.wsStop(listenerId)` | listener ID NUMBER | BOOL | Server | Stops accepting new connections on a listener. |
| `sockets.wsSource(listenerId)` | listener ID NUMBER | NUMBER — `sourceId` | Server | Returns the event source used for the listener's `connection` events. |
| `sockets.wsServerSend(peerId, message)` | server peer ID NUMBER, message STRING | BOOL | Server | Queues one TEXT frame without blocking; returns false on bounded-queue backpressure. |
| `sockets.wsServerSendBinary(peerId, bytes)` | server peer ID NUMBER, bytes STRING | BOOL | Server | Queues one BINARY frame, preserving stored byte length; returns false on backpressure. |
| `sockets.wsServerClose(peerId)` | server peer ID NUMBER | BOOL | Server | Queues a CLOSE frame and closes after all queued output flushes; returns false on backpressure. |
| `sockets.wsPeerState(peerId)` | server peer ID NUMBER | STRING | Server | Returns `handshaking`, `open`, `closing`, `closed`, `failed`, or `unknown`. |
| `sockets.wsListenerState(listenerId)` | listener ID NUMBER | STRING | Server | Returns `listening`, `closing`, `closed`, or `unknown`. |
| `sockets.wsListenerPeers(listenerId)` | listener ID NUMBER | LIST of peer ID NUMBERs | Server | Returns a snapshot of live peers belonging to the listener. |
| `sockets.wsServerCloseAll(listenerId)` | listener ID NUMBER | BOOL | Server | Stops the listener and queues graceful CLOSE for every live peer; returns false if any peer hits backpressure. |

Client socket IDs and server peer IDs are different resource types. `wsSend()`, `wsSendBinary()` and `wsClose()` operate only on client socket IDs; use `wsServerSend()`, `wsServerSendBinary()` and `wsServerClose()` for accepted server peers. Use `wsServerCloseAll()` to stop a listener and gracefully close its current peers. Server sends are nonblocking and use bounded per-peer and per-runtime queues.

## WebSocket client API

### `sockets.wsSupported()`

Returns `true` when the runtime bridge is present and the active client transport supports both `ws` and `wss`. On native builds, support is determined from the linked libcurl's advertised protocols, not from its version number alone. In browser WASM, support requires the browser's `WebSocket`, `TextEncoder`, and `TextDecoder` APIs.

This function checks **client transport support only**. It does not report whether the native WebSocket server listener was included in the build. Browser security policy (CSP, mixed-content rules, and server origin policy) can still prevent an individual browser connection.

```flat
supported = sockets.wsSupported()
io.outln(supported)
```

The call requires a runtime-owned task. If the socket task bridge is absent, it fails with `sockets.runtime`.

### `sockets.wsConnect(url, connectTimeoutMs?, maxFrameBytes?)`

Opens a client connection and returns a positive numeric `socketId`. The ID is also the event source ID used with `task.spawnFor()` and source kind `'socket'`.

| Argument | Type | Default | Valid range / meaning |
|---|---|---:|---|
| `url` | STRING | — | A `ws://` or `wss://` endpoint. |
| `connectTimeoutMs` | NUMBER | `10000` | Whole milliseconds from `1` to `86400000`. |
| `maxFrameBytes` | NUMBER | `1048576` | Whole bytes from `1` to `1073741824` (1 GiB); maximum accepted inbound frame size. |

```flat
wsId = sockets.wsConnect('ws://127.0.0.1:8765', 5000, 65536)
```

On native builds, the connection handshake is synchronous from the calling task's perspective: the task continues after success or fails if the handshake cannot be completed. A reader thread then receives frames. In browser WASM, the call creates the browser `WebSocket` and returns the ID immediately; the handshake continues asynchronously and later publishes `open` or `error`. The browser timeout is enforced while the socket remains in CONNECTING state.

Both transports publish events through the runtime broker. The one-shot `open` event and early `receive` events are retained if they arrive before the first matching subscription; see [Events and `task.spawnFor()`](#events-and-taskspawnfor).

Invalid arguments fail with `sockets.wsConnect.args`; connection/handshake failures fail with `sockets.wsConnect.failed`.

### `sockets.wsSend(socketId, message)`

Sends one WebSocket **TEXT** frame on a client connection. `message` is sent as text; use `wsSendBinary()` for binary payloads.

```flat
sent = sockets.wsSend(wsId, 'hello from FlatL')
```

The call requires a valid, open client socket. On native builds the send uses a fixed 10-second transport timeout and runs synchronously in the calling task. Browser `WebSocket.send()` queues the payload synchronously and fails while the browser socket is still CONNECTING. Success returns `true`; invalid arguments or transport failure raise the corresponding native error (`sockets.wsSend.args` or `sockets.wsSend.failed`).

### `sockets.wsSendBinary(socketId, bytes)`

Sends one WebSocket **BINARY** frame. `bytes` must be a FlatL STRING value; its stored byte length is used, so embedded zero bytes are preserved. No base64 conversion or text encoding is performed.

```flat
-- payload is a binary STRING produced by the bytes module.
payload = bytes.write(258; 'u16 be')
sent = sockets.wsSendBinary(wsId, payload)
```

For binary construction and slicing, see [native `bytes`](bytes.md). The same client-open and platform send behavior as `wsSend()` applies. Success returns `true`; invalid arguments or send failure raise `sockets.wsSendBinary.args` or `sockets.wsSendBinary.failed`.

### `sockets.wsClose(socketId)`

Stops the client reader and closes the client connection. The socket ID is no longer valid for subsequent client operations after a successful close. The runtime also owns cleanup when it is destroyed.

```flat
closed = sockets.wsClose(wsId)
```

Returns `true` on success. Invalid IDs or close failures raise `sockets.wsClose.args` or `sockets.wsClose.failed`.

## Native WebSocket server API

The server API is available only in native builds compiled with `FLAT_WITH_WS_SERVER=1`. It uses the runtime-owned nonblocking I/O service. Browser WASM does not provide a server listener; `wsListen()` fails with `sockets.wsListen.failed` there.

### `sockets.wsListen(host, port, backlog?)`

Creates a listener and returns a positive numeric `listenerId`.

| Argument | Type | Default | Valid range / meaning |
|---|---|---:|---|
| `host` | STRING | — | Non-empty local bind address/name accepted by the native listener. |
| `port` | NUMBER | — | Whole number from `0` to `65535`. `0` requests an ephemeral port. |
| `backlog` | NUMBER | `128` | Whole number from `1` to `1024`. |

```flat
listener = sockets.wsListen('127.0.0.1', 8765)
```

The listener is registered with the nonblocking I/O service; accepting connections and performing HTTP Upgrade happen asynchronously. A listener ID is **not** a peer ID or event source ID. The current FlatL API returns the listener ID only. Although port `0` requests an ephemeral port, FlatL does not yet expose the actual bound port; a native host can retrieve it through the C runtime API.

The call requires a runtime-owned task and a build with server support. Invalid arguments fail with `sockets.wsListen.args`; inability to create/register the listener fails with `sockets.wsListen.failed`.

### `sockets.wsSource(listenerId)`

Returns the stable numeric event `sourceId` associated with a listener. Subscribe to its `connection` event using `task.spawnFor()`:

```flat
listener = sockets.wsListen('127.0.0.1', 8765)
listenerSource = sockets.wsSource(listener)
connectionSub = task.spawnFor(
  listenerSource, 'socket', 'connection', #onConnection
)

#onConnection(connection)
  io.outln(connection.listenerId)
  io.outln(connection.peerId)
  io.outln(connection.sourceId)
  OK
```

The `connection` payload is an OBJECT with:

- `listenerId` — the listener that accepted the peer;
- `peerId` — the native server-side peer handle;
- `sourceId` — the peer's event source ID, for subscribing to peer events.

The `connection` event is published only after the peer's HTTP Upgrade response has been fully written. `wsSource()` requires a listener ID still known to the runtime; invalid arguments fail with `sockets.wsSource.args`, and an unknown listener fails with `sockets.wsSource.listener`. The source mapping remains available after `wsStop()` so queued connection events can still be drained.

Connection events published before the first matching subscription are retained in the bounded pre-subscription socket replay queue (up to 256 events per source and 4096 total), so a client that connects immediately after `wsListen()` is not lost while the FlatL task installs its subscription.

### `sockets.wsStop(listenerId)`

Stops accepting new TCP peers on the listener and returns `true` on success.

```flat
stopped = sockets.wsStop(listener)
```

Stopping a listener does **not** close peers that have already completed their WebSocket handshake. The listener source remains available so already queued `connection` notifications can be consumed. No new connections are accepted. Invalid arguments fail with `sockets.wsStop.args`; an unknown or already-stopped listener fails with `sockets.wsStop.failed`.

### `sockets.wsServerSend(peerId, message)`

Queues one server-to-client WebSocket **TEXT** frame. The call copies the message into the runtime-owned bounded outgoing queue and returns immediately; socket readiness and partial writes are handled by the I/O service.

```flat
queued = sockets.wsServerSend(peerId, 'hello from the server')
```

Returns `true` when the frame was accepted into the queue. Returns `false` when the per-peer or runtime-wide outbound queue is full (backpressure); this is a normal flow-control result, not a native exception. Invalid arguments or an unknown/closing peer fail with `sockets.wsServerSend.args` or `sockets.wsServerSend.failed`. The message is a STRING and its stored byte length is used. TEXT payloads must contain valid UTF-8.

The outgoing queue is bounded to 4 MiB / 256 frames per peer and 16 MiB / 1024 frames per runtime. A successful return means queued, not yet delivered; delivery completes asynchronously.

### `sockets.wsServerSendBinary(peerId, bytes)`

Queues one server-to-client WebSocket **BINARY** frame. `bytes` is a binary-safe STRING; the stored byte length is preserved, including embedded zero bytes.

```flat
payload = bytes.write(258; 'u16 be')
queued = sockets.wsServerSendBinary(peerId, payload)
```

Returns `true` when queued and `false` on bounded-queue backpressure. Invalid arguments or an unknown/closing peer fail with `sockets.wsServerSendBinary.args` or `sockets.wsServerSendBinary.failed`. The payload is copied before return, so the caller may reuse or release its value immediately.

### `sockets.wsServerClose(peerId)`

Queues an empty WebSocket CLOSE control frame. The peer is marked as closing immediately: later server sends are rejected. The socket is closed only after previously queued data and the CLOSE frame have been fully flushed.

```flat
closeQueued = sockets.wsServerClose(peerId)
```

Returns `true` when CLOSE was queued, or `false` when the bounded outgoing queue cannot accept it. Invalid arguments or an unknown/already-closing peer fail with `sockets.wsServerClose.args` or `sockets.wsServerClose.failed`. The function does not wait for the network flush.

### `sockets.wsServerCloseAll(listenerId)`

Stops accepting new connections on `listenerId`, then takes a snapshot of its
currently live peers and queues a graceful CLOSE frame for every upgraded peer.
The listener becomes `closed` immediately; peer descriptors remain alive until
their queued output (including CLOSE) has flushed. Peers still in the HTTP
Upgrade handshake, or whose handshake failed, cannot receive a WebSocket CLOSE
frame and are closed at the transport level.

```flat
allQueued = sockets.wsServerCloseAll(listener)
-- true: every live upgraded peer accepted a CLOSE frame
-- false: at least one peer hit outbound-queue backpressure
```

The operation is intentionally retryable. If it returns `false`, peers whose
CLOSE was accepted remain `closing`; call it again after some output drains to
retry peers that are still `open`. Already-closing, closed, and concurrently
removed peers are treated as complete. A retry is valid after the listener has
become `closed`; the listener ID and peer records remain queryable until runtime
destruction. Repeated calls are idempotent: peers already closing or closed
are not sent another CLOSE frame. If a remote client disconnects while the
snapshot is being processed, that peer is treated as concurrently
removed/closed and the remaining peers are still processed. A listener ID
unknown to this runtime, invalid argument syntax, or a runtime shutdown fails
with `sockets.wsServerCloseAll.failed` or `sockets.wsServerCloseAll.args`.

This call does not wait for peer CLOSE handshakes or descriptor cleanup. Subscribe
to each peer's `close` event if the application needs to observe completion. The
listener is stopped as part of this operation; use `wsServerClose(peerId)` when
you want to close an individual peer while leaving the listener active.

A `false` result is a flow-control outcome, not a terminal shutdown failure. Use
a scheduler yield between retries so queued frames can drain without busy-waiting:

```flat
allQueued = false
while not allQueued
  allQueued = sockets.wsServerCloseAll(listener)
  if not allQueued
    task.sleep(25)
  end
end
```

A successful retry does not enqueue another CLOSE for peers that accepted one on
an earlier attempt. The listener remains closed throughout the retry sequence.

The outbound budget is shared by every WebSocket server peer in the runtime:
16 MiB / 1024 frames globally, in addition to the 4 MiB / 256 frame limit per
peer. If a peer is closed while it still has queued output, its remaining
encoded-frame allocations are released immediately. This can make capacity
available for a later `wsServerCloseAll()` retry even when other peers remain
backpressured. Peers that already accepted CLOSE remain `closing` (or become
`closed`) and are not sent another CLOSE on subsequent calls.

Runnable example: [`examples/websocket_server_shutdown.fl`](../../examples/websocket_server_shutdown.fl). The first TEXT message requests server shutdown.

### `sockets.wsPeerState(peerId)`

Returns the current lifecycle state of a server peer without changing it. The
peer ID must be a positive numeric server peer handle; client socket IDs and
event source IDs are not accepted as peer handles.

```flat
state = sockets.wsPeerState(peerId)
-- state: 'handshaking', 'open', 'closing', 'closed', 'failed', or 'unknown'
```

The states mean:

- `handshaking`: the peer was accepted but its HTTP Upgrade has not completed.
- `open`: the WebSocket Upgrade completed and the peer accepts operations.
- `closing`: a graceful CLOSE is queued or the transport is being shut down.
- `closed`: the peer's descriptor has been closed. Closed records remain
  queryable until the owning runtime is destroyed.
- `failed`: the Upgrade failed and the peer has not yet been removed from the
  registry by runtime cleanup.
- `unknown`: the ID does not identify a peer in this runtime.

The state is a snapshot; it can change immediately after the call returns.
Invalid argument syntax fails with `sockets.wsPeerState.args`.

### `sockets.wsListenerState(listenerId)`

Returns the lifecycle state of a native server listener:

```flat
state = sockets.wsListenerState(listenerId)
-- state: 'listening', 'closing', 'closed', or 'unknown'
```

`listening` means the listener is accepting connections. `closing` means stop
has begun but descriptor cleanup is not complete. `closed` means the listener
has been closed; its ID remains queryable until runtime destruction. An ID
unknown to this runtime returns `unknown`. The result is a snapshot and does
not reserve the listener or prevent a concurrent stop. Invalid argument
syntax fails with `sockets.wsListenerState.args`.


### `sockets.wsListenerPeers(listenerId)`

Returns a LIST containing the IDs of peers currently owned by the listener. The
list is a point-in-time snapshot; it is not a live view and does not reserve the
peers. Peers whose descriptors have already been closed or whose registry shutdown
has begun are excluded. A peer with a graceful CLOSE queued can still appear
until its queued output flushes and the descriptor closes. A peer can transition
to `closing` or `closed` immediately after the snapshot is returned, so check
`wsPeerState(peerId)` before acting on an individual entry.

```flat
peers = sockets.wsListenerPeers(listener)
count = list.len(peers)
i = 0
while i < count
  peerId = list.get(peers, i)
  io.outln(sockets.wsPeerState(peerId))
  math.calc('i + 1') -> i
end
```

A known listener with no live peers returns an empty list. A listener ID that
was never registered in this runtime fails with `sockets.wsListenerPeers.failed`;
invalid argument syntax fails with `sockets.wsListenerPeers.args`. The runtime
retries a snapshot if new peers arrive during enumeration and reports failure
if the listener keeps growing too quickly to obtain a stable bounded snapshot.

## Events and `task.spawnFor()`

WebSocket events use the common source kind `'socket'`. Register a handler with:

```flat
task.spawnFor(sourceId, 'socket', eventName, #handler, options?, arg1, ...)
```

The first handler parameter receives the event payload. Additional arguments are copied into each handler task. The subscription belongs to the runtime, not to the lifetime of the task that registers it. See [native `task`](task.md) for handler scheduling, queue capacity, overflow policies and `task.stopFor()`.

### Client events

| Event | When published | Payload |
|---|---|---|
| `open` | Client handshake completes | NULL. One-shot event. |
| `receive` | A TEXT or BINARY message arrives | OBJECT `{opcode, data}`; `data` is a binary-safe STRING. Opcode `1` is TEXT and `2` is BINARY. |
| `close` | Client reader/connection closes | NULL. |
| `error` | Connection, transport, frame or bounded receive-queue error | STRING description. |

### Server events

| Event | Source | When published | Payload |
|---|---|---|---|
| `connection` | `sockets.wsSource(listenerId)` | A peer's HTTP Upgrade response has fully flushed | OBJECT `{listenerId, peerId, sourceId}`. |
| `open` | `connection.sourceId` | Peer handshake has completed | NULL. |
| `receive` | `connection.sourceId` | A complete TEXT/BINARY message arrives | OBJECT `{opcode, data}`; `data` is a binary-safe STRING. |
| `close` | `connection.sourceId` | Peer descriptor has been closed | NULL. |
| `error` | `connection.sourceId` | Post-upgrade transport, protocol or bounded-queue error | STRING description. |

The server handles WebSocket control frames internally: PING is answered with PONG through the nonblocking outbound queue, and a received CLOSE is echoed and the peer is closed after queued output is flushed. PING/PONG control frames are not delivered as FlatL `task.spawnFor()` events. The peer `close` event is published after descriptor closure.

### Subscribe to a client

```flat
wsId = sockets.wsConnect('ws://127.0.0.1:8765')
openSub = task.spawnFor(wsId, 'socket', 'open', #onOpen, wsId)
receiveSub = task.spawnFor(wsId, 'socket', 'receive', #onReceive, {
  mode: 'serial',
  queueCapacity: 64,
  overflow: 'dropOldest'
})
closeSub = task.spawnFor(wsId, 'socket', 'close', #onClose)
errorSub = task.spawnFor(wsId, 'socket', 'error', #onError)

#onOpen(event, socketId)
  io.outln('WebSocket opened')
  sockets.wsSend(socketId, 'hello')
  OK

#onReceive(event)
  io.outln(event.opcode)
  io.outln(event.data)
  OK

#onClose(event)
  io.outln('WebSocket closed')
  OK

#onError(event)
  io.outln(event)
  OK
```

Passing `wsId` as a bound argument to `onOpen` is intentional: event handlers run in fresh tasks/VMs and receive their event payload followed by the explicitly bound arguments. Send after `open` so the same program works with the asynchronous browser handshake.

### Subscribe to server peers

A listener has one stable `connection` event source. Each completed connection
notification contains a distinct `peerId` and `sourceId`; register peer handlers
inside the connection callback so each client receives its own subscriptions.
The additional `peerId` argument is bound to each callback task explicitly.

The runnable multi-client example is [`examples/websocket_server_multi_client.fl`](../../examples/websocket_server_multi_client.fl). The lifecycle query example is [`examples/websocket_server_state.fl`](../../examples/websocket_server_state.fl).
It accepts multiple simultaneous clients, installs independent `open`, `receive`,
`close` and `error` handlers for every peer, and echoes TEXT messages to the
originating peer only. The listener and each peer have separate event sources;
there is no shared receive subscription that can mix messages between clients.

```flat
listener = sockets.wsListen('127.0.0.1', 8765, 128)
listenerSource = sockets.wsSource(listener)
connectionSub = task.spawnFor(listenerSource, 'socket', 'connection', #onConnection)

#onConnection(connection)
  peerId = connection.peerId
  peerSource = connection.sourceId
  openSub = task.spawnFor(peerSource, 'socket', 'open', #onPeerOpen, peerId)
  receiveSub = task.spawnFor(peerSource, 'socket', 'receive', #onPeerMessage, peerId)
  closeSub = task.spawnFor(peerSource, 'socket', 'close', #onPeerClose, peerId)
  errorSub = task.spawnFor(peerSource, 'socket', 'error', #onPeerError, peerId)
  OK

#onPeerOpen(event, peerId)
  io.outln('peer opened')
  OK

#onPeerMessage(event, peerId)
  queued = sockets.wsServerSend(peerId, event.data)
  io.outln(queued)
  OK

#onPeerClose(event, peerId)
  io.outln('peer closed')
  OK

#onPeerError(event, peerId)
  io.outln(event)
  OK
```

This compact example intentionally handles TEXT echo. For BINARY payloads, use
`sockets.wsServerSendBinary(peerId, event.data)` so the original binary bytes,
including embedded zero bytes, are preserved. Call `sockets.wsServerClose(peerId)`
when the application wants to initiate a graceful server-side close; received
client CLOSE frames are already handled by the runtime's control-frame path.

### Event buffering and execution model

- A client's one-shot `open` event is retained until the first matching `socket/open` subscription. If the connection closes before that subscription, the retained `open` is discarded.
- Incoming client `receive` frames are buffered FIFO until the first matching `socket/receive` subscription. The pre-subscription buffer is bounded to 256 frames per source and 4096 frames per runtime.
- Listener `connection` events and peer `open`/`receive` events are retained before the first matching subscription. `close` and `error` are not replayed when no matching subscription exists, so register those handlers as soon as the connection handler runs.
- The server's scheduler-side native event bridge is bounded to 2048 events and 16 MiB of payload. A full subscriber queue using `wait` retains the pending native event for retry; consuming a subscription event wakes the scheduler.
- If a transport's pre-subscription receive limit is exceeded, it publishes an `error` and terminates the connection rather than silently dropping data or growing memory without limit.
- If the retained backlog exceeds a new subscription's queue capacity, the default `wait` policy rejects that subscription. Use `dropOldest` or `dropNewest` if accepting a smaller queue is intentional.
- `mode: 'serial'` processes one handler at a time in event order. `mode: 'parallel'` and `maxActive` allow concurrent handling when messages are independent. Queue overflow policies are `wait`, `dropOldest`, `dropNewest`, and `error`; see [native `task`](task.md).

Neither the native I/O thread nor browser WebSocket callback executes FlatL code. The producer queues native/runtime event data; the cooperative scheduler creates handler tasks. In FLEditor WASM, the runner uses Asyncify to yield to the browser and resume scheduling while the root task waits for event-driven work.

## Application-level request/ACK protocol

WebSocket send success is not an application acknowledgement. `wsSend()` reports that the client transport accepted the send operation; `wsServerSend()` reports that the server accepted the frame into its bounded output queue. Neither proves that the remote application processed the request. For that, define an application protocol with a request ID and a matching ACK message.

The paired examples implement a simple TEXT protocol:

- Request: `REQ|messageId|payload`
- Acknowledgement: `ACK|messageId`

The client subscribes to `open` before sending (so it also works with the asynchronous browser handshake), waits for the matching ACK, and retries up to three times after 100 ms timeouts. The server uses a serial receive subscription per peer and remembers the last processed message ID. A duplicate retry is acknowledged again without repeating the application operation. The example intentionally has one in-flight request per client; a production protocol with concurrent/out-of-order requests should use a bounded cache of recent IDs rather than only the last ID.

Both sides use `task.sleep(milliseconds)` to yield while waiting; other runtime tasks and event handlers continue to run. The server retries a queued ACK on bounded-output backpressure. The server stops its receive subscription on the peer close event before destroying the per-peer Channel, so the Channel is not released while an event handler still holds it. The client example is a one-shot runtime task; its temporary Channel is released by runtime cleanup after the event handlers drain.

Runnable examples:

- [`examples/websocket_server_request_ack.fl`](../../examples/websocket_server_request_ack.fl) — native FlatRuntime server on `127.0.0.1:8766`.
- [`examples/websocket_client_request_ack.fl`](../../examples/websocket_client_request_ack.fl) — client for the paired server; uses the `open` event and can run with native libcurl WebSocket support or the FLEditor browser transport.

The server deliberately waits 150 ms before sending the first ACK to demonstrate why the client retries. Remove that delay in an application that does not need to simulate slow processing.

## Platform support and build notes

- Native WebSocket client support requires `http=1` and a libcurl build advertising both `ws` and `wss`.
- Native WebSocket server support is controlled separately by `FLAT_WITH_WS_SERVER=1`; it is not implied by `wsSupported()`.
- `http*` in the build recipe means FlatL links the system libcurl; it does not compile or bundle curl. `pkg-config libcurl` supplies headers and linker flags.
- FLEditor WASM enables `FLAT_WITH_WEBSOCKET=1` with `FLAT_WASM_BROWSER_WEBSOCKET=1` and uses the browser WebSocket API instead of libcurl. It does not require pthreads. Client connection establishment is asynchronous and browser CSP/mixed-content policies still apply. Browser WASM does not implement `wsListen()`.
- The `sockets` and `task` natives require a runtime task bridge. Standalone VM execution without a runtime task bridge cannot use these operations.
- Native client handshake is synchronous; browser client handshake is asynchronous. Native send has a fixed 10-second timeout; browser `WebSocket.send()` queues data synchronously and has no configurable send timeout.
- TCP and UDP are not implemented by this module yet.

## Testing

The runtime-owned FlatL bridge probe is:

```bash
bin/run_tests 'flvm[75]' -v -e
```

It creates a `FlatRuntime`, starts a root task and child tasks, checks `sockets.wsSupported()`, and opens/stops a loopback listener on an ephemeral port. The listener connection event path is covered by:

```bash
bin/run_tests 'flvm[94]' -v -e
```

The WebSocket server registry, transport and event bridge are covered by the focused `flvm[85-105]` range. Aggregate outbound-budget recovery across multi-peer shutdown is covered by `flvm#104`; deterministic per-peer close-all retry is covered by `flvm#103`; runtime teardown with queued output and an in-flight I/O callback is covered by `flvm#105`. The request/ACK protocol and per-peer Channel cleanup are covered by `flvm#102`; scheduler timers are covered by `flvm#101`. These tests run through the repository's `bin/run_tests` framework. A standalone `bin/flvm` or `bin/flatl crun` invocation does not install the runtime socket task bridge.


### Runtime teardown versus graceful WebSocket shutdown

Destroying a `FlatRuntime` is a forceful cleanup boundary: the runtime stops
and joins its I/O service before destroying the WebSocket registry, then closes
remaining descriptors and discards queued outbound frames. It does not flush
those frames or guarantee delivery of a CLOSE frame. If graceful peer shutdown
is required, call `sockets.wsServerCloseAll(listenerId)`, retry while it returns
`false` due to backpressure, and wait until the peers report `closed` before
destroying the runtime. The I/O service join ensures callbacks already in
progress finish before registry-owned state is released.
