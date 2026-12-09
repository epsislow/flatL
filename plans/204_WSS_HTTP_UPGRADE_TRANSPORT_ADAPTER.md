# Stage 764 — HTTP Upgrade over Peer Transport

## Goal

Make the incremental RFC 6455 HTTP Upgrade parser consume and produce plaintext
through a caller-supplied I/O adapter. This is the next seam required for WSS:
TLS records are terminated by `FlatTlsStream`, while the existing HTTP parser
continues to see ordinary HTTP bytes.

## Implementation

- Added `flat_ws_server_upgrade_begin_io()` with borrowed context and read/write
  callbacks. The original descriptor-based `flat_ws_server_upgrade_begin()`
  remains intact for existing TCP-only callers.
- Refactored the incremental Upgrade step to use the callbacks when supplied.
  The parser still reads one byte at a time through `CRLFCRLF`, so bytes
  pipelined after the HTTP headers remain in the transport plaintext queue for
  the WebSocket frame reader.
- The WebSocket registry now configures accepted peers as nonblocking and
  starts the asynchronous Upgrade through `FlatWsPeerTransport` callbacks.
  The frame reader and outbound frame queue continue to use that same peer
  transport.
- Kept the low-level server transport independent of the concrete peer
  transport implementation by using generic callbacks. This preserves
  standalone TCP-only target link dependencies.

## Focused coverage

`flvm#224` now performs a Memory-BIO TLS handshake, sends a valid RFC 6455
Upgrade request through the TLS plaintext adapter, advances the actual
incremental Upgrade parser, verifies the `101 Switching Protocols` response
and `Sec-WebSocket-Accept`, and confirms bytes pipelined after `CRLFCRLF`
remain available to the frame reader.

Existing regression coverage:

- `flvm#077`: valid RFC 6455 Upgrade response.
- `flvm#079`: WebSocket server registry ownership and close behavior.
- `flvm#086`: incremental Upgrade and preservation of pipelined frame bytes.
- `flvm#088`: incremental frame reader.

## Remaining work before `wss.listen()`

- Add a WSS listener record that owns a server TLS context/policy.
- Create a TLS stream for each accepted peer and advance the handshake in the
  runtime reactor before starting HTTP Upgrade.
- Pump socket ciphertext into/out of `FlatTlsStream` with bounded queues and
  correct WANT_READ/WANT_WRITE readiness.
- Ensure handshake, Upgrade, frame I/O and close paths share one lifecycle and
  clean up correctly on cancellation, timeout and peer disconnect.
- Add end-to-end WSS listener/client tests, concurrent peer tests and TLS
  close-notify coverage.

## Stage boundary

This stage makes the existing HTTP Upgrade parser transport-agnostic and routes
registry Upgrade I/O through the plaintext adapter. It does not create TLS
streams for accepted WSS peers, does not drive TLS socket I/O in the reactor,
and does not expose `wss.listen()` yet.
