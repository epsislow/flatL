# Receive backpressure

When a WAIT-policy receive subscriber cannot accept a TLS plaintext fragment,
the runtime retains that fragment and pauses socket reads. After the scheduler
reports consumption, the runtime publishes the retained fragment and resumes
the TLS record pump so additional plaintext already buffered inside the TLS
stream is not stranded. Processing is bounded per resume notification; further
buffered data is continued by subsequent event-consumption notifications.

# TLS

## Current implementation status

The TLS transport exposes the public FlatL server and client natives
`tls.listen()` and `tls.connect()` when built with TLS enabled. Both use the
existing runtime TCP transport and automatic TLS handshakes. HTTPS in `http`
remains independent and unchanged.

### TLS engine

`flat_tls.h` / `src/tls/flat_tls.c` provide OpenSSL contexts and a TLS
connection backed by Memory BIOs. The engine does not create sockets, threads,
or perform blocking network I/O. It exposes handshake, ciphertext feed/drain,
plaintext read/write, state, negotiated version, cipher, and error accessors.

### Bounded stream adapter

`flat_tls_stream.h` / `src/tls/flat_tls_stream.c` add a bounded adapter suitable
for integration with the existing TCP event loop:

- TCP receive chunks can be fed as arbitrary fragments; TLS record boundaries
  are handled by OpenSSL.
- `flat_tls_stream_pump()` advances handshake/decryption without waiting for
  network I/O.
- `flat_tls_stream_write()` encrypts plaintext and reports bounded-output
  backpressure with `FLAT_TLS_WANT_IO`.
- `flat_tls_stream_drain()` exposes ciphertext for the existing TCP send queue.
- `flat_tls_stream_read()` exposes decrypted application bytes.

The adapter bounds both queued plaintext and ciphertext, including encrypted
input waiting in the TLS engine. `flat_tls_stream_feed()` returns `1` when its
bounded encrypted-input budget is full; the caller must retain that TCP chunk
and retry after pumping. The adapter owns no TCP socket; `FlatRuntimeTcp`
attaches one server stream to each accepted TLS-policy peer and drives it from
the existing I/O service.

## Design constraints

- TLS is layered over the existing TCP transport; it must not create a second
  socket abstraction.
- Handshake and record processing are cooperative and nonblocking.
- TCP event callbacks remain responsible for bounded queues, backpressure,
  event publication, and socket lifetime.
- TLS application `receive` events contain decrypted plaintext only. Ciphertext
  remains inside the TLS stream and the ordinary TCP output queue.
- `tcp.send` on a TLS accepted peer queues plaintext and encrypts it through the
  attached stream before bytes enter the socket output queue.
- TLS application queues are bounded and share the runtime-wide queued-byte
  accounting; backpressure returns `1` without discarding accepted plaintext.
- Server-side accepted connections must be configured for TLS before raw
  application bytes can be published; the runtime integration must therefore
  attach TLS policy at listener creation, not race after the connection event.
- TLS contexts must outlive all connections created from them.

## Tests

- `make test-tls-foundation TEST_BIN=/tmp/flatl_tls_foundation`
- `make test-tls-stream TEST_BIN=/tmp/flatl_tls_stream`
- `make test-tls-shutdown TEST_BIN=/tmp/flatl_tls_shutdown`

The stream test exchanges the handshake in tiny fragments and verifies a
plaintext round trip through encrypted TCP-style byte chunks.

## Runtime server transport integration (stage 740)

The TLS-policy listener path now creates a server `FlatTlsStream` before
registering an accepted peer with the existing I/O service. The same
`tcp_io_callback` handles both handshake and application records:

- During handshake, socket bytes are fed as ciphertext and generated
  ciphertext is written through the peer's existing bounded TCP output queue.
- `connection` and `open` are published only after the handshake reaches OPEN
  and the final handshake flight has been flushed.
- After publication, socket ciphertext is fed/pumped and only drained plaintext
  is sent to the existing `receive` event broker.
- `tcp.send` queues plaintext for TLS peers, encrypts it nonblocking, and puts
  resulting ciphertext in the ordinary TCP output queue. Raw TCP send behavior
  is unchanged.
