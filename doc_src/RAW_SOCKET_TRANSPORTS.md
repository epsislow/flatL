# Raw TCP/UDP transport development

**Status:** TCP transport and FlatL client/server integration implemented; UDP nonblocking transport, bounded outbound queues, runtime/native/event integration, payload-boundary handling, truncation recovery and receive-batching fairness are implemented and covered by loopback tests. Additional saturation/concurrency coverage and Windows validation remain.

This document tracks the implementation boundary for raw sockets. The `native
sockets` module now exposes raw TCP streams and UDP datagrams alongside WebSocket APIs. UDP
datagrams remain a separate transport and must not inherit WebSocket frame or
TCP byte-stream semantics. See [the implementation plan](../plans/80_RAW_SOCKET_TRANSPORTS.md).


## Browser/WASM capability boundary and tunnel direction

Native raw TCP/UDP support does not imply browser raw-socket support. Under
`FLAT_WASM_BUILD`, the runtime currently leaves the TCP/UDP task-bridge callbacks
unset and its native TCP/UDP registry accessors return no registry. As a result,
`sockets.tcp*` and `sockets.udp*` are unavailable in the current browser build.
The browser WebSocket adapter is a separate capability and is not a raw socket
backend.

The planned browser path is an internal socket backend that connects the WASM
runtime to an independent native FlatL Tunnel Gateway over one multiplexed
WebSocket session. The gateway, not FLEditor, opens/binds real TCP/UDP sockets.
FLEditor remains a static browser application with no server-side component.
The tunnel's internal WebSocket is separate from application-level
`sockets.wsConnect()` connections. UDP tunneled through WebSocket preserves
datagram boundaries but cannot reproduce native UDP loss, reordering or
head-of-line behavior. See [the tunnel roadmap](../plans/90_FLEDITOR_TCP_UDP_BROWSER_TUNNEL.md)
and [the socket backend contract](../plans/91_SOCKET_BACKEND_CONTRACT.md). The initial version-1 frame codec is documented in [Tunnel Gateway protocol](TUNNEL_GATEWAY_PROTOCOL.md); authentication, session state and forwarding are still under implementation.

## TCP foundation (80.2)

The first C-level foundation lives in:

- `include/flat_tcp_transport.h`
- `src/net/flat_tcp_transport.c`

It provides nonblocking native TCP primitives for IPv4 and IPv6 numeric
addresses:

- reference-counted Winsock startup/cleanup on Windows (no-op on POSIX);
- numeric IPv4/IPv6 address parsing; wildcard bind via `NULL`, empty string,
  or `*`;
- nonblocking socket creation for an address family;
- nonblocking connect, listen, and accept;
- byte-oriented read/write results, including `WOULD_BLOCK` and read-side EOF;
- write-half shutdown, `SO_ERROR` inspection, local/remote address lookup, and
  descriptor close;
- a bounded ring buffer with all-or-nothing append, peek, and consuming read.

The transport layer deliberately does not resolve DNS. `getaddrinfo()` can
block, so hostname resolution belongs in the runtime's future bounded resolver
work queue, not in a VM call or the I/O callback. The 80.2 foundation accepts
numeric addresses only. The runtime adapter will resolve hostnames before
creating/connect-starting a socket.

`flat_tcp_socket_connect()` returns `0` for an immediately completed
connection, `1` when the nonblocking handshake is in progress, and `-1` on
failure. The caller must wait for WRITE readiness and inspect
`flat_tcp_socket_get_error()` before treating an in-progress connection as
open. `flat_tcp_socket_accept()` returns `1` when no connection is ready.

`flat_tcp_socket_read()` returns a positive byte count, `0` for orderly peer
write shutdown (EOF), `FLAT_TCP_IO_WOULD_BLOCK` when no bytes are currently
available, or `FLAT_TCP_IO_ERROR`. `flat_tcp_socket_write()` returns the
actual number of bytes accepted by the OS, `WOULD_BLOCK`, or `ERROR`; callers
must retain and retry any unwritten suffix. A successful write is not a remote
receipt or processing acknowledgement.

The bounded ring buffer is an internal primitive. `append()` is all-or-nothing:
`0` means every byte was accepted, `1` means capacity is insufficient and no
bytes were accepted, and `-1` means invalid arguments. It is not internally
thread-safe; its owner must serialize access.




