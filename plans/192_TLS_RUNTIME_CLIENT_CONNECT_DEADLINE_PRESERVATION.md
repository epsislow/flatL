# 192 – TLS Runtime Client Connect Deadline Preservation (Stage 752)

## Goal

Make the outbound TLS client's original `timeout_ms` deadline authoritative across DNS resolution, TCP candidate attempts, and TLS handshake startup. A fallback attempt must never receive a fresh timeout window, and a delayed resolver or candidate transition must not attach a new socket after the original deadline has elapsed.

## Implementation

- `tcp_resolver_try_next_locked()` checks the peer's original absolute `connect_deadline_ms` before starting each resolved-address candidate. It does not reset or extend the deadline.
- The TLS connect-completion failure path reports `tls-connect/timeout` when the deadline has elapsed before another candidate can be attempted; ordinary exhaustion remains `tls-connect/io`.
- The raw TCP fallback path likewise reports `connect/timeout` when its original deadline has elapsed, while ordinary candidate exhaustion remains `connect/io`.
- The connect timer now distinguishes TLS TCP-connect timeout (`tls-connect/timeout`) from TLS handshake timeout (`tls-handshake/timeout`). Existing raw TCP timeout classification remains `connect/timeout`.
- The asynchronous resolver completion path checks the original deadline before attaching candidates and emits the transport-appropriate timeout event if the resolver completed too late.
- Added a deterministic TLS DNS-timeout test. It pauses resolver workers, starts `flat_runtime_tls_connect()` with a short deadline, and verifies exactly one timeout error (`operation=tls-connect`, `category=timeout`), exactly one `close`, and no `open`, including after the resolver is resumed.

## Validation

- `make -s test-runtime-tls-client-connect-hardening` – passed.
- TLS client hardening executable repeated five times – 5/5 passed.
- `make -s test-runtime-tcp-async-dns` – passed.
- `make -s test-runtime-tcp-resolver-queue` – passed.
- `make -s test-runtime-tcp-resolver-lifecycle` – passed.
- `make -s test-runtime-tcp-active-resolver` – passed.
- Clean `make -s flvm tls=1 -j2` – passed.
- Clean `make -s flvm tls=0 -j2` – passed.
- Full FlatL test suite was not run.

## Not included

- A deterministic TLS-specific integration test that proves fallback from a refused first address to a later successful address. The current TLS callback path needs a dedicated, reliable test seam before that scenario can be asserted; no flaky test or unverified fallback claim is included in this stage.
- Cancellation exactly between two candidate attempts.
- Expired-certificate fixture coverage.
- Public FlatL native `tls.connect()` registration and runnable example.

## Next

Add a deterministic TLS candidate-attempt seam and complete the TLS-specific address fallback matrix: first-candidate refusal, later-candidate success, cancellation during candidate transition, and deadline expiry across attempts. Then add expired-certificate verification coverage before exposing the public `tls.connect()` API.
