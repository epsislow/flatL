# Stage 739 — TLS application-record adapter

## Scope

Validate the existing bounded `FlatTlsStream` application-record operations
before wiring them into `FlatRuntimeTcp`. Do not expose TLS ciphertext to
FlatL receive events and do not alter plain TCP behavior.

## Changes

- Add `flat_tls_stream_pending_plaintext()` as a read-only queue occupancy
  accessor, matching the existing pending-ciphertext accessor.
- Add `012_application_records`, which completes a client/server handshake,
  sends application plaintext in both directions, transfers encrypted records
  in deliberately fragmented chunks, pumps the receiving stream, and checks
  the plaintext queue before and after draining.
- Document the boundary between adapter validation and the still-pending
  runtime send/receive integration.

## Validation

- `make test-tls-application-records TEST_BIN=/tmp/flatl_tls_app`
- `make test-tls-stream TEST_BIN=/tmp/flatl_tls_stream`
- `make test-tls-foundation TEST_BIN=/tmp/flatl_tls_foundation`
- Compile `src/tls/flat_tls_stream.c` with `-Wall -Wextra`.

## Not included

This stage does not route `flat_runtime_tcp_send()` through TLS, does not
publish decrypted bytes from the TCP callback, and does not implement
close-notify or runtime-level backpressure. Those remain the next integration
work, requiring bounded plaintext-send retention and receive-event retry
semantics in the existing TCP runtime.
