# 172 — TLS Runtime Server Handshake Pump

## Scope

Connect the accepted-peer TLS handshake to the existing `FlatRuntimeTcp`
`FlatIoService` callback without introducing another event loop or per-peer
worker thread.

## Implemented in archive 738

- TLS-policy accepted peers are registered with the existing I/O service and
  routed through a TLS-specific branch in `tcp_io_callback`.
- READ readiness consumes socket ciphertext and feeds the peer-owned bounded
  `FlatTlsStream`.
- The TLS stream is pumped nonblocking; generated handshake ciphertext is
  moved into the existing bounded peer TCP output queue.
- WRITE readiness drains that queue through the existing TCP socket writer.
- Poller interest remains READ plus WRITE only while ciphertext is queued.
- Fatal read, feed, pump, queue, write, or poller errors close the peer and
  publish a TLS handshake error/close event.
- When the server handshake reaches OPEN and its final ciphertext has left both
  TLS and TCP queues, the peer is detached from the poller. Application events
  remain withheld deliberately until plaintext delivery and encrypted send are
  installed in the next stage.
- Raw TCP peers retain the existing callback path.
- Native builds include the TLS engine/stream and OpenSSL linkage by default
  (`tls=1`); `tls=0` builds compile the runtime without TLS support. The WASM
  Makefile explicitly defines `FLAT_WITH_TLS=0`.

## Deliberate boundary

This stage does not publish `connection` or `open`, does not deliver decrypted
application data, and does not encrypt `tcp.send`. Publishing the peer before
those paths exist would expose an unusable or unsafe transport. The peer remains
owned by the runtime after handshake completion and awaits the application
record I/O stage.

## Validation

- Native `make flvm -j2` succeeds with TLS enabled and OpenSSL.
- `src/common/flat_runtime_tcp.c` compiles with `-Wall -Wextra` both with
  `FLAT_WITH_TLS=1` and `FLAT_WITH_TLS=0`.
- All 12 current TLS target tests pass.
- Runtime TCP event bridge regression passes.
- Runtime transport cancel-all regression passes.
- WASM compilation was not run because `emcc` is unavailable in this
  environment; the WASM Makefile explicitly disables TLS.

## Next

Implement TLS application-record I/O: drain decrypted plaintext into the peer's
receive event stream, encrypt outbound `tcp.send` data, preserve bounded
backpressure without partial-acceptance ambiguity, then publish `connection`
and `open` after handshake flush.
