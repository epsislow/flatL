# Virtual TCP Transport Core

## Goal

Add a browser-compatible in-memory TCP stream/listener model to the same
`FlatVirtualNet` object already used by virtual UDP. This phase is transport-only:
FlatRuntime remains the owner of FlatL-visible handles, source IDs and event
publication, and the native POSIX/Winsock TCP backend remains unchanged.

## Model

- A listener binds a logical host and TCP port, optionally using port zero for
  an ephemeral port. `*` and `0.0.0.0` are wildcard listener addresses.
- A successful virtual connect creates a client peer and a server peer. The
  server peer enters a bounded pending-accept queue until `tcp_accept()`.
- The listener backlog is bounded. A connect against a full backlog returns
  `FLAT_VIRTUAL_NET_BACKPRESSURE` without creating either peer.
- Every peer has one bounded inbound byte stream. The default maximum is 1 MiB
  and is configurable with `FlatVirtualNetConfig.max_tcp_queued_bytes_per_peer`.
  The aggregate network budget defaults to 16 MiB and is configurable with
  `max_tcp_queued_bytes_total`. Storage grows lazily as data arrives, avoiding
  a full queue allocation for every idle connection.
- `tcp_send()` appends the complete byte range in FIFO order or returns
  BACKPRESSURE without accepting any bytes. It never frames application
  messages.
- `tcp_peek()` returns up to the requested number of currently queued bytes;
  `tcp_consume()` advances the stream only after downstream delivery accepts
  those bytes. This supports a future runtime adapter that must preserve data
  when the event broker applies WAIT/backpressure.
- `tcp_shutdown_write()` closes only the caller's write side. The remote peer
  observes EOF only after already queued bytes have been consumed. The reverse
  direction remains usable.
- `tcp_close()` is abortive: unread remote bytes are discarded and the remote
  peer observes CLOSED. `tcp_stop()` rejects new connections and closes
  pending, not-yet-accepted peers, but already accepted peers remain alive.
- Listener and peer readiness callbacks run synchronously on the network's
  serialized event loop. They must not invoke FlatL VM/task handlers directly.

## API

The core API is declared in `include/flat_virtual_net.h` and implemented in
`src/net/flat_virtual_net.c`:

- `flat_virtual_net_tcp_listen()` / `tcp_listener_set_notify()`
- `flat_virtual_net_tcp_connect()` / `tcp_accept()`
- `flat_virtual_net_tcp_peer_set_notify()`
- `flat_virtual_net_tcp_send()`
- `flat_virtual_net_tcp_peek()` / `tcp_consume()`
- `flat_virtual_net_tcp_shutdown_write()` / `tcp_close()`
- `flat_virtual_net_tcp_stop()`
- listener/peer state and pending-accept inspection helpers

TCP and UDP have separate protocol port namespaces, while sharing the same
network lifetime and monotonically allocated private handle-ID sequence.

## Tests

`flvm#146` covers:

1. listener bind and notification replay for an already pending connection;
2. connect/accept and local/remote endpoint metadata;
3. data queued before accept and peer notification replay after accept;
4. byte-exact FIFO delivery with partial reads and ring-buffer wraparound;
5. all-or-nothing bounded send backpressure and recovery after consume;
6. write-half shutdown, buffered-data-before-EOF and reverse-direction response;
7. abortive close and remote CLOSED state;
8. backlog saturation, listener stop and pending connection cleanup.

Run:

```sh
bin/run_tests 'flvm[146]' -v -e
```

The test uses the existing C case runner. No Python test runner is introduced.

## Validation and boundary — archive 480

- `flvm[15,141-146]`: PASS (7/7).
- `flvm#45` (worker HTTP transport): PASS when run in isolation.
- `make -j2 all`: PASS; `make docs`: PASS (57 sections).
- Strict C11 compile with `-Wall -Wextra -Werror` and `-DFLAT_WASM_BUILD`:
  PASS for `src/net/flat_virtual_net.c`.
- Direct ASan+UBSan run of `flvm#146` harness: PASS, including leak detection.
- A full `bin/run_tests flvm -v -e` attempt reached the 10-minute tool
  execution limit while processing case #45; no assertion failure was reported.
  Case #45 passed immediately when rerun alone. The user's complete 145-case
  run on Termux before this change was already confirmed PASS.
- User confirmed archive 479's full Termux rebuild including WASM and all
  145 then-registered `flvm` tests passed.

Not yet implemented: runtime-owned TCP adapter, socket source ID allocation,
`connection`/`open`/`receive`/`error`/`close` event publication, task bridge
selection in WASM, FlatL TCP echo E2E and FLEditor TCP example. Those are the
next implementation phase. Native TCP behavior is not modified here.


### Archive 482 follow-up

The FlatL-level virtual TCP echo/half-close test `flvm#148` now validates the existing `sockets.tcp*` API through `FlatRuntimeVirtualTcp`. The same runnable program is available in FLEditor starter examples. The native TCP backend remains unchanged. The fresh Termux Emscripten build and actual browser execution for TCP are still pending user validation.
