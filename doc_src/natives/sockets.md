# Native module `sockets`

The `sockets` module provides runtime-owned raw TCP client/server streams, UDP datagrams, and WebSocket client/server connections. TCP is part of the native runtime and does not depend on the optional HTTP/WebSocket build. WebSocket client transports are platform-specific: native builds use linked libcurl, while FLEditor WASM uses the browser JavaScript `WebSocket` API. The WebSocket server listener and all raw TCP/UDP operations are native-only. Client and server events use the same `FlatRuntime` socket event broker and the `task.spawnFor()` API.

Declare the modules in the source header:

```flat
use native sockets
use native task
```

Socket operations require FlatL code to run in a task owned by `FlatRuntime`. A standalone VM invocation (`bin/flvm`, `bin/flatl run`, or `bin/flatl crun`) does not install this task bridge. Use a runtime host that creates a `FlatRuntime` and drives its scheduler.

## API inventory

These are all functions currently registered by the `sockets` native module. TCP and WebSocket use separate APIs and resource registries. Client socket IDs, server peer IDs, listener IDs, and event source IDs are distinct numeric handle types and are not interchangeable.

| Function | Arguments | Return value | Applies to | Summary |
|---|---|---|---|---|
| `sockets.tcpConnect(host, port, timeoutMs?)` | host STRING, port NUMBER, optional timeout NUMBER | NUMBER — client `socketId` | TCP client | Starts a nonblocking TCP connection; hostname resolution is asynchronous. |
| `sockets.tcpPeerSource(socketId)` | client socket ID NUMBER | NUMBER — `sourceId` | TCP client | Returns the event source for `open`, `receive`, `error`, and `close`. |
| `sockets.tcpListen(host, port, backlog?)` | bind host STRING, port NUMBER, optional backlog NUMBER | NUMBER — `listenerId` | TCP server | Starts a native nonblocking TCP listener; port `0` requests an ephemeral port. |
| `sockets.tcpSource(listenerId)` | listener ID NUMBER | NUMBER — `sourceId` | TCP server | Returns the event source for accepted `connection` events. |
| `sockets.tcpBoundPort(listenerId)` | listener ID NUMBER | NUMBER — bound port | TCP server | Returns the actual local port, including an ephemeral port selected for port `0`. |
| `sockets.tcpStop(listenerId)` | listener ID NUMBER | BOOL | TCP server | Stops accepting new connections; existing peers remain open. |
| `sockets.tcpSend(peerId, bytes)` | client socket ID or server peer ID NUMBER, binary-safe STRING | BOOL | TCP client/server | Queues bytes in order; returns false on bounded outbound-queue backpressure. |
| `sockets.tcpShutdownWrite(peerId)` | client socket ID or server peer ID NUMBER | BOOL | TCP client/server | Queues a write-side FIN after previously accepted bytes flush; reads may continue. |
| `sockets.tcpClose(peerId)` | client socket ID or server peer ID NUMBER | BOOL | TCP client/server | Force-closes the peer and discards queued output. |
| `sockets.tcpPeerState(peerId)` | client socket ID or server peer ID NUMBER | STRING | TCP client/server | Returns `connecting`, `open`, `read-eof`, or `unknown`. |
| `sockets.tcpListenerState(listenerId)` | listener ID NUMBER | STRING | TCP server | Returns `listening`, `stopped`, or `unknown`. |
| `sockets.udpBind(host, port)` | bind host STRING, port NUMBER | NUMBER — `socketId` | UDP | Binds a nonblocking datagram socket; port `0` requests an ephemeral port. |
| `sockets.udpSource(socketId)` | socket ID NUMBER | NUMBER — `sourceId` | UDP | Returns the event source for `receive`, `error`, and `close`. |
| `sockets.udpBoundPort(socketId)` | socket ID NUMBER | NUMBER — bound port | UDP | Returns the actual local port. |
| `sockets.udpSendTo(socketId, host, port, bytes)` | socket ID, destination host, destination port, binary-safe STRING | BOOL | UDP | Sends one datagram; queues it when the nonblocking socket would block and returns false only when a bounded queue cannot accept it. Destination hostnames are resolved asynchronously on a bounded runtime worker pool; a true return means the datagram or resolution job was accepted locally, not delivered. |
| `sockets.udpClose(socketId)` | socket ID NUMBER | BOOL | UDP | Closes the datagram socket. |
| `sockets.udpState(socketId)` | socket ID NUMBER | STRING — `bound` or `unknown` | UDP | Reports whether the handle is active. |
| `sockets.wsSupported()` | none | BOOL | Client | Checks whether the linked libcurl backend supports the plain `ws://` client transport. Native `wss://` uses the separate OpenSSL backend. |
| `sockets.wsConnect(url, connectTimeoutMs?, maxFrameBytes?)` | URL STRING; optional timeout and frame limit NUMBERS | NUMBER — `socketId` | Client | Connects to a `ws://` or `wss://` endpoint. Prefer `wss.connect()` when the application requires TLS explicitly. |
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