## UDP transport foundation (80.4.1)

The low-level UDP transport is integrated with a runtime-owned registry and
`FlatIoService`, and exposed through the `sockets.udp*` FlatL natives. Its public C interface is in
`include/flat_udp_transport.h`, implemented by
`src/net/flat_udp_transport.c`.

The foundation provides:

- nonblocking IPv4/IPv6 datagram socket bind, including port `0` and retrieval
  of the actual bound address;
- one-datagram `sendto` with all-or-error semantics (including valid empty
  datagrams);
- one-datagram `recvmsg`/`recvfrom` with sender address metadata;
- distinct `WOULD_BLOCK`, `TRUNCATED`, and `ERROR` results;
- shared reference-counted Winsock startup/cleanup through the TCP platform
  helper, and POSIX nonblocking/CLOEXEC descriptors.

`flat_udp_socket_receive_from()` consumes at most one datagram per call. A
zero return is an empty datagram, not EOF or no-data. If the caller's buffer is
too small, the datagram is consumed and `FLAT_UDP_IO_TRUNCATED` is returned;
partial bytes are not reported as a successful complete packet. The caller
must size its receive buffer according to the configured datagram limit.
`WOULD_BLOCK` means no datagram is currently available. Successful send means
only that the local OS accepted the datagram; UDP does not guarantee delivery,
ordering, uniqueness, or remote processing.

The focused regression is `flvm#120` (`bin/run_tests 'flvm[120]' -e -v`). It
checks multiple IPv4 senders, binary payloads, strict datagram boundaries,
empty datagrams, sender ports, truncation detection, and IPv6 loopback when the
host supports it. The next increment will add bounded outbound datagram queues and broaden runtime saturation/concurrency coverage.

## Runtime TCP client bridge (80.3)

| Function | Contract |
|---|---|
| `sockets.tcpConnect(host, port, timeoutMs?)` | Starts a nonblocking connection to a numeric IPv4/IPv6 address or queues hostname resolution, then returns a runtime-owned peer ID. DNS and the TCP handshake do not block the calling VM. |
| `sockets.tcpPeerSource(socketId)` | Returns the event source for the client peer. Subscribe to `open`, `receive`, `error`, and `close` events. |

Numeric addresses use the direct nonblocking path. Hostnames use two
runtime-owned resolver workers and a bounded queue of 32 pending jobs. Queue
saturation is reported synchronously as a connect setup failure. A single
monotonic deadline (10 seconds by default, up to 300 seconds) covers DNS and all
connection attempts. Up to 16 unique IPv4/IPv6 candidates are retained and tried
in resolver order; asynchronous failure advances to the next candidate without
resetting the deadline. `tcpClose(socketId)` cancels the runtime-owned peer.
Queued work is skipped; an in-flight OS resolution may finish in the background,
and its result is discarded after rechecking the runtime-owned peer ID. The OS `getaddrinfo()` call itself is not
interruptible through this API. An in-progress connection can also be cancelled with
`tcpClose(socketId)`. A successful handshake
publishes `open`; a failed handshake publishes `error` followed by `close`.
Client peers use the same binary-safe send, half-close, receive and lifecycle
contract as accepted server peers.

## Runtime TCP server bridge (80.3, first increment)

Archive 426 adds a runtime-owned TCP listener/peer registry:

- `include/flat_runtime_tcp.h`
- `src/common/flat_runtime_tcp.c`

The runtime creates this registry lazily on first native TCP API use and
destroys it as part of `flat_runtime_destroy()`. Its dedicated `FlatIoService` is stopped and joined
before listener and peer descriptors, bounded queues, and registry records are
released. The TCP registry is separate from the WebSocket registry, while
socket event source IDs come from the runtime-wide allocator shared with the
existing socket adapters.

The raw TCP transport and I/O service are part of the core runtime build, not
the optional HTTP module; `http=0` builds retain raw TCP support. The current C
host API supports:

- `flat_runtime_tcp_listen()` and `flat_runtime_tcp_listener_source()`;
- `flat_runtime_tcp_stop()` (stops acceptance; accepted peers remain alive);
- `flat_runtime_tcp_send()` (copies bytes into a bounded per-peer queue and
  runtime aggregate queue; returns `1` for backpressure without accepting the
  bytes);
