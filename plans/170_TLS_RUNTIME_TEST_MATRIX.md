# TLS Runtime Test Matrix

This matrix is the acceptance gate for the upcoming `FlatRuntimeTcp` integration.

| Area | Required assertion |
|---|---|
| Listener atomicity | TLS context is bound before accept readiness can run |
| Server handshake | `connection` and peer `open` are withheld until handshake succeeds |
| Client handshake | peer `open` is withheld until TLS handshake and certificate/hostname verification succeed |
| Receive | application `receive` contains plaintext only; handshake and TLS records never leak |
| Send | application plaintext is encrypted before entering the TCP output buffer |
| Backpressure | encrypted output and decrypted input remain bounded; retries preserve byte order |
| Fragmentation | handshake and application records work across arbitrary TCP chunk boundaries |
| Failure | invalid certificate, hostname mismatch, malformed record, and abrupt EOF close cleanly |
| Lifecycle | close, half-close, listener stop, runtime cancellation, and destruction release TLS state once |
| Isolation | one peer's TLS failure does not affect other peers or listeners |
| Compatibility | non-TLS TCP behavior and event payloads remain unchanged |

Tests must use the existing `bin/run_tests` harness and avoid timing-only sleeps. Runtime integration tests must exercise the real `FlatRuntimeTcp` registry and event publication path, not only `FlatTcpTransport` or Memory BIO pairs.

## Stage 732 — TLS bridge handshake publication gate

The TCP/TLS bridge now exposes an optional one-shot `handshake_ready` callback.
It is invoked only after the underlying stream reaches `FLAT_TLS_STATE_OPEN`,
after pending handshake ciphertext has been handed to the transport enqueue
callback. A bridge reports `is_open` only after that callback succeeds. This
provides the publication gate needed by `FlatRuntimeTcp`: a TLS listener must
not publish `connection` or peer `open` before this point. Callback failure is
fatal to the bridge. The legacy constructor remains source-compatible and
uses no callback.

This stage strengthens the bridge contract and its end-to-end TLS test; it does
not yet wire the callback into `FlatRuntimeTcp` accept/read/write processing.
That runtime event-loop integration and encrypted application-data routing
remain subsequent work.