Client socket IDs and server peer IDs are different resource types. `wsSend()`, `wsSendBinary()` and `wsClose()` operate only on client socket IDs; use `wsServerSend()`, `wsServerSendBinary()` and `wsServerClose()` for accepted server peers. Use `wsServerCloseAll()` to stop a listener and gracefully close its current peers. Server sends are nonblocking and use bounded per-peer and per-runtime queues. `tcpConnect(host, port, timeoutMs?)` accepts a hostname or numeric IPv4/IPv6 address; the optional timeout defaults to 10,000 ms and is bounded to 1–300,000 ms. This is also the signature advertised by the native registry. A `tcpConnect()` return value is only a local handle allocation: it does not mean the connection is already open. Subscribe to `open`/`error` and inspect `tcpPeerState()` when lifecycle state matters.

## Raw TCP API

Raw TCP is a byte stream, not a message protocol. TCP does not preserve the
boundaries of application writes: one `tcpSend()` can be observed as multiple
`receive` events, and several writes can be coalesced into one event. If an
application needs records, define framing (for example a fixed-size header,
length prefix, delimiter with escaping, or an application protocol).

All TCP operations require a task running inside a `FlatRuntime`. They are
available on native builds; browser WASM does not expose arbitrary TCP sockets.
TCP uses the runtime-owned nonblocking I/O service and bounded queues. The I/O
thread publishes events but never executes FlatL handlers.

### `sockets.tcpConnect(host, port, timeoutMs?)`

Starts a client connection and returns a positive `socketId` immediately. The
connection proceeds asynchronously; subscribe to `open` and `error` before
waiting for completion. `host` accepts numeric IPv4/IPv6 addresses and hostnames.

| Argument | Type | Default | Valid range / meaning |
|---|---|---:|---|
| `host` | STRING | — | Non-empty IPv4/IPv6 address or hostname. |
| `port` | NUMBER | — | Whole number from `1` to `65535`. |
| `timeoutMs` | NUMBER | `10000` | Whole milliseconds from `1` to `300000`; one deadline covers DNS and all connect attempts. |

Hostnames are resolved by two runtime-owned workers and a queue of at most 32
pending jobs. Up to 16 unique IPv4/IPv6 candidates are retained and attempted
in resolver order. The same monotonic deadline applies across DNS and candidate
fallback. Queue saturation or invalid setup fails the native call. A completed
connection publishes `open`; a terminal connect failure publishes `error`
followed by `close`. `tcpClose()` logically cancels queued or active resolver
work; an OS `getaddrinfo()` already in progress is not interruptible, so runtime
teardown joins the worker after the OS call returns.

```flat
socketId = sockets.tcpConnect('localhost', 8766, 5000)
peerSource = sockets.tcpPeerSource(socketId)
openSub = task.spawnFor(peerSource, 'socket', 'open', #onOpen, socketId)
receiveSub = task.spawnFor(peerSource, 'socket', 'receive', #onReceive)
errorSub = task.spawnFor(peerSource, 'socket', 'error', #onError)
closeSub = task.spawnFor(peerSource, 'socket', 'close', #onClose)

#onOpen(event, socketId)
  queued = sockets.tcpSend(socketId, 'hello')
  io.outln(queued)
  OK
```

`tcpConnect()` returns the client socket handle, not the event source; call
`tcpPeerSource()` to obtain the source used by `task.spawnFor()`. The runtime
buffers socket events published before the first matching subscription: `open`
is replayed once, while `receive`, `connection`, `error`, and `close` use a
bounded pre-subscription queue (up to 256 events per source and 4096 total).
This closes the race where a fast local connect or immediate TLS verification
failure completes before FlatL has installed its event handlers. Events are
replayed only to the first matching subscription; later subscriptions do not
receive duplicates. `error` is published before the terminal `close`, but
handlers for separate event names are independently scheduled and may execute
in a different order; do not infer publication order from callback execution
order.