- `flat_runtime_tcp_shutdown_write()` (sends FIN after already queued bytes);
- `flat_runtime_tcp_close()` (force-closes one accepted peer);
- listener and peer state inspection.

The I/O callback accepts connections in bounded batches and registers accepted
peers for nonblocking reads. It publishes `connection` on the listener source,
then `open` on the peer source. `connection` includes `transport`, `listenerId`,
`socketId`, `sourceId`, and local/remote address and port metadata. The peer
`open` event follows the existing socket event adapter's one-shot null-notification
contract; connection metadata is carried by the listener's `connection` event.
Peer `receive` events carry `{transport:'tcp', data, eof}`; `data` is a binary-safe STRING and
`eof` distinguishes read-side FIN from full local close. Explicit close and
terminal transport failures publish `close`. When a `WAIT` subscriber queue is
full, TCP retains the just-read chunk (at most one 16 KiB chunk per peer),
disables READ readiness, and retries publication after `flat_runtime_event_next()`
releases a queue slot. Once accepted, READ readiness is restored and the kernel
continues buffering the remaining stream. A hard `ERROR` overflow or an internal
retention/re-arm failure publishes an error and closes the peer rather than
silently discarding stream bytes. The I/O thread never executes FlatL code.

Current queue limits are 1 MiB per peer and 16 MiB across the runtime for
outbound bytes. The runtime event broker bounds event delivery. A TCP peer
retains one pending receive chunk and pauses READ readiness when a `WAIT`
subscriber is full; consuming a queued event retries the retained chunk and
restores READ readiness. The pending chunk is bounded by the 16 KiB read size.

Archive 427 exposes the accepted-peer server path to FlatL task VMs through
these native functions:

| Native | Behavior |
|---|---|
| `sockets.tcpListen(host, port, backlog?)` | Starts a numeric IPv4/IPv6 listener and returns its listener ID; port `0` requests an ephemeral port. |
| `sockets.tcpSource(listenerId)` | Returns the listener's `task.spawnFor()` event source. |
| `sockets.tcpBoundPort(listenerId)` | Returns the actual bound port, including an ephemeral port. |
| `sockets.tcpStop(listenerId)` | Stops accepting; accepted peers remain alive. |
| `sockets.tcpSend(socketId, bytes)` | Queues exact bytes; returns `true` when accepted, `false` on backpressure. |
| `sockets.tcpShutdownWrite(socketId)` | Queues FIN after accepted outbound bytes flush. |
| `sockets.tcpClose(socketId)` | Force-closes an accepted peer. |
| `sockets.tcpPeerState(socketId)` | Returns `open`, `read-eof`, or `unknown`. |
| `sockets.tcpListenerState(listenerId)` | Returns `listening`, `stopped`, or `unknown`. |

Use `task.spawnFor(sourceId, 'socket', 'connection', #handler)` on the listener
source. The `connection` object provides `socketId` and the peer `sourceId`.
Subscribe to that peer source's `receive`, `close`, and `error` events. TCP
`receive.data` is a binary-safe STRING; do not assume one event equals one
application message. The example `examples/raw_tcp_server_echo.fl` demonstrates
an echo handler that queues the exact received chunk using `tcpSend`.

The native bridge is available only in runtime-owned task VMs on native hosts.
The client path supports numeric addresses, bounded asynchronous hostname
resolution, connect deadlines and multi-address fallback. Per-task cancellation
ownership and Windows runtime validation remain pending. Numeric IPv4/IPv6 addresses are accepted by the listener. The
`sockets` module and TCP natives are built independently of optional HTTP;
WebSocket natives remain conditional on the HTTP/WebSocket build. Browser WASM
does not create the TCP registry: native-only TCP bridge callbacks and teardown
references are compiled out, leaving those optional task-bridge callbacks unset.
This preserves the browser capability boundary and avoids unresolved native TCP
symbols at the WASM link stage.

