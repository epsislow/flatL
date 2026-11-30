# UDP zero-length datagram semantics — archive 463

## Scope

UDP permits a datagram with a payload length of zero. This is a message, not a read-side no-data result: the transport distinguishes it from `FLAT_UDP_IO_WOULD_BLOCK` and returns a successful receive length of zero.

## Runtime contract verified

- A zero-length inbound datagram is published as one `socket/receive` event. Its `data` property is an empty string (`VAL_STR_INLINE` with length zero), preserving the language-level string contract without allocating a string-pool payload.
- A zero-length outbound datagram is represented by a real queue node when the socket is temporarily non-writable. It increments queue item counters but contributes zero to byte counters.
- Queue draining preserves FIFO order: the empty datagram is delivered before the following non-empty binary datagram.

## Regression

`flvm#134` exercises both directions using a runtime-owned socket and a native UDP peer. It verifies the empty receive event, queues an empty outbound datagram followed by a three-byte binary payload under forced `WOULD_BLOCK`, resumes writes, and checks the exact two-datagram sequence.

## Boundary

This archive adds a regression test and documentation only. It does not alter UDP transport/runtime behavior or public FlatL API signatures.
