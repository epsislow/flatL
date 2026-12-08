# 190 – TLS Runtime Client TCP Cancellation Lifecycle (Stage 750)

## Goal

Close the remaining deterministic cancellation gap in the outbound TLS client
path: cancellation after asynchronous DNS resolution has completed but before
resolved candidates are attached to the runtime TCP peer. Preserve the existing
single-terminal-event contract and ensure late resolver work cannot resurrect a
closed TLS socket.

## Implementation

- Added a `FLAT_RUNTIME_TESTING`-only resolver pause point after `getaddrinfo()`
  completes and before the worker reacquires the TCP registry lock to attach
  resolved candidates.
- The pause is outside `tcp->mutex`, allowing `tcpClose()` to remove the peer
  while the resolver is held at the boundary.
- Added test-only pause/count accessors in `flat_runtime_tcp.h` and
  `flat_runtime_tcp.c`; they are not part of the production API.
- Extended the TLS runtime client hardening test with a deterministic
  post-DNS/pre-attach cancellation case. It verifies exactly one `close` and
  no late `error` or `open` after the resolver resumes.
- Existing DNS queued/active cancellation, TLS handshake cancellation and
  timeout, hostname mismatch, and untrusted-certificate cases remain covered.

## Validation

- `make -s test-runtime-tls-client-connect-hardening` – passed.
- Repeated the TLS client hardening executable five times – 5/5 passed.
- `make -s test-runtime-tcp-resolver-queue` – passed.
- `make -s test-runtime-tcp-resolver-lifecycle` – passed.
- Clean `make -s flvm tls=1 -j2` – passed.
- Clean `make -s flvm tls=0 -j2` – passed.
- Full FlatL test suite was not run.

## Not included

- Deterministic control of OS-level nonblocking `connect()` completion after a
  resolved address has been attached to the poller. That requires a separate
  socket-connect test seam and should be handled independently from the DNS
  completion boundary covered here.
- Expired-certificate fixture coverage.
- Public FlatL native `tls.connect()` registration and its runnable example.
