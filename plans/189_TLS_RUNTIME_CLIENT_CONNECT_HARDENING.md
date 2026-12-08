# 189 – TLS Runtime Client Connect Hardening (Stage 749)

## Goal

Harden the outbound TLS runtime path introduced in Stage 748 against cancellation
while DNS work is queued or active and while the TLS handshake is in progress.
Verify that certificate-chain and peer-hostname failures terminate the connection
without ever publishing `socket/open`.

## Implementation

- Added `test/cases/tls/018_runtime_client_connect_hardening/`.
- Added deterministic queued-DNS cancellation coverage using the runtime TCP
  resolver test pause hook. Closing the TLS socket must publish one `close` and
  suppress late `error`/`open` events when the resolver result arrives.
- Added deterministic active-DNS cancellation coverage by holding a resolver
  worker after dequeue, closing the TLS socket, then allowing the worker to
  finish. The canceled result must not resurrect the peer or publish events.
- Added real-socket handshake cancellation and timeout coverage: a plain TCP
  listener accepts the connection but deliberately does not speak TLS. The
  client is first closed manually while its automatic handshake is pending,
  then a separate attempt is allowed to reach its deadline.
- Added real-socket verification failure coverage for both a trusted
  certificate with a mismatched peer hostname and an untrusted certificate.
  Both cases require exactly one `error` and one `close`, and no `open`.
- Extended the existing connect deadline across the outbound TLS handshake,
  including immediately connected numeric-address paths. The timer now expires
  peers while `tls_handshake_pending` remains set and reports a
  `tls-handshake/timeout` error before the single `close` event.
- Generalized the internal handshake error description so it no longer calls
  every failed handshake a server handshake; the same path handles TLS clients.

## Validation

- `make -s test-runtime-tls-client-connect-hardening` – passed.
- `bin/run_tests 'tls[14-18]'` – 5/5 passed.
- `bin/run_tests 'flvm[112,115]'` – 2/2 passed.
- Clean `make flvm tls=1 -j2` – passed.
- Clean `make flvm tls=0 -j2` – passed.
- Final clean `make flvm tls=1 -j2` – passed.

## Not included

- A dedicated deterministic pause point between DNS completion and TCP
  `connect()` completion. TCP cancellation in that narrow phase remains a
  follow-up test seam.
- Expired-certificate fixture coverage.
- Public FlatL native `tls.connect()` registration and its runnable example.
