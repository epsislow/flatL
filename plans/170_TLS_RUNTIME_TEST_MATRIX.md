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