### `sockets.tcpPeerSource(socketId)`

Returns the stable event source associated with a client socket. It is valid
while the peer record is owned by the runtime. Subscribe to `open`, `receive`,
`error`, and `close` events. The `open` event is a one-shot notification; the runtime retains it until the
first matching subscription. Events published before their first matching
subscription are retained in a bounded per-source/per-event queue for
`receive`, `connection`, `error`, and `close` as well. This allows callers to
obtain the source and install subscriptions immediately after `tcpConnect()` or
`tls.connect()` without losing a very fast terminal event. The replay queue is
bounded to 256 events per source/event and 4096 events per runtime. A replayed
`close` marks the source closed, and no later events are accepted for that
source. The client peer's `open` event has a null payload; connection metadata
is not currently exposed as a separate client event object.

```flat
peerSource = sockets.tcpPeerSource(socketId)
openSub = task.spawnFor(peerSource, 'socket', 'open', #onOpen)
```

Invalid or unknown socket IDs fail with `sockets.tcpPeerSource.args` or
`sockets.tcpPeerSource.peer`.

### `sockets.tcpListen(host, port, backlog?)`

Creates a native TCP listener and returns a positive `listenerId`.

| Argument | Type | Default | Valid range / meaning |
|---|---|---:|---|
| `host` | STRING | — | Numeric IPv4/IPv6 bind address, or `*` for IPv4 wildcard bind. |
| `port` | NUMBER | — | Whole number from `0` to `65535`; `0` requests an ephemeral port. |
| `backlog` | NUMBER | `128` | Whole number from `1` to `1024`. |

```flat
listenerId = sockets.tcpListen('127.0.0.1', 8766, 128)
listenerSource = sockets.tcpSource(listenerId)
connectionSub = task.spawnFor(listenerSource, 'socket', 'connection', #onConnection)
```

The listener begins accepting asynchronously. `listenerId` is not a peer ID or
event source ID. Use `tcpBoundPort()` to discover the actual port when `0` was
requested. A listener can accept multiple simultaneous peers; each accepted
peer receives its own `socketId` and event `sourceId`.

### `sockets.tcpSource(listenerId)`

Returns the stable event source for the listener's `connection` events. The
connection callback receives an OBJECT with `transport`, `listenerId`,
`socketId`, `sourceId`, `remoteAddress`, `remotePort`, `localAddress`, and
`localPort`. Subscribe to each peer's events inside the connection handler.

```flat
#onConnection(connection)
  peerId = connection.socketId
  peerSource = connection.sourceId
  receiveSub = task.spawnFor(peerSource, 'socket', 'receive', #onPeerData, peerId)
  closeSub = task.spawnFor(peerSource, 'socket', 'close', #onPeerClose)
  errorSub = task.spawnFor(peerSource, 'socket', 'error', #onPeerError)
  OK
```

### `sockets.tcpBoundPort(listenerId)`

Returns the actual local TCP port assigned to a listener. This is especially
useful when the listener was created with port `0`, allowing a client or test
to connect without hard-coding an available port.

```flat
listenerId = sockets.tcpListen('127.0.0.1', 0)
port = sockets.tcpBoundPort(listenerId)
io.outln(port)
```

Unknown listeners fail with `sockets.tcpBoundPort.listener`; malformed IDs
fail with `sockets.tcpBoundPort.args`.

### `sockets.tcpStop(listenerId)`

Stops accepting new connections and closes the listening descriptor. It does
not close peers that were already accepted; those peers can continue sending
and receiving until they close or the runtime is destroyed.

```flat
stopped = sockets.tcpStop(listenerId)
```

Returns `true` when the listener is stopped. This is not a graceful close of
all clients. There is no TCP `tcpServerCloseAll()` API in the current module;
track peer IDs from `connection` events and close them individually if needed.

### `sockets.tcpSend(peerId, bytes)`

Queues the exact bytes for a client socket or accepted server peer. The payload
must be a FlatL STRING; its stored byte length is used, so embedded NUL and
non-text bytes are preserved. Accepted calls are sent in order. The function
is nonblocking and returns `true` when the complete payload is accepted into
bounded output queues, or `false` when backpressure prevents accepting it.
A `true` result is not proof of remote receipt or application processing.
Retry a `false` result only when the application has a suitable retry/wakeup
strategy; do not spin in a tight loop.