Archive 429 adds inbound `WAIT`-policy pause/retry: `flvm#108` fills the subscriber queue, verifies the TCP chunk is retained, drains the queue, and checks byte-exact delivery after the producer resumes. The focused tests are `flvm#107` (transport foundation), `flvm#108` (runtime C event bridge), `flvm#109` (FlatL native listener lifecycle), and `flvm#110` (binary echo through `task.spawnFor`). Run them with `bin/run_tests 'flvm[107-110]' -v -e`. The runtime bridge test checks listener registration, connection metadata, binary receive bytes including NUL and `0xff`, outbound backpressure, queued reply, remote EOF, explicit close and runtime teardown. The FlatL echo test verifies byte-exact round-trip delivery through the native API and scheduled event handlers.
## Current limitations

- The runtime-owned C bridge and FlatL native bridge cover TCP server
  listen/accept and client connect, plus accepted/connected peer read/write/close.
  UDP is available in native FlatRuntime builds through `udp*` natives. Browser WASM does not expose arbitrary UDP sockets.
- Runtime numeric listener/peer handles, event sources, bounded outbound queues,
  event publication, and runtime teardown are implemented for the server path.
  The peer `open` notification retains the existing null-payload one-shot replay
  behavior; peer metadata is supplied in the listener `connection` event.
  FlatL `task.spawnFor()` subscriptions are supported; task-scoped cancellation
  ownership remains pending.
- Bounded asynchronous DNS resolution, one connect deadline across DNS and all
  candidate attempts, and retry across up to 16 resolved addresses are implemented.
  Stable portable error categories and host capability reporting remain pending.
- The current automated loopback test runs on the host used for validation.
  Windows compilation/runtime validation remains a separate requirement.
- Browser WASM does not gain arbitrary TCP socket capability from this code.

The focused tests are `flvm#107` (transport foundation), `flvm#108` (runtime
C event bridge and inbound backpressure), `flvm#109` (FlatL TCP native listener API),
`flvm#110` (binary echo through `task.spawnFor`), `flvm#111` (numeric TCP client),
`flvm#112` (asynchronous DNS, multi-address fallback and deadline ordering), and
`flvm#113` (16 concurrent hostname clients and isolated peer event sources),
`flvm#114` (resolver queue saturation), `flvm#115` (queued cancellation and
teardown), `flvm#116` (active resolver ownership), `flvm#117` (parallel
active-worker teardown stress), and `flvm#118` (compile the paired FlatL client/server echo examples). Run them through the repository test runner:

```sh
bin/run_tests 'flvm[107-118]' -e -v
```

The test covers a nonblocking IPv4 loopback connection, accept, binary-safe
stream transfer, write-half shutdown with continued reverse-direction data,
and bounded ring-buffer capacity/wraparound. It intentionally does not assume
that one `read()` corresponds to one `write()`; the test accumulates stream
bytes until the expected byte count is available.


### Archive 431 – bounded asynchronous TCP hostname resolution

`tcpConnect(host, port, timeoutMs?)` now keeps numeric IPv4/IPv6 addresses on the direct nonblocking path and sends hostnames to a runtime-owned resolver queue. The optional timeout defaults to 10,000 ms and is capped at 300,000 ms; a runtime-owned monotonic deadline covers DNS resolution and every TCP connection attempt. DNS results are copied into a bounded list of at most 16 unique IPv4/IPv6 candidates. If a nonblocking connection completes with an error, the I/O callback closes that descriptor and tries the next candidate without resetting the original deadline. Expiry publishes one `error` event (`operation='connect'`, `category='timeout'`) followed by `close`. Closing a peer before expiry cancels the deadline and all remaining candidates by removing its runtime-owned ID. The queue is capped at 32 pending jobs and serviced by two resolver workers. Each job owns a bounded hostname copy and references its peer only by runtime-scoped ID; workers re-check that ID under the runtime TCP mutex before attaching a socket. `tcpClose()` removes the peer, so queued and in-flight DNS completions become harmless no-ops. Runtime teardown stops and joins the connect timer and resolver workers before destroying the I/O service or peer registry. `flvm#112` verifies `localhost` resolution against an IPv4 loopback listener, binary bidirectional delivery, deterministic fallback from a refused first address to a live second address, and connect deadline event ordering. `flvm#113` starts 16 `localhost` clients concurrently (more than the two resolver workers), verifies distinct client/accepted-peer IDs and source IDs, and exchanges distinct one-byte payloads in both directions without assuming resolver completion order. Windows runtime validation, transport fault injection and broader stress remain pending.