- Receive-event backpressure retains the exact plaintext fragment and pauses
  socket reads until the event broker reports consumption.
- TLS plaintext and ciphertext queues are bounded and included in runtime
  queued-byte accounting.

`tcp.shutdown_write()` on a TLS peer drains queued application plaintext and
ciphertext, emits TLS `close_notify`, flushes that record through the ordinary
TCP output queue, and only then performs the TCP write-half shutdown. Incoming
TLS `close_notify` is consumed by the TLS engine; the application receives EOF
only after the close-notify exchange is complete and buffered plaintext has
been published. TCP EOF without an authenticated TLS `close_notify` is treated
as a TLS truncation/error, not as a clean application EOF. `tcp.close()` remains
an immediate abort/teardown operation; callers that need an orderly half-close
must use `tcp.shutdown_write()` first.

## Public FlatL APIs

### `tls.listen(host, port, certificateFile, privateKeyFile, backlog?)

Creates a native TLS server listener and returns its listener ID. The runtime
loads the PEM certificate and private key, snapshots the immutable server TLS
context into the listener, and performs the TLS handshake automatically for
each accepted peer. The application receives only plaintext socket events and
continues to use the ordinary `sockets` APIs.

| Argument | Type | Default | Meaning |
|---|---|---:|---|
| `host` | STRING | — | Local bind address or hostname. |
| `port` | NUMBER | — | Whole number from `0` to `65535`; `0` requests an ephemeral port. |
| `certificateFile` | STRING | — | Filesystem path to the PEM server certificate (including intermediates when required). |
| `privateKeyFile` | STRING | — | Filesystem path to the PEM private key matching the certificate. |
| `backlog` | NUMBER | `128` | Whole number from `1` to `1024`. |

The returned listener ID is compatible with `sockets.tcpSource()`,
`sockets.tcpBoundPort()`, `sockets.tcpListenerState()`, and
`sockets.tcpStop()`. Accepted peers expose the normal `connection` event with
`socketId` and `sourceId`; subscribe to `receive`, `error`, and `close` using
`task.spawnFor()`. `sockets.tcpSend()` sends plaintext, which the runtime
encrypts automatically for TLS peers. Do not use `sockets.tcpListen()` for a
TLS endpoint: it remains a plain TCP listener.

The certificate and key are loaded by the host process. Paths are relative to
the host process working directory unless absolute. The listener retains its
own context snapshot, so the temporary context created by the native can be
released immediately after listener creation. The API currently supports a
server certificate and private key; client-certificate authentication is not
exposed by this FlatL API yet.

This native is available on native builds compiled with `tls=1`. It is not
available over the virtual TCP simulator or browser WASM.

```flat
use native tls
use native sockets
use native task

#main
  listener = tls.listen('127.0.0.1', 8443, 'certs/server-cert.pem', 'certs/server-key.pem')
  source = sockets.tcpSource(listener)
  connectionSub = task.spawnFor(source, 'socket', 'connection', #onConnection)
  io.outln('TLS listener ready')
  OK

#onConnection(connection)
  receiveSub = task.spawnFor(connection.sourceId, 'socket', 'receive', #onPeerData, connection.socketId)
  OK

#onPeerData(event, socketId)
  event.eof == false #.data
  sockets.tcpSend(socketId, event.data)
  OK

#or.#onPeerData.data
  OK
```

A complete runnable echo server is provided at
`examples/tls/server_echo.fl`.

### `tls.connect(host, port, timeoutMs?, peerHostname?, caFile?)`

Starts an asynchronous TLS client connection and returns a positive `socketId`
immediately. The runtime resolves the destination, connects TCP, and performs
the TLS handshake automatically. The native returns only after the runtime has
created and registered the client peer; it does not mean the TLS connection is
already open. Subscribe to `open` and `error` before waiting for completion. Socket events
published before the first matching subscription are retained by the existing
bounded pre-subscription event queue, so an immediate TLS verification failure
cannot be lost while the caller installs its handlers.