```flat
queued = sockets.tcpSend(peerId, event.data)
queued == true #.accepted
jump #backpressure
#or.#accepted
  OK
#backpressure
  io.outln('TCP output queue is full; retry later')
  OK
```

Current outbound limits are 1 MiB per peer and 16 MiB across the runtime.
Rejected payloads are not partially accepted.

### `sockets.tcpShutdownWrite(peerId)`

Requests an orderly write-half shutdown. A FIN is sent only after bytes already
accepted by `tcpSend()` have flushed. The peer can still receive data from the
remote side after its local write side is shut down. This is useful for
request/response protocols where the client signals that it has finished
sending but still expects a response.

```flat
sockets.tcpSend(peerId, requestBytes)
sockets.tcpShutdownWrite(peerId)
```

Returns `true` when the shutdown request is accepted. Further sends on that
write side are rejected. This does not close the read side.

### `sockets.tcpClose(peerId)`

Force-closes a client socket or accepted server peer. It does not wait for
queued output to flush and does not promise remote delivery. It also logically
cancels a pending client connection or hostname resolution; an already-running
OS resolver call may finish later, but its result is discarded after the peer
ID is rechecked.

```flat
closed = sockets.tcpClose(peerId)
```

Returns `true` on successful close. Use `tcpShutdownWrite()` instead when the
application needs to flush queued bytes and half-close gracefully.

### `sockets.tcpPeerState(peerId)`

Returns a STRING snapshot:

- `connecting` — a client connection is still resolving or establishing;
- `open` — the peer can currently transfer data;
- `read-eof` — the remote write side has closed; local writes may still work;
- `unknown` — the ID is not a live peer in this runtime.

```flat
state = sockets.tcpPeerState(peerId)
```

This is an instantaneous snapshot, not a reservation; the peer can transition
immediately after the call.

### `sockets.tcpListenerState(listenerId)`

Returns `listening`, `stopped`, or `unknown`. `stopped` means the listener no
longer accepts new peers; it says nothing about peers accepted earlier.

```flat
state = sockets.tcpListenerState(listenerId)
```

## TCP events and stream behavior

TCP events use source kind `'socket'`, the same scheduler bridge as WebSocket,
but their payloads are stream-oriented:

| Event | Source | Payload | Meaning |
|---|---|---|---|
| `connection` | `tcpSource(listenerId)` | OBJECT with `listenerId`, `socketId`, `sourceId`, local/remote address and port, `transport:'tcp'` | A new server peer was accepted. |
| `open` | peer source | NULL | A client connect completed or accepted server peer became available. |
| `receive` | peer source | OBJECT `{transport:'tcp', data, eof}` | A stream chunk arrived, or `eof:true` indicates remote write-side FIN. |
| `error` | peer source | OBJECT `{transport:'tcp', operation, category, message}` | A terminal or operation-specific transport failure. |
| `close` | peer source | NULL | The peer was closed. |

For `receive`, a non-empty `data` value is a binary-safe STRING. `eof` is
`false` for data chunks and `true` for read-side EOF. TCP can deliver data and
EOF as separate events. Do not treat EOF as an immediate full-duplex close:
the local write side can remain usable. A terminal local close produces the
peer `close` lifecycle event.

The event broker applies bounded subscription queues. With a `wait` subscriber
queue full, TCP retains at most one pending read chunk (up to 16 KiB) per peer,
pauses READ readiness and retries publication after the scheduler consumes an
event. A hard `error` overflow or failure to retain/re-arm closes the peer
rather than silently dropping stream bytes. The runtime outbound limits are
1 MiB per peer and 16 MiB globally.

## Paired raw TCP examples

The repository contains a runnable echo pair:

- [`examples/raw_tcp_server_echo.fl`](../../examples/raw_tcp_server_echo.fl) — listens on `127.0.0.1:8766`, accepts multiple clients, and echoes every received byte chunk to the same peer.
- [`examples/raw_tcp_client_echo.fl`](../../examples/raw_tcp_client_echo.fl) — connects to `localhost:8766`, waits for `open`, sends a request and accumulates the echoed stream until it matches the request.

Run both under separate native hosts that each create and schedule a
`FlatRuntime`: start the server host first, then the client host. The server
prints the selected bound port. The client uses `localhost`, so the runtime's
asynchronous DNS path is exercised even though the server binds explicitly to
IPv4 loopback. Both programs need a runtime host; running them directly with a
standalone VM command does not install the socket task bridge.