### Archive 437 – active TCP resolver lifecycle

`flvm#116` deterministically holds a resolver worker after it has removed a DNS job from the pending queue and taken ownership of it, but before calling `getaddrinfo()`. One scenario calls `tcpClose()` while the worker owns the job, then releases the worker and verifies that the canceled peer receives exactly one `close` and no late `error`. A second scenario destroys the runtime while a worker owns a dequeued job; teardown wakes and joins the worker before freeing resolver state. The pause and active-worker observation hooks exist only in `FLAT_RUNTIME_TESTING`. They do not interrupt or simulate an indefinitely blocked OS `getaddrinfo()` call: if the OS resolver is already running, runtime destruction waits for it to return and joins the worker.

The current TCP regression group is `flvm#107` through `flvm#116`:

```sh
bin/run_tests 'flvm[107-116]' -e -v
```

The suite covers nonblocking TCP transport, runtime listener/client event bridges, binary-safe transfer, inbound/outbound backpressure, hostname DNS and candidate fallback, connect deadlines, 16 concurrent clients, the 32-job resolver queue bound, queued and dequeued-job cancellation, and repeated teardown while both resolver workers own active jobs. Windows runtime validation and full-suite validation remain open.


### Archive 438 – parallel active resolver teardown stress

`flvm#117` repeats 12 runtime lifecycles. In each iteration it queues two hostname connects, waits until both resolver workers have dequeued and own their jobs, closes one peer and checks its single `close`/no `error` outcome, then destroys the runtime while both workers are still held before `getaddrinfo()`. This exercises simultaneous worker shutdown and peer cleanup repeatedly without depending on external DNS timing. The test uses only the existing `FLAT_RUNTIME_TESTING` pause/observation controls; no production API or TCP behavior changes. It does not simulate interruption of a system resolver call already in progress.

Run the expanded regression group with `bin/run_tests 'flvm[107-118]' -e -v`.


### Archive 439 — complete native sockets TCP reference and paired examples

The native sockets reference now documents the complete registered `tcp*` FlatL API alongside the existing WebSocket API: client connect and peer source, server listen/source/bound-port/stop, binary-safe send, write-half shutdown, force close, and peer/listener state inspection. Each TCP function has its own contract, arguments, return value, error/queue behavior and usage sample. The page also documents the TCP event payloads, byte-stream framing rules, DNS worker/queue/deadline limits, inbound/outbound backpressure, native-only platform boundary and runtime task requirement.

Added `examples/raw_tcp_client_echo.fl` as the client counterpart to `examples/raw_tcp_server_echo.fl`. The client connects to `localhost:8766`, subscribes to its peer source, waits for `open`, sends a payload, accumulates receive chunks, checks the echo, and cleans up subscriptions and state. Both examples compile with `bin/flc`; `flvm#118` keeps this compile check in the normal test runner. The docs site page is regenerated from `doc_src/natives/sockets.md` by `make docs`; the paired example links are relative to the repository examples directory.

### Archive 440 — runnable native TCP client/server demonstration host

Added `examples/native_host/raw_tcp_echo_demo_host.c` and the POSIX build target
`make raw-tcp-echo-demo`. The documented run commands use `$TMPDIR` (with a
repository-local fallback) rather than assuming `/tmp` exists or is writable,
which is important on Termux. The supervisor starts `raw_tcp_server_echo.fl` and
`raw_tcp_client_echo.fl` as separate processes, each with its own persistent
`FlatRuntime` and cooperative scheduler. The client must complete its real
`localhost:8766` connect/send/receive/echo flow before the supervisor stops the
server. This demonstrates the actual FlatL native socket/event bridge rather
than only compiling the examples. `flvm#119` runs this integration demo on
POSIX hosts; non-POSIX hosts retain the example compilation check. The helper
is a focused demonstration supervisor, not a general-purpose runtime host.


## UDP runtime/event integration (80.4.2 initial increment)

`include/flat_runtime_udp.h` and `src/common/flat_runtime_udp.c` own runtime-scoped
UDP handles and a dedicated `FlatIoService`. `udpBind()` returns a numeric
socket ID and event source ID; the FlatL `udpSource()` native retrieves that
source later. Each complete datagram is copied into one binary-safe `receive`
event with sender and local address/port metadata. Truncated datagrams are
discarded and reported as `error` events; partial bytes are never exposed.

