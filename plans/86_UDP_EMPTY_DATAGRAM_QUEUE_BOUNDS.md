# UDP empty-datagram queue bounds (archive 464)

## Motivation

Archive 463 established that zero-length UDP payloads are real datagrams and
that they remain distinct queue nodes. This follow-up checks the resource-bound
consequence: because an empty payload consumes zero bytes, the queue byte
budget alone cannot limit a flood of empty datagrams. The independent queue
item-count limits must still apply.

## Regression

`flvm#135` holds the UDP sender in deterministic `WOULD_BLOCK`, enqueues the
maximum 128 per-socket datagram items with zero-length payloads, and verifies
that the next enqueue is rejected. It then releases backpressure, receives all
128 empty datagrams individually, and confirms that a subsequent empty send
succeeds on the same socket.

This is a runtime/native regression only. It does not change queue limits,
public FlatL syntax, or the UDP API.

## Validation

- `test-runtime-udp-empty-queue-limit` — PASS.
- `flvm#135` — repeated focused runs recorded in the archive checkpoint.
- `flvm[129-135]` — PASS.
- `make -j2 all` — PASS.
- `make docs` — PASS.

Termux validation of `flvm#135` and real Windows/Winsock execution remain
pending. The test uses the existing native-test backpressure hook and loopback
transport; no platform-specific behavior is claimed here.
