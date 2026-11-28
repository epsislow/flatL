# Runtime WebSocket outbound queue

## Goal

Move server frame writes onto `FlatIoService` WRITE readiness. Application
threads should enqueue a copied frame and return without waiting for the peer;
the I/O thread owns partial-write progress and bounded memory accounting.

## Archive 404

- [x] Encode unmasked RFC 6455 server frames into owned queue buffers, including
  TEXT UTF-8 and control-frame validation.
- [x] Add per-peer FIFO queues bounded to 4 MiB encoded bytes and 256 frames.
- [x] Reject a frame larger than the byte capacity before copying its payload.
- [x] Add a nonblocking send primitive that distinguishes progress,
  would-block, and fatal socket errors.
- [x] Flush at most 64 KiB per readiness callback and preserve each frame's
  exact offset across partial writes.
- [x] Enable READ|WRITE interest while queued data remains and return to READ
  only after the queue drains.
- [x] Return explicit backpressure (`1`) when the peer queue cannot accept a
  frame; return `0` once the frame has been copied into the queue.
- [x] Clear pending frame buffers when a peer closes.
- [x] Keep `flat_runtime_ws_server_send()` as a synchronous compatibility API
  and add `flat_runtime_ws_server_send_queued()` for asynchronous delivery.
- [x] Add `flvm#90` for oversized-frame rejection and delayed-reader delivery
  of a multi-megabyte BINARY frame.
- [ ] Route automatic PONG/CLOSE responses through the outbound queue.
- [ ] Add queue-drain completion/close-handshake policy and per-runtime global
  outbound-memory accounting.
- [ ] Publish peer lifecycle and data events through the runtime socket event
  broker and expose FlatL `sockets.wsListen()` / `sockets.wsStop()`.

## Queue contract

`flat_runtime_ws_server_send_queued()` returns `0` when the frame has been
accepted for asynchronous delivery, `1` for bounded backpressure, and `-1`
for invalid/closed/error conditions. The payload is copied before return.
Each peer is limited to 4 MiB of encoded queued data and 256 frames. A single
readiness callback writes at most 64 KiB; partial offsets remain in the queue.
A drained queue removes WRITE interest, preventing a permanently-writable
socket from spinning the service thread.

The synchronous `send()` API is intentionally retained for compatibility.
New runtime/event-driven server code should use `send_queued()`.
