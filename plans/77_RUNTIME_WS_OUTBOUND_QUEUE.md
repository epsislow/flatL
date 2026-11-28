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
- [x] Route automatic PONG/CLOSE responses through the outbound queue.
- [x] Add close-after-flush policy: reject later sends and close the descriptor
  only after earlier frames and the CLOSE response drain.
- [ ] Add per-runtime global outbound-memory accounting.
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


## Archive 405 — automatic control replies and close-after-flush

- [x] Queue automatic PONG responses from the I/O callback using the bounded
  outbound FIFO; do not perform synchronous writes on the service thread.
- [x] Queue an echoed CLOSE frame and mark the peer close-after-flush.
- [x] Reject application sends after CLOSE has been queued.
- [x] Preserve FIFO order so earlier application frames drain before CLOSE.
- [x] Remove the peer from reactor readiness and close its descriptor only
  after the queue reports close-after-flush completion.
- [x] Keep PING/PONG/CLOSE observable through the runtime event queue.
- [x] Update the compatibility receive wrapper to avoid duplicate PONG/CLOSE
  writes; it consumes control events already handled by the I/O service.
- [x] Add `flvm#91` for automatic PONG, CLOSE echo, event publication, and
  peer EOF after the close response is flushed.

The runtime still lacks a global outbound-memory budget and FlatL-level server
natives. Per-peer bounds remain 4 MiB / 256 frames.

## Archive 406 — registry-wide outbound memory budget

- [x] Add a 16 MiB aggregate encoded-frame budget per WebSocket registry/runtime.
- [x] Add an aggregate cap of 1024 queued/in-flight frame reservations.
- [x] Reserve aggregate bytes and frame slots before allocating encoded buffers,
  so concurrent enqueues cannot temporarily bypass the configured budget.
- [x] Release reservations only when a complete frame is flushed or its peer
  closes and the remaining queue buffers are freed.
- [x] Preserve the existing per-peer limits of 4 MiB / 256 frames.
- [x] Return the existing `1` backpressure result when either aggregate limit
  is reached, with an explicit runtime-wide budget diagnostic.
- [x] Add `flvm#92` covering aggregate backpressure across multiple peers and
  budget recovery after closing a peer.

The global budget counts each encoded frame's full allocation until that frame
has completely flushed; partial socket writes do not release memory accounting
because the full frame buffer remains allocated. Reservations include frames
being encoded concurrently, and are rolled back on validation/allocation/peer
queue failures. A closed peer releases all remaining frame reservations.
