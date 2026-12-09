# Stage 761 — Public Secure WebSocket Client API

## Goal

Expose an explicit secure WebSocket client entry point while preserving the
existing `sockets.wsConnect()` behavior and using the existing WebSocket client
transport. The entry point must reject clear-text `ws://` URLs.

## Public API

```flat
socketId = wss.connect(url, connectTimeoutMs?, maxFrameBytes?)
```

- `url` must be a non-empty `wss://` URL.
- `connectTimeoutMs` defaults to 10,000 ms and is bounded to 1–86,400,000.
- `maxFrameBytes` defaults to 1 MiB and is bounded to 1–1 GiB.
- The TLS handshake and WebSocket HTTP Upgrade are handled by the underlying
  client transport. `open` is published only after the WebSocket connection is
  established.
- The returned socket ID is used with `sockets.wsSend()`,
  `sockets.wsSendBinary()`, and `sockets.wsClose()`.

Native builds use libcurl's WSS support and configured trust store. Browser
WASM uses the browser WebSocket implementation and browser certificate policy.
The application sees WebSocket frames, never TLS ciphertext.

## Server-side boundary

This stage intentionally does not expose `wss.listen()`. The current native
WebSocket server registry and HTTP Upgrade/frame parser operate directly on raw
socket descriptors. A secure listener must insert a nonblocking TLS stream
between descriptor I/O and both the HTTP Upgrade parser and WebSocket frame
reader, including output queue flushing, handshake readiness, close_notify,
backpressure and shutdown ownership. Reusing `tls.listen()` without that
adapter would incorrectly feed encrypted bytes to the HTTP parser. Implement
that transport adapter as a distinct follow-up stage before exposing
`wss.listen()`.

## Implementation

- Added `FLAT_NATIVE_WSS_CONNECT` and `wss.connect` native metadata.
- Added strict `wss://` URL validation and reused the existing runtime WebSocket
  client bridge.
- Kept `sockets.wsConnect()` unchanged and scheme-selectable.
- Added `examples/wss/client_echo.fl` and public documentation.
- Added `flvm#222` to compile the public API and runnable example.

## Validation

- `make -j2 flvm flc` — PASS.
- `make docs` — PASS, 85 sections.
- `make -B -j2 http=0 flvm flc` — PASS (WSS/HTTP-disabled compatibility build).
- `make -B -j2 http=1 flvm flc` — PASS (HTTP/WebSocket build restored).
- `bin/run_tests 'flvm[222-223]' -v -e` — 2/2 PASS.
- `bin/run_tests 'flvm[72]' -v -e` — 1/1 PASS.
- `bin/run_tests 'tls[19-22]' -v -e` — 4/4 PASS.
- Full test suite not run. Native WSS against a live external TLS WebSocket endpoint
  and browser WASM runtime execution remain platform/integration checks.