The echo server handles arbitrary stream chunks, but the client example uses a
single short text payload for clarity. Real protocols should add message framing
and handle partial logical messages across multiple `receive` events. For
binary protocols, use byte strings from the native `bytes` module; `tcpSend()`
will preserve embedded zero bytes.

## WebSocket client API

### `sockets.wsSupported()`

Returns `true` when the runtime bridge is present and the plain `ws://` client transport is available. On native builds, this checks whether linked libcurl advertises its `ws` protocol. Native `wss://` support is independent: it is provided by the OpenSSL transport when TLS is enabled. In browser WASM, support requires the browser's `WebSocket`, `TextEncoder`, and `TextDecoder` APIs.

This function checks **client transport support only**. It does not report whether the native WebSocket server listener was included in the build. Browser security policy (CSP, mixed-content rules, and server origin policy) can still prevent an individual browser connection.

```flat
supported = sockets.wsSupported()
io.outln(supported)
```

The call requires a runtime-owned task. If the socket task bridge is absent, it fails with `sockets.runtime`.

### Secure WebSocket client (`wss.connect()`)

Use the separate `wss` module when the application must require an encrypted
WebSocket endpoint rather than accepting either WebSocket scheme:

```flat
use native wss
use native sockets

socketId = wss.connect('wss://service.example.com/events', 10000, 1048576)
```

`wss.connect(url, connectTimeoutMs?, maxFrameBytes?)` accepts only a non-empty
`wss://` URL. It uses the same runtime-owned WebSocket client lifecycle as
`sockets.wsConnect()`, including asynchronous `open`, `receive`, `error`, and
`close` events. Native builds use the OpenSSL-backed WSS transport directly;
libcurl's `ws`/`wss` protocol support is not required. The client verifies the
server certificate against the system/default CA trust store and verifies the
URL hostname (also sent as TLS SNI). Browser WASM uses the browser WebSocket
implementation and browser certificate policy. The TLS handshake and WebSocket
HTTP Upgrade complete before `open` is published. Application code sees only
WebSocket frames, never TLS ciphertext.

The returned client socket ID is used with the existing
`sockets.wsSend()`, `sockets.wsSendBinary()`, and `sockets.wsClose()` methods.
The WSS entry point deliberately rejects `ws://` URLs; use
`sockets.wsConnect()` for an unencrypted or scheme-selectable WebSocket client.
The `wss` module also exposes `wss.listen()` for native secure WebSocket
servers. The server TLS handshake completes before HTTP Upgrade; accepted peers
are published only after the encrypted `101 Switching Protocols` response has
flushed. The server uses the same event-source and queued frame APIs as `ws.listen()`.

A runnable client example is provided at `examples/wss/client_echo.fl`, and a
secure echo server at `examples/wss/server_echo.fl`.

### Secure WebSocket server (`wss.listen()`)

```flat
use native wss
use native sockets
use native task

listener = wss.listen('0.0.0.0', 8443, 'server-cert.pem', 'server-key.pem', 128)
listenerSource = sockets.wsSource(listener)
connectionSub = task.spawnFor(listenerSource, 'socket', 'connection', #onConnection)
```

`wss.listen(host, port, certificateFile, privateKeyFile, backlog?)` creates a
native TLS WebSocket listener and returns its numeric `listenerId`. Port `0`
requests an OS-assigned ephemeral port. The listener takes an independent
snapshot of the server TLS context, so the certificate/key files are loaded
when the listener is created. `sockets.wsSource(listenerId)` subscribes to
completed WebSocket connections; `sockets.wsStop(listenerId)` stops accepting.
Use `sockets.wsServerSend()`, `sockets.wsServerClose()` and the ordinary peer
state/event APIs for accepted peers. TLS handshake and HTTP Upgrade are
automatic; FlatL handlers see WebSocket frames, never TLS ciphertext.

The secure server requires a native build with TLS and native WebSocket server
support. It is not available in browser WASM or in builds with TLS disabled.

The public server path is covered by `flvm#227`: it starts a FlatL `wss.listen()`
server and connects two independent OpenSSL TLS/WebSocket clients. The test
checks certificate and hostname verification, HTTP Upgrade, TEXT and binary
messages (including embedded NUL bytes), PING/PONG, client-initiated CLOSE,
server `wsServerCloseAll()`, TLS `close_notify`, and a peer that disconnects
mid-handshake. Run the focused check with:

```sh
bin/run_tests 'flvm[222-227]' -v -e
```