| Argument | Type | Default | Meaning |
|---|---|---:|---|
| `host` | STRING | — | Non-empty hostname or numeric IPv4/IPv6 address used for TCP destination resolution. |
| `port` | NUMBER | — | Whole number from `1` to `65535`. |
| `timeoutMs` | NUMBER | `10000` | Whole milliseconds from `1` to `300000`; one deadline covers DNS, every TCP candidate, and the TLS handshake. |
| `peerHostname` | STRING | `host` | Expected peer DNS hostname, used for SNI and certificate hostname verification. It is independent of the TCP destination. |
| `caFile` | STRING | system trust store | Filesystem path to a PEM CA certificate bundle used to verify the server. This is a path, not a FlatL `filePointer` ID. |

When `caFile` is omitted, OpenSSL's configured system default trust paths are
used. When supplied, the specified CA file is loaded as the trust source for
this client context. The path is interpreted by the host process and is
relative to its current working directory unless absolute. The file is read
internally while the TLS context is created; FlatL does not need to open it
through the `file` native module. The current API accepts a CA file, not a CA
directory or a `filePointer`.

`peerHostname` defaults to `host`, which is appropriate for the common case
where the DNS name used for the TCP destination is also the certificate name.
Pass it explicitly when connecting to an IP address, proxy, or alternate
network destination while validating a different DNS identity.

The returned `socketId` is the same client peer handle used by the existing
`sockets` TCP operations. Obtain its stable event source with
`sockets.tcpPeerSource(socketId)`. Use `task.spawnFor()` to subscribe to
`open`, `receive`, `error`, and `close`; use `sockets.tcpSend()` to send
plaintext and `sockets.tcpClose()` to abort the connection. No TLS ciphertext
is exposed to the FlatL application. A terminal connection failure publishes
`error` followed by `close`; `open` is published only after certificate and
hostname verification and the final handshake flight has been flushed.

The native is available on native builds compiled with `tls=1`. It is not
available over the virtual TCP simulator or browser WASM. HTTPS in `http`
remains independent and unchanged.

```flat
use native tls
use native sockets
use native task

#main
  socketId = tls.connect('api.example.com', 443, 10000)
  peerSource = sockets.tcpPeerSource(socketId)
  openSub = task.spawnFor(peerSource, 'socket', 'open', #onOpen, socketId)
  errorSub = task.spawnFor(peerSource, 'socket', 'error', #onError)
  OK

#onOpen(event, socketId)
  ? sockets.tcpSend(socketId, 'hello over verified TLS')
  OK

#onError(event)
  io.outln(event.message)
  OK
```

For a private CA, pass its PEM file as the fifth argument. If the default
`peerHostname` is desired, pass `host` explicitly as the fourth argument:

```flat
socketId = tls.connect('127.0.0.1', 8443, 5000,
                       'service.example.test', 'certs/private-ca.pem')
```

The end-to-end public native test is `test/cases/tls/019_public_native_connect/`;
run it with `bin/run_tests 'tls[19]'`. The test uses a real TLS listener and
verifies that the FlatL native can connect, complete certificate validation,
and send application plaintext through the existing TCP socket API.


### Accepted-peer policy ownership (stage 725)

The runtime now snapshots an independent clone of a listener transport policy
for each accepted peer. Stopping the listener can release its own context
without invalidating policy associated with already accepted peers. Internal C
callers can request another owned clone with
`flat_runtime_tcp_peer_policy_clone()` and must release it using the returned
release callback. A return value of `1` means the peer has no transport policy;
`0` means a clone was returned; `-1` means invalid peer or clone failure.

This is ownership groundwork only. It does not yet create a `FlatTlsStream`
for the peer, implement a FlatL `tls.handshake()` native, suspend/resume a
handler task, or encrypt/decrypt the runtime TCP data path. The explicit
connection-handler handshake contract from stage 724 remains the target.

### Cooperative handshake readiness (internal C API)

The runtime-owned peer adapter exposes
`flat_runtime_tls_peer_handshake_events()`. After each handshake step it
returns `FLAT_IO_EVENT_WRITE` while the stream has outgoing ciphertext queued,
then `FLAT_IO_EVENT_READ` once that ciphertext has been drained and the peer
response is needed. It returns `0` when the handshake reaches OPEN and `-1` for
an invalid or failed stream. The caller must invoke `tcp_wait_io` only after
this function returns, outside the TCP peer attachment callback/registry lock.

