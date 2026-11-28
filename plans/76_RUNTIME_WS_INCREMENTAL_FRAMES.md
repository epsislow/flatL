# Runtime WebSocket incremental frame processing

## Goal

Move post-upgrade peer traffic from the synchronous `flat_ws_server_peer_receive()`
path to bounded, readiness-driven frame processing owned by `FlatIoService`.
The I/O callback must remain native-only: no VM execution, FlatValue creation,
or calls into task dispatch.

## Archive 401 — incremental frame decoder

- [x] Add an opaque incremental RFC 6455 client-frame reader.
- [x] Consume arbitrary input fragments and report the exact number of bytes consumed.
- [x] Require client masking and validate RSV/opcode, control-frame constraints,
  extended-length canonical encoding, and configured message limits.
- [x] Reassemble continuation frames while allowing interleaved control frames.
- [x] Validate completed text messages as UTF-8 and validate CLOSE payloads.
- [x] Expose PING, PONG and CLOSE as control events for the runtime layer to act on.
- [x] Add `flvm#88` covering byte-at-a-time delivery, fragmentation, interleaved
  PING, extended payload lengths, exact input boundaries, and malformed frames.
- [ ] Integrate the reader into registry-owned peer records and register
  upgraded peers for READ readiness.
- [ ] Queue completed messages and control events with bounded memory.
- [ ] Add nonblocking outbound frame queues, including PONG/CLOSE responses,
  partial writes, and WRITE readiness/backpressure.
- [ ] Publish peer open/message/close/error events through the runtime socket
  event source and expose the FlatL listener API.

## Decoder contract

`flat_ws_server_frame_reader_feed()` accepts a byte slice and returns at most
one complete event. `out_consumed` is the exact prefix consumed; the caller must
retain and feed any suffix. A zero result means more bytes are required, one
means an event is available, and minus one permanently fails that reader.

Data events are TEXT or BINARY and contain a complete reassembled message.
Control events preserve their wire opcode and payload. The decoder does not
write PONG/CLOSE responses itself; this keeps socket output and backpressure
under the runtime's future nonblocking send queue.

The existing synchronous receive API is unchanged in this increment.

## Archive 402 — runtime-driven frame input and bounded event queue

- [x] Attach one incremental frame reader to each upgraded registry peer.
- [x] Keep upgraded peers registered for READ readiness and switch their
  accepted sockets to nonblocking mode for frame input.
- [x] Read available bytes in bounded chunks, retain unconsumed suffixes, and
  decode multiple events without losing pipelined frame bytes.
- [x] Queue TEXT/BINARY messages and PING/PONG/CLOSE control events in a
  runtime-owned queue bounded to 1024 events and 16 MiB of queued payload.
- [x] Expose `flat_runtime_ws_server_next_event()` with explicit event-payload
  ownership and peer IDs.
- [x] Adapt the compatibility `flat_runtime_ws_server_receive()` wrapper to
  consume the same queue, preserve TEXT/BINARY return values, answer PING,
  ignore PONG, and echo CLOSE.
- [x] Preserve synchronous `flat_runtime_ws_server_send()` on nonblocking
  sockets by waiting for writable readiness when necessary.
- [x] Add `flvm#89` for runtime frame input, event delivery and compatibility
  receive/PONG behavior.
- [ ] Add a runtime-owned nonblocking outbound frame queue, partial-write
  handling, WRITE readiness and bounded backpressure.
- [ ] Publish peer lifecycle/message events through the runtime socket event
  broker and expose FlatL `sockets.wsListen()` / `sockets.wsStop()`.

**Archive 402 boundary:** incoming WebSocket frame processing is now
readiness-driven and complete messages/control events are available to the
host through a bounded queue. `next_event()` exposes control frames as-is;
the legacy `receive()` wrapper applies the traditional PING/PONG/CLOSE
behavior. Explicit sends are still synchronous, and the runtime does not yet
publish WebSocket events to FlatL tasks. See `doc_src/WEBSOCKET_SERVER.md`.
