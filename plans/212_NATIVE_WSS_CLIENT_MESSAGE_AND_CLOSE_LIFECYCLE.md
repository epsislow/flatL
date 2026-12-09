# 212 — Native WSS Client Message and Close Lifecycle Hardening

## Goal

Complete the native `wss.connect()` client audit beyond transport deadlines by
making its receive semantics consistent for fragmented RFC6455 messages and
by preserving the peer's graceful-close payload through the public event path.

## Implementation

- Accumulate initial TEXT/BINARY frames and continuation frames into one logical
  message. Keep the original data opcode and publish only after the final
  continuation arrives.
- Permit PING/PONG/CLOSE control frames between fragments. Control frames remain
  independently visible to the existing event reader, which answers PING with
  PONG while retaining the in-progress data message.
- Enforce `maxFrameBytes` against each frame and the accumulated logical message
  to bound memory growth.
- Echo a received CLOSE payload unchanged instead of replacing its status code
  and reason with a hard-coded normal-close payload.
- Track that a WebSocket CLOSE has already been sent so final transport cleanup
  does not send a duplicate CLOSE; still complete TLS `close_notify` and release
  the SSL/socket resources.

## Tests

- Extend `flvm#230` with fragmented TEXT and large fragmented BINARY payloads.
- Interleave PING between data fragments and verify the client PONG.
- Send a non-default CLOSE code and reason and verify exact payload preservation
  by the client response.
- Retain the previous timeout, hostname verification and invalid Upgrade tests.

## Validation

Focused checks: `flvm[222-230]`, `tls[019-022]`, and `flvm[072]`.
The complete test suite and performance benchmarks are intentionally not run.

## Platform notes

The loopback TLS/WebSocket peer is POSIX-specific. Windows/MSYS2, Termux/Android
and Emscripten/WASM builds require separate validation. Existing `bin/` artifacts
are preserved in the stage archive and should be rebuilt after extraction.