The native `wss.connect()` client uses the OpenSSL-backed transport and does
not depend on libcurl advertising `ws` or `wss`. `ws.connect()` remains on the
libcurl WebSocket backend and still depends on the linked libcurl build's `ws`
protocol support. The transport uses nonblocking sockets and one monotonic
deadline across TCP connection attempts, TLS handshake, HTTP Upgrade and each
WebSocket receive operation. Partial TLS records or incomplete WebSocket frames
therefore return at the receive deadline instead of holding the event-reader
thread in a blocking TLS read; this keeps graceful socket/runtime shutdown
responsive. DNS name resolution still uses the platform `getaddrinfo()` call
and is not independently cancellable.

`flvm#228` exercises the native WSS transport against a local TLS/WebSocket
peer, including trust-store and hostname verification. `flvm#229` exercises the
complete public FlatL `wss.connect()` path, including runtime socket
registration, `open`/`receive` event delivery, automatic PONG response to a
server PING, and TEXT echo. The native WSS receiver reassembles fragmented TEXT
and BINARY messages, permits control frames between data fragments, and applies
`maxFrameBytes` to the complete message. A received CLOSE payload is echoed
unchanged (including its status code and reason); TLS shutdown still completes
when the WebSocket CLOSE has already been sent. `flvm#230` checks incomplete
frame deadlines, stalled TLS handshake timeout, hostname mismatch and invalid
`Sec-WebSocket-Accept`, as well as interleaved PING during fragmented TEXT,
large fragmented BINARY payload integrity and CLOSE status/reason preservation.
The `flvm#227` test continues to validate the public server API with independent
OpenSSL clients.

Native WSS client cleanup sends a WebSocket CLOSE when one has not already been
sent, then performs the TLS `close_notify` exchange. The TLS shutdown is
nonblocking and bounded by the `timeoutMs` passed to `sockets.wsClose()` (or
the internal runtime cleanup timeout); if the peer does not return its TLS
`close_notify` before the deadline, local SSL/socket resources are still
released. This prevents runtime shutdown from waiting indefinitely for an
unresponsive WSS peer. The event reader uses a 100 ms receive deadline, so
stopping an idle client first lets its reader observe the stop request and exit
before the connection is destroyed. `flvm#230` also checks that closing a
connection whose peer is idle remains bounded.

Runtime ownership also covers clients that remain open when the FlatL run ends.
The runtime stops each remaining WebSocket event reader, publishes at most one
terminal `close` event, sends a bounded WebSocket/TLS close, and removes the
client registry entry before destroying the runtime. Runtime-wide CANCEL
performs the same cleanup through the raw-transport shutdown participant;
normal root completion and DRAIN are covered by common run teardown. Terminal
`socket/close` notifications remain publishable during shutdown even though
new application events are rejected, so subscribers can observe resource
termination while the runtime is cancelling. Explicit `sockets.wsClose()`
remains available for applications that want to close a client earlier.
`flvm#231` validates normal teardown with three simultaneous native WSS
clients that the program deliberately leaves open. `flvm#232` validates
runtime-wide CANCEL, verifies that the socket registry reaches zero, and
checks that each client publishes exactly one terminal close event.

Run the focused WSS checks with:

```sh
bin/run_tests 'flvm[222-232]' -v -e
```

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

TCP and WebSocket events use the common source kind `'socket'`. Register a handler with:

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

- Native `ws://` client support requires `http=1` and a libcurl build advertising the `ws` protocol. Native `wss://` client support requires `http=1`, `tls=1`, and OpenSSL; it does not require libcurl WebSocket protocol support.
- Native WebSocket server support is controlled separately by `FLAT_WITH_WS_SERVER=1`; it is not implied by `wsSupported()`.
- `http*` in the build recipe means FlatL links the system libcurl; it does not compile or bundle curl. `pkg-config libcurl` supplies headers and linker flags.
- FLEditor WASM enables `FLAT_WITH_WEBSOCKET=1` with `FLAT_WASM_BROWSER_WEBSOCKET=1` and uses the browser WebSocket API instead of libcurl. It does not require pthreads. Client connection establishment is asynchronous and browser CSP/mixed-content policies still apply. Browser WASM does not implement `wsListen()`.
- The `sockets` and `task` natives require a runtime task bridge. Standalone VM execution without a runtime task bridge cannot use these operations.
- Native client handshake is synchronous; browser client handshake is asynchronous. Native send has a fixed 10-second timeout; browser `WebSocket.send()` queues data synchronously and has no configurable send timeout.
- Raw TCP and UDP are available in native builds through the `tcp*` and `udp*` functions documented above. Browser WASM cannot open arbitrary TCP/UDP sockets.

