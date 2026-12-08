# TLS Runtime Application Record I/O — Stage 740

## Scope

Connect the bounded TLS stream to the existing `FlatRuntimeTcp` peer path for
server-side accepted TLS peers. Do not introduce a second event loop, socket
abstraction, per-connection thread, or public `tls.handshake()` API.

## Runtime behavior

- An accepted peer from a TLS-policy listener owns a server `FlatTlsStream`
  and a bounded plaintext-send queue.
- The existing `tcp_io_callback` advances the handshake. It withholds
  `connection` and `open` until TLS is OPEN and the final handshake ciphertext
  has been flushed to the socket.
- After the gate opens, READ bytes are ciphertext: feed, pump, and publish only
  decrypted plaintext through the existing receive event broker.
- `flat_runtime_tcp_send()` detects TLS peers, queues plaintext, encrypts it
  nonblocking, and appends generated ciphertext to the ordinary TCP output
  queue. Raw TCP behavior is unchanged.
- Plaintext and ciphertext queues share the existing per-peer and runtime
  queue budgets. Receive-event backpressure retains the exact plaintext chunk
  and pauses READ readiness until consumption resumes.
- `flat_runtime_tcp_shutdown_write()` rejects TLS peers until close_notify is
  implemented; a raw TCP FIN must not be used as a TLS close substitute.

## Deliberate limitations

This stage integrates the accepted-server application record path only. It
does not add `tls.connect()`, TLS client handshake, close_notify, WSS, or a
public FlatL TLS native module. TLS peer close currently remains an abortive
transport close rather than a graceful TLS shutdown.

## Validation

- All 13 existing TLS Make targets pass, including application-record adapter
  tests.
- `src/common/flat_runtime_tcp.c` compiles with `FLAT_WITH_TLS=1` and
  `FLAT_WITH_TLS=0` under `-Wall -Wextra -Werror`.
- Native `flvm` target builds with TLS enabled.
- Full FlatL test suite is not run in this stage.
