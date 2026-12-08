# 194 – TLS Address-Family Fallback & Certificate Validation (Stage 754)

## Goal

Extend the Stage 753 TLS candidate-transition coverage to cross-family address fallback and explicitly reject an expired peer certificate. Keep the existing TCP candidate iteration and the single TLS stream per logical connection; do not introduce a second resolver or a new production fallback path.

## Implementation

- Generalized the `FLAT_RUNTIME_TESTING` two-candidate attachment helper to accept two numeric host/port pairs. The existing IPv4-port helper remains as a compatibility wrapper.
- Added a TLS test wrapper for explicit numeric candidate families. Production `flat_runtime_tls_connect()` and the production resolver path are unchanged.
- Added real-socket TLS tests for both candidate orders:
  - IPv6 loopback candidate refuses, then IPv4 loopback TLS listener succeeds.
  - IPv4 loopback candidate refuses, then IPv6 loopback TLS listener succeeds.
- Both tests assert that the original `FlatTlsStream` instance reaches `FLAT_TLS_STATE_OPEN`, the client publishes `open`, the server publishes `connection`, and no client error is published.
- IPv6-specific bind unavailability is reported as `SKIP`; inability to bind the IPv4 leg is a test failure.
- Added a dedicated expired certificate/key fixture with `DNS:localhost` SAN and validity from 2020-01-01 through 2020-01-02. The test trusts that certificate as its CA so expiry, rather than trust-chain absence or hostname mismatch, is the intended rejection condition.
- The expired-certificate test uses a real runtime TLS listener and real TCP sockets, and asserts exactly one `error`, exactly one `close`, and no `open` (including a short duplicate-event observation window).
- No production TLS handshake, certificate verification, TCP resolver, or Windows/WebView/WebView2 code was changed.

## Validation

- `make -s test-runtime-tls-client-connect TEST_BIN=/tmp/runtime_tls_client_connect_test` – PASS.
- `make -s test-runtime-tls-client-connect-hardening TEST_BIN=/tmp/runtime_tls_client_connect_hardening_test` – PASS.
- Expanded hardening executable repeated five additional times – 5/5 PASS.
- IPv6-to-IPv4 and IPv4-to-IPv6 real-socket TLS cases – both PASS in the current Linux environment.
- Expired certificate independently checked with OpenSSL verification (`error 10: certificate has expired`); runtime test confirms exactly one `error`, exactly one `close`, and no `open`.
- Clean `make -s flvm tls=1 -j2` – PASS.
- Clean `make -s flvm tls=0 -j2` – PASS.
- Full FlatL suite was not run. The archive does not include `bin/run_tests`, so the targeted Makefile test targets were invoked directly.

## Not included

- Public FlatL native `tls.connect()` registration and runnable language-level example.
- Production Happy Eyeballs / parallel racing; the existing resolver remains sequential candidate fallback.
- Validation on a Windows host. The test code and fixtures are portable, but Windows execution must be confirmed by the project's Windows CI/local build.

## Next

Review the complete TLS client runtime lifecycle and decide whether the implementation is ready for public `tls.connect()` registration, documentation, and runnable examples.
