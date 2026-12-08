# TLS runtime close_notify and EOF (stage 743)

## Engine and stream adapter

- `flat_tls_shutdown()` starts or advances the OpenSSL `SSL_shutdown()` exchange.
- `flat_tls_feed_eof()` marks the Memory BIO input exhausted after all bytes
  received before TCP EOF have been fed.
- A received `close_notify` transitions the connection to CLOSING; the stream
  pump responds with its own close notification and reaches CLOSED when both
  directions have exchanged alerts.
- Transport EOF without a peer `close_notify` is a TLS truncation/error.
- Stream shutdown is nonblocking and generated alert bytes are drained through
  the same bounded ciphertext queue as all other TLS output.

## Runtime integration

- `flat_runtime_tcp_shutdown_write()` now accepts an established TLS peer.
- Application plaintext and its ciphertext must drain before the local
  close_notify is generated.
- The close_notify ciphertext must leave the ordinary TCP output queue before
  the runtime calls the underlying TCP shutdown-write operation.
- The read side remains active while waiting for the peer close_notify.
- Application EOF is published only after TLS reaches CLOSED and buffered
  plaintext has been published.
- `flat_runtime_tcp_close()` intentionally remains immediate abort/teardown.

## Validation and remaining work

- Added `test/cases/tls/013_shutdown` for bidirectional close_notify and abrupt
  EOF rejection.
- The stream-level test does not replace a real FlatRuntimeTcp socket test.
  The next validation should exercise shutdown ordering and simultaneous
  application data / close_notify over actual nonblocking sockets, including
  cancellation during shutdown.