This is scheduler-integration groundwork, not a public FlatL native yet. The
runtime still does not feed accepted-peer TCP receive bytes into TLS or route
TLS ciphertext into the TCP output queue automatically.

### Application-record adapter validation (stage 739)

The bounded stream adapter now exposes
`flat_tls_stream_pending_plaintext()` so the runtime can inspect the amount of
already-decrypted application data waiting to be drained without attempting a
read. This complements `flat_tls_stream_pending_ciphertext()` and supports
explicit backpressure decisions in the event-loop integration.

`make test-tls-application-records TEST_BIN=/tmp/flatl_tls_app` exercises a
completed client/server handshake followed by bidirectional application data:
plaintext is encrypted into TLS records, transferred in fragmented TCP-like
chunks, decrypted by the opposite stream, and drained from its bounded
plaintext queue. The test also checks that the pending-plaintext count tracks
queue occupancy and returns to zero after consumption.

This validates the TLS record layer and bounded adapter only. `FlatRuntimeTcp`
still needs to route `tcp.send` through `flat_tls_stream_write()` and route
socket ciphertext through `flat_tls_stream_feed()` / `flat_tls_stream_pump()` /
`flat_tls_stream_read()` before application events can be published. Runtime
backpressure, EOF, and TLS close-notify are not claimed as implemented here.

## Runtime encrypted-input backpressure (stage 742)

`FlatRuntimeTcp` now retains a complete socket ciphertext chunk when
`flat_tls_stream_feed()` reports bounded-input backpressure. The retained
fragment is peer-owned, limited to one `TCP_READ_CHUNK`, and retried only after
the TLS stream has been pumped. The runtime does not read another socket chunk
while that fragment remains pending, so the rejected bytes are neither lost
nor duplicated.

The same retry rule applies during the automatic server handshake and during
application-record processing. After scheduler consumption frees plaintext
capacity, the runtime resumes the TLS pump, retries retained ciphertext, and
re-enables READ readiness only after the entire fragment has been accepted.
The retained input is released with the peer during normal close/cancellation.

This stage addresses the `flat_tls_stream_feed()` backpressure boundary. It
does not implement TLS `close_notify`, graceful half-close, or the outbound
TLS client connect path. A full real-socket `FlatRuntimeTcp` backpressure stress
test remains a follow-up validation item.


## TLS graceful shutdown and EOF (stage 743)

The TLS engine and bounded stream adapter now expose nonblocking graceful
shutdown and transport EOF operations. `flat_tls_stream_shutdown()` starts the
TLS `close_notify` exchange and makes the generated alert available through
`flat_tls_stream_drain()`. The stream pump advances the reciprocal shutdown
after receiving the peer alert. `flat_tls_stream_feed_eof()` marks the Memory
BIO input as exhausted; EOF without a peer `close_notify` is rejected as a TLS
error (truncated stream).

For TLS peers, `flat_runtime_tcp_shutdown_write()` now drains queued plaintext,
flushes its encrypted records, emits and flushes `close_notify`, and only then
performs the underlying TCP write-half shutdown. A clean TLS EOF is published
only after close-notify processing and pending plaintext publication. The
existing `flat_runtime_tcp_close()` remains immediate teardown and does not
wait for a graceful exchange.

`make test-tls-shutdown TEST_BIN=/tmp/flatl_tls_shutdown` validates a full
bidirectional close-notify exchange and rejects abrupt transport EOF without
close-notify. This test exercises the TLS stream adapter; runtime socket-level
shutdown ordering remains subject to a dedicated FlatRuntimeTcp integration
test.


## Real-socket runtime TLS validation (stage 744)

The server-side TLS path is now exercised through a real `FlatRuntimeTcp`
listener and an independent OpenSSL client connected over a TCP socket. The
test lives in `test/cases/tls/014_runtime_socket_e2e/` and is run through the
repository test harness with `bin/run_tests 'tls[14]'`.