## Testing

The raw TCP native/runtime regression group is `flvm#107` through `flvm#118`:

```bash
bin/run_tests 'flvm[107-118]' -e -v
```

It covers the nonblocking transport, server event bridge, FlatL native server
and client APIs, binary echo, DNS fallback and deadlines, 16 concurrent clients,
resolver queue saturation, cancellation, active-worker teardown and parallel
resolver lifecycle stress, and compilation of the paired client/server examples (`flvm#118`). The paired examples are documented above.

The runtime-owned FlatL bridge probe is:

```bash
bin/run_tests 'flvm[75]' -v -e
```

It creates a `FlatRuntime`, starts a root task and child tasks, checks `sockets.wsSupported()`, and opens/stops a loopback listener on an ephemeral port. The listener connection event path is covered by:

```bash
bin/run_tests 'flvm[94]' -v -e
```

The WebSocket server registry, transport and event bridge are covered by the focused `flvm[85-105]` range. Aggregate outbound-budget recovery across multi-peer shutdown is covered by `flvm#104`; deterministic per-peer close-all retry is covered by `flvm#103`; runtime teardown with queued output and an in-flight I/O callback is covered by `flvm#105`. The request/ACK protocol and per-peer Channel cleanup are covered by `flvm#102`; scheduler timers are covered by `task#101`. These tests run through the repository's `bin/run_tests` framework. A standalone `bin/flvm` or `bin/flatl crun` invocation does not install the runtime socket task bridge.


### Runtime teardown versus graceful WebSocket shutdown

Destroying a `FlatRuntime` is a forceful cleanup boundary: the runtime stops
and joins its I/O service before destroying the WebSocket registry, then closes
remaining descriptors and discards queued outbound frames. It does not flush
those frames or guarantee delivery of a CLOSE frame. If graceful peer shutdown
is required, call `sockets.wsServerCloseAll(listenerId)`, retry while it returns
`false` due to backpressure, and wait until the peers report `closed` before
destroying the runtime. The I/O service join ensures callbacks already in
progress finish before registry-owned state is released.

## Running the TCP echo client and server together

The repository includes a paired, real TCP example:

- [`examples/raw_tcp_server_echo.fl`](../../examples/raw_tcp_server_echo.fl) listens on `127.0.0.1:8766`, accepts multiple peers and echoes every received byte chunk.
- [`examples/raw_tcp_client_echo.fl`](../../examples/raw_tcp_client_echo.fl) connects to `localhost:8766`, waits for `open`, sends a payload, accumulates receive chunks until the complete echo is available, and cleans up its subscriptions and Channel.

These programs need a host that owns a persistent `FlatRuntime` and drives
`flat_runtime_schedule()`. The ordinary `bin/flvm` command is a direct VM
runner and does not provide the Task/Channel runtime bridge required by
`task.spawnFor()`.

On POSIX native hosts (including Linux and Termux), build the demonstration
supervisor and run both bytecode programs in separate processes:

```sh
make all
make raw-tcp-echo-demo

# Prefer the platform-provided temporary directory (Termux sets TMPDIR).
# Fall back to a repository-local directory when TMPDIR is not defined.
demo_tmp="${TMPDIR:-$PWD/.flatl_run_tmp}"
mkdir -p "$demo_tmp"

bin/flc -o "$demo_tmp/raw_tcp_server_echo.fb" examples/raw_tcp_server_echo.fl
bin/flc -o "$demo_tmp/raw_tcp_client_echo.fb" examples/raw_tcp_client_echo.fl
bin/raw_tcp_echo_demo "$demo_tmp/raw_tcp_server_echo.fb" "$demo_tmp/raw_tcp_client_echo.fb"
```

Expected final output:

```text
TCP echo received and verified:
hello from FlatL TCP client
TCP demo client completed successfully
RAW TCP CLIENT/SERVER DEMO: PASS
```

The supervisor starts a server process, runs the client in a second process,
and stops the server after the client exits. It is a small demonstration host,
not a general-purpose daemon or an embeddable runtime API. The listener port is
fixed at `8766`; ensure it is available before running. The demonstration host
currently uses POSIX process APIs and is not built on native Windows. The FlatL
TCP client and server APIs themselves are not restricted to this supervisor.

`flvm#119` compiles both FlatL programs and runs the paired demonstration on
POSIX hosts as part of the existing `bin/run_tests` suite.

