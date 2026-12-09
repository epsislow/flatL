# Plan 210 — Native WSS Client Transport

## Goal

Make the existing public `wss.connect(url, connectTimeoutMs?, maxFrameBytes?)`
usable on native builds even when the linked libcurl does not advertise the
`ws`/`wss` protocols. Preserve the FlatL API and event lifecycle. Plain
`ws.connect()` and TCP APIs remain unchanged.

## Design

- Keep `flat_ws_connect()` as the common transport entry point. Dispatch
  `ws://` to the existing libcurl WebSocket implementation and `wss://` to a
  dedicated OpenSSL-backed native transport.
- The WSS client uses TLS 1.2 or newer, the system/default OpenSSL trust paths,
  SNI, and certificate hostname verification. There is no verification-off
  fallback and no new public TLS handshake API.
- Complete the TLS handshake and RFC6455 HTTP Upgrade before publishing the
  runtime `socket/open` event. Verify the HTTP 101 response, Upgrade and
  Connection headers, and `Sec-WebSocket-Accept`.
- Mask client frames with cryptographically secure random bytes. Keep the
  existing `FlatWsConnection` API, event reader, send path, and runtime socket
  ownership unchanged.
- When TLS is disabled, native WSS reports unavailable. Browser WASM continues
  to use its existing browser WebSocket adapter.

## Validation

- `flvm#228`: local TLS/WebSocket peer validates native transport, certificate
  trust and hostname verification, Upgrade accept validation, client masking,
  and TEXT echo.
- `flvm#229`: full public FlatL `wss.connect()` path validates runtime socket
  registration, open/receive event publication, and TEXT echo.
- Retain `flvm#222-227` and `flvm#072` regressions. Run TLS focused regressions.
- Do not run the full suite by default. Windows/MSYS2 and Termux builds remain
  platform validation tasks; the POSIX loopback E2E cases skip on Windows shell.

## Stage 770 implementation status

Implemented the native OpenSSL transport and public runtime integration. The
existing libcurl WebSocket backend remains the `ws://` path. Focused native
validation passed in the Stage 770 archive; full-suite and cross-platform
validation were not run.