When a WAIT-policy receive subscription is full, the adapter retains one
pending datagram and removes the socket from read readiness until a consumed
event frees capacity. UDP cannot backpressure remote senders, so additional
datagrams may be lost by the OS while reads are paused. `udpSendTo()` sends immediately when possible and otherwise queues the complete
datagram in bounded per-socket and runtime-wide FIFO queues. A full queue rejects
the entire datagram. Hard OS send failures publish a `socket/error` event with
`operation: "send"` and `category: "io"`; an immediate hard failure also makes
the native call fail, while a failure discovered later during queued draining is
reported asynchronously. A failure on one socket does not stop another socket's
queue from draining. `flvm#121` covers receive/backpressure and outbound queue
behavior; `flvm#126` injects immediate and queued send failures and verifies
per-socket error delivery and isolation.


Zero-length datagrams are valid UDP messages, not an indication that the socket
has no data. Runtime receive events expose their `data` field as an empty string,
and zero-length outbound datagrams retain their own FIFO queue entry even though
they add zero bytes to queue byte accounting. `flvm#134` verifies both directions,
including a queued empty datagram followed by a non-empty payload.


## Running the UDP request/reply examples

The repository includes a paired native UDP example:

- [`examples/raw_udp_server_reply.fl`](../examples/raw_udp_server_reply.fl) binds `127.0.0.1:8767`, receives one datagram per event and replies with `reply:` plus the request payload. The reply is an ordinary application message, not a special ACK.
- [`examples/raw_udp_client_request.fl`](../examples/raw_udp_client_request.fl) binds an ephemeral local port, sends `status:ready?` to `localhost:8767`, and verifies the application-defined `reply:status:ready?` response.

Build and run the paired POSIX demonstration host (Linux and Termux). The
standalone host is not built by `make all` or `make rebuild`; `flvm#125` builds
it on demand when the test case runs. For manual execution:

```sh
make all
make raw-udp-request-reply-demo

demo_tmp="${TMPDIR:-$PWD/.flatl_run_tmp}"
mkdir -p "$demo_tmp"
bin/flc -o "$demo_tmp/raw_udp_server_reply.fb" examples/raw_udp_server_reply.fl
bin/flc -o "$demo_tmp/raw_udp_client_request.fb" examples/raw_udp_client_request.fl
bin/raw_udp_request_reply_demo "$demo_tmp/raw_udp_server_reply.fb" "$demo_tmp/raw_udp_client_request.fb"
```

Expected final output includes `RAW UDP REQUEST/REPLY DEMO: PASS`. The supervisor uses a readiness datagram and runs the server and client in separate native `FlatRuntime` processes. It is a demonstration host, not a general-purpose daemon. The fixed server port is `8767`; ensure it is available. The supervisor is POSIX-only; the FlatL UDP APIs remain native-runtime APIs. Browser WASM/FLEditor cannot open arbitrary UDP sockets, so the matching sources under `docs/fleditor_site/examples/native_only/` are reference-only and are intentionally excluded from the runnable browser example manifest.

`flvm#124` compiles the paired FlatL sources and `flvm#125` builds the native
supervisor on demand, then runs the live request/reply demonstration through
the real runtime socket bridge. The explicit `make raw-udp-request-reply-demo`
target remains available for manual standalone runs:

```sh
bin/run_tests 'flvm[124-125]' -e -v
```


### Archive 449 — UDP send-error reporting and fault injection

`udpSendTo()` now publishes a `socket/error` event when the OS rejects a send
with a hard error. If the error occurs on the immediate send path, the native
call also fails; if it occurs later while draining a queued datagram, the error
is asynchronous. The failed datagram is discarded atomically, accounting is
released, and the I/O callback continues processing other sockets.

Added the native-test-only `flat_runtime_udp_test_fail_next_send()` hook and
`flvm#126`. The test injects a failure into one socket's queued datagram while
a second socket drains successfully, then verifies an immediate failure also
publishes an error and does not send payload bytes. No production FlatL native
was added for fault injection. Windows/Winsock execution remains outstanding.