## Raw UDP datagrams

Native FlatRuntime builds expose UDP datagrams separately from TCP streams and
WebSocket frames. Each successful receive publishes exactly one
`socket/receive` event on the source returned by `sockets.udpSource()`.

| Function | Contract |
|---|---|
| `sockets.udpBind(host, port)` | Binds a nonblocking IPv4/IPv6 UDP socket and returns its runtime-owned numeric ID. Use port `0` to request an ephemeral port. |
| `sockets.udpSource(socketId)` | Returns the socket event source ID for `receive`, `error`, and `close`. |
| `sockets.udpBoundPort(socketId)` | Returns the actual local port assigned by the OS. |
| `sockets.udpSendTo(socketId, host, port, bytes)` | Sends exactly one datagram. Returns `true` when the OS accepts the datagram or the bounded outbound queue accepts it; returns `false` when that queue is full, and raises an error for invalid handles or other failures. |
| `sockets.udpClose(socketId)` | Closes the socket and releases its runtime-owned state. |
| `sockets.udpState(socketId)` | Returns `bound` while the handle is active, otherwise `unknown`. |

`udpBind()` accepts a bind address and port (port `0` asks the OS for an ephemeral port); `udpSource()` returns the event source, and `udpBoundPort()` reports the actual port. `udpState()` returns `bound` while the socket record is active and `unknown` for an ID not active in this runtime. `udpClose()` releases the socket record; it does not retract datagrams already accepted by the OS. A UDP `receive` event is an object containing `transport='udp'`, binary-safe
`data`, `remoteAddress`, `remotePort`, `localAddress`, and `localPort`. Empty
datagrams are valid and produce an empty `data` string. Datagram boundaries
are preserved; the runtime never concatenates packets or splits one packet
into multiple events. A truncated or over-limit datagram is discarded and
reported as an `error` event with `operation='receive'` and
`category='truncated'`.

The runtime accepts UDP payloads up to 65,507 bytes, a portable maximum that fits IPv4 UDP datagrams; larger sends are rejected before socket I/O. `udpSendTo()` reports local OS or bounded-queue acceptance only. Per socket, at most 128 datagrams / 256 KiB may be queued; the runtime-wide limit is 2,048 datagrams / 4 MiB. Empty datagrams count toward the packet limit. Queue-full rejects the whole datagram. Queued datagrams drain in FIFO order when the socket becomes writable. Destination hostnames are resolved asynchronously by the bounded UDP resolver worker pool; numeric IPv4/IPv6 addresses are sent immediately. When a hostname resolves to multiple addresses, the runtime tries candidates until one accepts the datagram; failed intermediate candidates do not publish an error if a later candidate succeeds. A single asynchronous error is published only when no candidate accepts the datagram. It does not guarantee delivery,
ordering, uniqueness, or remote processing. UDP has no sender-side backpressure
for remote peers. If a local subscriber using the `wait` policy is full, the
runtime retains one pending datagram for that socket and temporarily pauses
further reads; the kernel may drop subsequent incoming packets while reads are
paused. Applications requiring reliability, acknowledgements, ordering, or
retransmission must implement those semantics at the application layer.

Example bind and subscribe pattern:

```flatL
socketId = sockets.udpBind('127.0.0.1', 0)
sourceId = sockets.udpSource(socketId)
port = sockets.udpBoundPort(socketId)

receiveTask = task.spawnFor(sourceId, 'socket', 'receive', {
    mode: 'serial',
    handler: {
        show event.remoteAddress
        show event.remotePort
        show event.data
    }
})
```

The runtime-owned UDP event bridge, WAIT-queue recovery, outbound queue saturation and FIFO drain are covered by
`flvm#121`:

```sh
bin/run_tests 'flvm[120-121]' -e -v
```

UDP runtime integration is currently native-host only. Browser WASM cannot open
arbitrary UDP sockets.


### UDP request/reply example

See [`examples/raw_udp_server_reply.fl`](../../examples/raw_udp_server_reply.fl) and [`examples/raw_udp_client_request.fl`](../../examples/raw_udp_client_request.fl) for a native request/reply pair. The server replies with an ordinary application-defined `reply:` message; UDP does not assign special meaning to ACK payloads. Build and run them with `make raw-udp-request-reply-demo` for a manual standalone run. The native host
is not part of `make all` or `make rebuild`; `flvm#125` builds it on demand
when the automated test case runs.
