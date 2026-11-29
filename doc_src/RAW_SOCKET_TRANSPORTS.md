# Raw TCP/UDP transport development

**Status:** TCP transport foundation, runtime server/event bridge, and initial FlatL TCP server natives implemented; TCP client connect and UDP remain pending.

This document tracks the implementation boundary for raw sockets. The current
`native sockets` module remains WebSocket-specific; raw TCP streams and UDP
datagrams are separate transports and must not inherit WebSocket frame or
message semantics. See [the implementation plan](../plans/80_RAW_SOCKET_TRANSPORTS.md).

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
terminal transport failures publish `close`; bounded event-publication failure
closes the peer and attempts an `error` event rather than silently discarding
stream bytes. The I/O thread publishes scheduler events but never executes
FlatL code.

Current queue limits are 1 MiB per peer and 16 MiB across the runtime for
outbound bytes. The existing runtime event broker bounds event delivery. If it
rejects a receive publication, this first increment closes that peer with an
overflow diagnostic; pausing reads and retrying publication after queue drain
is a later refinement.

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
It does not yet add a TCP client-connect path, asynchronous DNS resolver
workers, connect timeouts, per-task cancellation ownership, or Windows runtime
validation. Numeric IPv4/IPv6 addresses are accepted by the listener. The
`sockets` module and TCP natives are built independently of optional HTTP;
WebSocket natives remain conditional on the HTTP/WebSocket build. Browser WASM
does not create the TCP registry: native-only TCP bridge callbacks and teardown
references are compiled out, leaving those optional task-bridge callbacks unset.
This preserves the browser capability boundary and avoids unresolved native TCP
symbols at the WASM link stage.

The focused tests are `flvm#107` (transport foundation), `flvm#108` (runtime C event bridge), `flvm#109` (FlatL native listener lifecycle), and `flvm#110` (binary echo through `task.spawnFor`). Run them with `bin/run_tests 'flvm[107-110]' -v -e`. The runtime bridge test checks listener registration, connection metadata, binary receive bytes including NUL and `0xff`, outbound backpressure, queued reply, remote EOF, explicit close and runtime teardown. The FlatL echo test verifies byte-exact round-trip delivery through the native API and scheduled event handlers.
## Current limitations

- The runtime-owned C bridge and initial FlatL native bridge cover TCP server
  listen/accept and accepted-peer read/write/close. TCP client connect and UDP
  are not implemented.
- Runtime numeric listener/peer handles, event sources, bounded outbound queues,
  event publication, and runtime teardown are implemented for the server path.
  The peer `open` notification retains the existing null-payload one-shot replay
  behavior; peer metadata is supplied in the listener `connection` event.
  FlatL `task.spawnFor()` subscriptions are supported; task-scoped cancellation
  ownership remains pending.
- DNS, connect deadlines, asynchronous resolver workers, stable portable error
  categories, and host capability reporting are still pending.
- The current automated loopback test runs on the host used for validation.
  Windows compilation/runtime validation remains a separate requirement.
- Browser WASM does not gain arbitrary TCP socket capability from this code.

The focused tests are `flvm#107` (transport foundation), `flvm#108` (runtime
C event bridge), `flvm#109` (FlatL TCP native listener API), and `flvm#110`
(end-to-end binary echo through `task.spawnFor`). Run them through the repository
test runner:

```sh
bin/run_tests 'flvm[107-110]' -v -e
```

The test covers a nonblocking IPv4 loopback connection, accept, binary-safe
stream transfer, write-half shutdown with continued reverse-direction data,
and bounded ring-buffer capacity/wraparound. It intentionally does not assume
that one `read()` corresponds to one `write()`; the test accumulates stream
bytes until the expected byte count is available.