The test verifies the automatic server handshake and delayed connection
publication, then sends application plaintext from the OpenSSL client and
checks that the runtime publishes the exact bytes through the existing
`socket/receive` event. It sends a reply with `flat_runtime_tcp_send()` and
checks that the external client receives the decrypted reply. Finally, it
checks that a real TLS `close_notify` becomes a receive EOF event and that
`flat_runtime_tcp_shutdown_write()` sends the reciprocal close notification
before the TCP write half is closed.

The test passed 10 consecutive direct executions in addition to the test
harness run. Related raw TCP event-bridge and runtime transport-cancellation
regressions also passed (`flvm[108,213]`). This validates the normal server-side
handshake, plaintext data path, reply path, and graceful shutdown over real
sockets. It is not yet a stress test for forced broker saturation or every
possible cancellation race, and it does not implement the client-side
`tls.connect()` API.

## Runtime TLS broker backpressure validation (stage 745)

A real-socket stress case now fills the default bounded `socket/receive`
subscription queue to `FLAT_RUNTIME_EVENT_QUEUE_MAX` while an independent
OpenSSL client continues writing a 6 MiB TLS application payload. The test
then consumes the queued events, allowing `flat_runtime_event_next()` to notify
`FlatRuntimeTcp` and resume retained plaintext publication. It verifies the
complete byte count and an FNV-1a checksum, so dropped, duplicated, reordered,
or corrupted application bytes fail the test.

Run it with `bin/run_tests 'tls[15]'`. This validates receive-side broker WAIT
backpressure and lossless resume through the actual TLS runtime socket path.
It does not yet force the peer's outbound TCP/TLS queue to saturation, nor does
it cover every cancellation race; those remain separate stress cases.

## Runtime TLS outbound backpressure validation (stage 746)

`flat_runtime_tcp_send()` now reports acceptance consistently for TLS peers:
`0` means the complete plaintext fragment has been accepted into the bounded
peer-owned queue; `1` means no bytes from that call were accepted and the caller
may retry the same fragment; `-1` means an invalid peer or fatal error. Internal
TLS encryption/ciphertext queue pressure after acceptance is handled by the
runtime and must not be surfaced as caller retry, which could duplicate data.

A real-socket test with an independent OpenSSL client stops reading while the
server fills its outbound queues, observes `1` backpressure, then resumes the
client reader and retries only rejected chunks. It verifies the complete
8 MiB payload with an FNV-1a checksum. Run it with
`bin/run_tests 'tls[16]'`.

### TLS client stream construction

`flat_tls_client_stream_create(context, peer_hostname, plaintext_limit, ciphertext_limit)`
creates a client-role stream bound to the expected peer hostname. The hostname is
used for SNI and, when peer verification is enabled in the supplied client context,
certificate hostname verification. The constructor does not perform a blocking
handshake; callers advance it with `flat_tls_stream_pump()` and exchange ciphertext
through `flat_tls_stream_feed()` / `flat_tls_stream_drain()`.

This is the client-side stream foundation. It is not the public `tls.connect()`
operation and does not create or register a TCP socket. Runtime-managed client
connection and automatic `open` publication remain a subsequent integration step.

## Runtime-managed TLS client connect (stage 748)

The runtime now exposes the internal C integration entry point
`flat_runtime_tls_connect(runtime, host, port, timeout_ms, context,
peer_hostname, &socket_id, &source_id)`. It creates a client-role bounded TLS
stream before the TCP socket is registered with the existing I/O service. The
stream is attached to the peer for its entire lifetime, and the TLS handshake
is driven automatically by the existing TCP I/O callback. The `open` event is
published only after the handshake has completed and the final handshake flight
has been flushed to the socket. Application sends and receives then use the
same plaintext/ciphertext and bounded backpressure paths as server-side TLS.

The `peer_hostname` argument is independent of the network `host`: it is used
for SNI and certificate hostname verification. Peer verification is controlled
by the supplied immutable `FlatTlsContext`. Hostname resolution remains
asynchronous; if a resolved address fails to connect, the resolver advances to
the next candidate without restarting or exposing a partial TLS connection.

