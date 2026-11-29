# Raw TCP/UDP transport development

**Status:** TCP native foundation in progress; no public FlatL TCP/UDP API yet.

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

## Current limitations

- These are C transport primitives only. They are not registered in the FlatL
  native module and are not yet owned by `FlatRuntime`.
- There are no runtime numeric handles, event sources, `task.spawnFor()`
  adapters, cancellation hooks, runtime-wide queue budgets, or teardown
  integration yet.
- DNS, connect deadlines, asynchronous resolver workers, stable portable error
  categories, and host capability reporting are still pending.
- The current automated loopback test runs on the host used for validation.
  Windows compilation/runtime validation remains a separate requirement.
- Browser WASM does not gain arbitrary TCP socket capability from this code.

The focused test is `flvm#107` and is run through the repository test runner:

```sh
bin/run_tests 'flvm[107]' -v -e
```

The test covers a nonblocking IPv4 loopback connection, accept, binary-safe
stream transfer, write-half shutdown with continued reverse-direction data,
and bounded ring-buffer capacity/wraparound. It intentionally does not assume
that one `read()` corresponds to one `write()`; the test accumulates stream
bytes until the expected byte count is available.