### UDP close and asynchronous error ordering

UDP socket close is serialized with runtime-owned send, receive, and resolver
state. An asynchronous `socket/error` is published only while the socket is
still registered. Therefore, once `udpClose()` removes the socket, a delayed
resolver or receive failure cannot publish a later error for that source. An
error already committed while the socket is registered is ordered before the
subsequent `close` event. Queued datagrams are discarded atomically when the
socket closes; they are not sent by a later writable notification.

The native regression `flvm#127` covers close with a queued datagram and close
while a hostname-resolution job is held by a deterministic test gate. It checks
for one close event, no late error, and no post-close datagram. The test gate is
native-test-only and does not change the FlatL sockets API.


### UDP runtime stress coverage

`flvm#128` exercises 96 repeated UDP bind/close cycles and verifies that
runtime socket IDs and event-source IDs are not reused. It then queues hostname
sends on eight independent sockets while both resolver workers are held, closes
half of the sockets while work is active or queued, and verifies that the
closed sockets receive exactly one `close` event and no late `error` event.
The remaining sockets stay independently registered and can be closed after
the resolver queue drains. Run the focused regression with:

```sh
bin/run_tests 'flvm[128]' -e -v
```

This stress case complements the deterministic queue saturation and close-race
tests; it is not a substitute for allocator fault injection or platform-specific
Winsock validation.

### Archive 462 — UDP hostname fallback regression portability

`flvm#133` now supplies a deterministic two-address resolver result through a
native-test-only hook instead of assuming `localhost` resolves to both IPv4 and
IPv6 in a stable order. The test forces the first candidate send to fail and
verifies that a later loopback candidate delivers the exact binary datagram
without a transient error event. This changes only test determinism: normal UDP
hostname resolution still uses `getaddrinfo()` and tries the returned
candidates in their native order.

### Zero-length UDP queue limits

A zero-length UDP datagram is still a distinct queued operation. It consumes a
send-queue item slot even though it consumes zero bytes of the queue byte
budget. The per-socket and runtime item-count limits therefore remain effective
for empty datagrams; exceeding the item limit is rejected without poisoning
the socket. Once backpressure clears and the queued datagrams drain, the socket
can accept new sends normally. `flvm#135` covers this behavior with 128 queued
empty datagrams, rejection of the next item, FIFO delivery, and post-drain
recovery.


### UDP payload size boundary

The runtime accepts UDP payloads up to 65,507 bytes, the maximum payload that
fits in a non-jumbogram IPv4 packet after the IPv4 and UDP headers. This
portable ceiling is applied consistently to IPv4 and IPv6 destinations. A
send larger than the limit is rejected before native socket I/O; it is not
partially queued or sent. Receive storage uses the same ceiling, and a
datagram that cannot fit is discarded and reported as truncated rather than
exposed as a complete payload. `flvm#136` checks exact maximum-size inbound
and outbound payloads, rejection of a 65,508-byte send, and successful use of
the same socket after that rejection.


### UDP receive truncation and recovery

A UDP receive operation consumes one complete datagram. If the caller's receive
buffer is too small, the transport reports a distinct `TRUNCATED` result rather
than returning partial bytes as if they were a complete message. The runtime
discards that datagram and publishes a `socket/error` event with operation
`receive` and category `truncated`; it then continues receiving later datagrams.
The socket remains open and usable. `flvm#137` forces a small native-test receive
capacity, verifies the error and absence of a partial receive event, then sends
a smaller datagram and checks exact delivery through the same socket.

### UDP receive fairness and batching

The runtime limits each UDP I/O callback to `UDP_BATCH_MAX` (16) inbound
datagrams per socket. The callback yields after that batch so the I/O service
can dispatch other descriptors that were ready in the same reactor result;
a busy socket does not drain its entire receive queue in one callback. The
same bound applies to outbound queued datagrams.

`flvm#138` keeps 53 datagrams queued on one runtime socket while a second
runtime socket is also readable. It verifies that the second socket makes
progress and that all datagrams on the busy socket are delivered exactly once
in their original per-socket order across multiple batches. The current bound
of 16 is retained; this stage found no runtime change necessary. See
[the receive fairness plan](../plans/88_UDP_RECEIVE_FAIRNESS_AND_BATCHING.md).