A runtime-to-runtime integration test is available at
`test/cases/tls/017_runtime_client_connect/`. It binds a TLS server listener,
connects through `localhost` (exercising asynchronous DNS and address fallback),
checks that the verified client `open` and server `connection` events are
published, and exchanges plaintext in both directions. Run it with
`bin/run_tests 'tls[17]'`. The existing server socket tests remain covered by
`bin/run_tests 'tls[14-16]'`.

At the time of stage 748 this was the runtime C foundation only; the public
FlatL native binding, argument parsing, CA-path configuration, and runnable
FlatL example were added later (see the Public FlatL client API section).

## Public client connection lifecycle and errors

`tls.connect()` has two distinct failure boundaries:

1. **Synchronous native/setup failure:** invalid arguments, TLS unavailable in
   the current build/runtime, or failure to create the client TLS context (for
   example, an unreadable or invalid `caFile`) causes the native call to fail
   and the calling task to fail. No socket ID/event source is returned, and no
   socket `error`/`close` events are promised because no peer was registered.
2. **Asynchronous connection failure:** after `tls.connect()` returns a valid
   socket ID, DNS/TCP/handshake/verification failures are reported on the peer
   event source as `error`, followed by `close`. `open` is not published for a
   failed connection. The error object contains `transport`, `operation`,
   `category`, and `message`. Current client operation values include
   `tls-connect` for DNS/TCP connection setup and `tls-handshake` for TLS
   handshake/verification; `category` distinguishes `timeout`, `io`, and
   `tls` failures.

A successful `open` means the TLS handshake, certificate-chain verification,
peer-hostname verification, and final handshake-flight flush have completed.
Only then should the application send plaintext with `sockets.tcpSend()`.

`sockets.tcpClose(socketId)` is an immediate abort, not a graceful TLS
`close_notify` exchange. If called while DNS/TCP connect or TLS handshake is
pending, it cancels that pending connection and closes the peer. The expected
public lifecycle is one `close` event and no later `open` or delayed `error`
for the cancelled peer. Use the existing `tcp.shutdown_write()` operation when
an orderly TLS shutdown is required; the runtime sends/flushed TLS
`close_notify` before the TCP write-half shutdown.

The public lifecycle integration test is
`test/cases/tls/020_public_connect_lifecycle/`. It exercises cancellation
through the FlatL API while a real TCP peer deliberately stalls the TLS
handshake, hostname-verification failure against a real TLS listener, and the
synchronous failure caused by an invalid CA path. Run it with
`bin/run_tests 'tls[20]'`.

## Public client examples

The runnable examples under `examples/tls/` cover the public client API:

- `client_echo.fl` connects using the configured system trust store. Configure
  the endpoint and run it in a host that owns and schedules a native
  `FlatRuntime`; the remote endpoint must echo the submitted plaintext.
- `client_private_ca.fl` demonstrates the fifth `caFile` argument. The path
  names a PEM CA bundle on the host filesystem; it is not a FlatL file handle.
  Place the bundle at `certs/private-ca.pem` relative to the process working
  directory, or change the example path. The endpoint must present a
  certificate chaining to that CA and matching `peerHostname`.
- `client_reconnect.fl` demonstrates bounded application-managed reconnect.
  Each attempt calls `tls.connect()` again and receives a new `socketId` and
  peer event source. Reconnection is not automatic inside the TLS transport.
  The sample makes two attempts and expects the service to close each
  connection or otherwise reach a terminal `close` event. Adjust the retry
  count, delay, endpoint, and request for the application protocol.

All examples subscribe to the peer's `open`, `receive`, `error`, and `close`
source events. They use the existing TCP socket API for plaintext and abortive
cleanup. For an orderly TLS write-side shutdown, call
`sockets.tcpShutdownWrite(socketId)`; the runtime flushes pending plaintext,
TLS ciphertext, and `close_notify` before shutting down the TCP write side.

Compile all three public client examples with:

```sh
bin/flc -o /tmp/tls-client-system-trust.fb examples/tls/client_echo.fl
bin/flc -o /tmp/tls-client-private-ca.fb examples/tls/client_private_ca.fl
bin/flc -o /tmp/tls-client-reconnect.fb examples/tls/client_reconnect.fl
bin/run_tests 'tls[19-21]'
```
