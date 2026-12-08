# 191 – TLS Runtime Client Connect Completion Cancellation (Stage 751)

## Goal

Close the outbound TLS client's remaining cancellation race at the OS-level
nonblocking TCP connect completion boundary. DNS cancellation was covered in
Stage 750; this stage deterministically pauses the completion callback so the
application can close the TLS socket before the runtime processes that callback.

## Implementation

- Added `FLAT_RUNTIME_TESTING`-only connect-event pause/count state to the TCP
  runtime registry.
- The I/O callback pauses only for a peer that is still in `connecting` state
  and only for write/error/hangup notifications associated with connect
  completion. The condition wait releases `tcp->mutex`, allowing
  `flat_runtime_tcp_close()` to remove and close the peer.
- Added test-only accessors:
  - `flat_runtime_tcp_test_connect_event_pause()`
  - `flat_runtime_tcp_test_connect_event_count()`
- Extended TLS runtime client hardening case 018 with a real-socket test using
  numeric IPv4 (therefore bypassing DNS). It waits until the nonblocking
  connect completion callback is parked, closes the TLS socket, resumes the
  callback, and verifies exactly one `close` with no late `error` or `open`.
- Updated the case description and Makefile target comment to reflect the
  expanded DNS + TCP completion cancellation coverage.
- The seam and accessors are guarded by `FLAT_RUNTIME_TESTING`; no production
  API or runtime behavior is added by the test instrumentation.

## Validation

- `bin/run_tests 'tls[18]' -v` – passed.
- `bin/run_tests 'tls[18]'` repeated five times – 5/5 passed.
- `bin/run_tests 'tls[14-18]' -v` – 5/5 passed.
- `bin/run_tests 'flvm[112,115,116]' -v` – 3/3 passed.
- Clean `make -s flvm tls=1 -j2` – passed.
- Clean `make -s flvm tls=0 -j2` – passed.
- Full FlatL test suite was not run.

## Not included

- Expired-certificate fixture coverage.
- A dedicated TLS client fallback test across multiple resolved address
  candidates. Existing TCP fallback coverage remains separate; TLS-specific
  fallback and cancellation between candidate attempts need their own tests.
- Public FlatL native `tls.connect()` registration and runnable example.

## Next

Continue with TLS-specific address fallback and terminal failure lifecycle:
verify that a failed first candidate advances to the next candidate, that
cancellation during the transition suppresses all late events, and that the
original connection deadline is preserved across attempts. Add expired
certificate coverage before exposing the public `tls.connect()` API.
