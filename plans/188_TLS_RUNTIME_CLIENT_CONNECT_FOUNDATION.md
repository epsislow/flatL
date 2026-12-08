# 188 – TLS Runtime Client Connect Foundation (Stage 748)

## Goal

Attach a client-role TLS stream to a runtime TCP peer before the peer is
registered with the existing I/O service. Complete TCP connection and TLS
handshake asynchronously, and publish `socket/open` only after successful
certificate and hostname verification and after the final handshake flight is
flushed.

## Implementation

- Added `flat_runtime_tcp_connect_with_attachment()`. The attachment and its
  release callback are installed before I/O registration; ownership transfers
  only on success.
- Reused the existing DNS resolver and address fallback. TLS peers retain their
  client stream while TCP candidates are attempted; a failed candidate does not
  restart the TLS handshake because no handshake starts until TCP connects.
- Added `flat_runtime_tls_connect()`, which constructs a client stream with the
  explicit peer hostname and hands it to the TCP registry.
- Reused the existing nonblocking TLS handshake and application-record paths.
  Client peers publish only `open`; accepted server peers continue publishing
  `connection` on the listener followed by `open` on the peer.
- Corrected the TLS-disabled preprocessor guard to require
  `defined(FLAT_WITH_TLS) && FLAT_WITH_TLS` and ensured the main `flvm` link
  command receives `CPPFLAGS`, so `tls=0` genuinely excludes TLS runtime code.

## Validation

- `make flvm tls=1 -j2` – passed.
- `bin/run_tests 'tls[14-17]'` – 4/4 passed.
- `bin/run_tests 'flvm[108,213]'` – 2/2 passed.
- `make flvm tls=0 -j2` after clean – passed.
- Test 017 uses two real `FlatRuntime` instances, a TLS listener, asynchronous
  `localhost` resolution, trusted certificate and hostname verification,
  automatic handshake, and bidirectional plaintext exchange.

## Not included

- Public FlatL native `tls.connect()` registration and its FlatL-level example.
- WSS client/server integration.
- Additional stress tests for client-side cancellation during DNS, TCP connect,
  and TLS handshake.
