# 193 – TLS Runtime Client Candidate Fallback & Transition (Stage 753)

## Goal

Prove that the outbound TLS client can reuse its one client `FlatTlsStream` while the TCP transport advances from a failed address candidate to a later successful candidate. Also prove that cancellation and the original connect deadline remain authoritative during the transition between candidates.

## Implementation

- Reused the existing TCP candidate iteration and nonblocking-connect completion path; no second resolver or generic fallback mechanism was introduced.
- Added a `FLAT_RUNTIME_TESTING`-only attachment-aware two-candidate loopback helper. The helper transfers attachment ownership only on success and initializes the same TLS peer state used by `flat_runtime_tls_connect()`.
- Added a TLS-only test wrapper that accepts a pre-created `FlatTlsStream`, allowing the test to retain its pointer and verify stream identity after fallback.
- Added a test-only candidate-transition pause/count seam. It pauses after the first TLS candidate fails and before the next candidate is attempted. The condition wait releases the registry mutex so `tcpClose()` and the deadline timer can race deterministically.
- Corrected timeout classification for the no-descriptor interval between candidate attempts: it remains `tls-connect/timeout`, not `tls-handshake/timeout`.
- Added real-socket TLS coverage for:
  - First loopback candidate refused, second TLS listener candidate succeeds.
  - The exact same `FlatTlsStream` reaches `FLAT_TLS_STATE_OPEN` after fallback.
  - Cancellation while paused between candidates publishes exactly one `close`, with no `error` or `open`.
  - Expiration of the original deadline while paused between candidates publishes exactly one `tls-connect/timeout` error and one `close`, with no `open`.
- Existing generic TCP fallback remains unchanged and is retained as a regression test.

## Validation

- `bin/run_tests 'tls[14-18]'` – 5/5 passed.
- TLS client hardening executable repeated five times – 5/5 passed.
- `bin/run_tests 'flvm[112]'` – passed.
- Clean `make -s flvm tls=1 -j2` – passed.
- Clean `make -s flvm tls=0 -j2` – passed.
- Full FlatL suite was not run.

## Not included

- An explicit IPv6-to-IPv4 or IPv4-to-IPv6 TLS candidate matrix. Stage 753's deterministic test seam uses two IPv4 loopback candidates so the primary lifecycle assertions do not depend on host IPv6 availability.
- Expired-certificate fixture coverage.
- Public FlatL native `tls.connect()` registration and runnable example.

## Next

Add explicit TLS candidate-family coverage where supported, expired-certificate verification, and any remaining lifecycle cases. Then reassess readiness for public native `tls.connect()` registration, documentation, and runnable examples.
