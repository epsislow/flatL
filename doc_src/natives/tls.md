# TLS module — implementation status

TLS is under development. The current foundation is an internal C engine, not a
registered FlatL native module. There is no public `tls.client()`,
`tls.server()`, `tls.handshake()`, or TLS socket API in this stage.

## Foundation implemented

- OpenSSL-backed TLS contexts for client and server roles.
- TLS 1.2 minimum protocol version; OpenSSL negotiates a supported newer version
  when available.
- Client peer verification can use the platform default trust paths or an
  explicitly supplied CA file. Hostname verification and SNI are configured
  per client connection.
- Server certificate chain and private-key loading, including key-pair
  consistency validation.
- Optional client-certificate verification (mTLS server policy) when a CA file
  is supplied.
- Per-connection memory BIOs. The caller feeds received ciphertext and drains
  generated ciphertext; plaintext read/write and handshake report `WANT_IO`
  rather than blocking.
- No sockets, threads, event loops, or FlatL tasks are created by the TLS engine.

## Deliberately not implemented yet

- No integration with `FlatRuntimeTcp`, `FlatRuntime` socket event sources,
  `task.spawnFor()`, bounded TCP queues, or backpressure.
- No FlatL native module registration or user-visible TLS handles.
- No TLS close-notify lifecycle or certificate-inspection API.
- No WASM TLS backend. The existing browser Fetch/HTTPS path remains separate.

The intended integration is to attach one TLS connection state machine to each
existing TCP peer. Ciphertext from the TCP `receive` path will be fed into the
TLS read BIO; drained TLS output will be queued through the existing bounded
TCP send path. Only decrypted application bytes will become FlatL `receive`
events. Handshake progress must be cooperative and must not block the I/O
thread or FlatL scheduler.

## Validation

Run `make test-tls-foundation TEST_BIN=bin/tls_foundation_test` on a native build
with the OpenSSL development package and `pkg-config` available. The test uses
an intentionally self-signed localhost certificate fixture under
`test/cases/tls/001_memory_bio_foundation/`; it is test-only and must never be
used by applications.
