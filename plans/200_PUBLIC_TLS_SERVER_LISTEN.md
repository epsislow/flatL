# Stage 760 — Public TLS Server Listener API

## Goal

Expose the existing runtime-owned TLS listener and automatic accepted-peer
handshake through a public FlatL native without introducing a second socket
abstraction or changing plain TCP behavior.

## Public API

```flat
listenerId = tls.listen(host, port, certificateFile, privateKeyFile, backlog?)
```

- `host`: local bind address or hostname.
- `port`: integer from `0` through `65535`; zero requests an ephemeral port.
- `certificateFile`: PEM server certificate path.
- `privateKeyFile`: PEM private-key path matching the certificate.
- `backlog`: integer from `1` through `1024`, default `128`.
- Returns the ordinary TCP listener ID. Obtain its event source and bound port
  through `sockets.tcpSource()` and `sockets.tcpBoundPort()`; stop it with
  `sockets.tcpStop()`.

Accepted peers use the existing `connection`, `open`, `receive`, `error`, and
`close` socket events. The TLS handshake is automatic; receive events contain
plaintext and `sockets.tcpSend()` encrypts plaintext for TLS peers. No TLS
ciphertext or explicit handshake operation is exposed to FlatL.

## Ownership and limitations

The runtime callback creates a server `FlatTlsContext` from the PEM paths.
`flat_runtime_tls_listen()` snapshots the immutable context into the listener;
the temporary caller handle is released after creation. Existing accepted-peer
policy snapshots keep already accepted streams independent of listener stop.

This first public API does not expose client-certificate authentication. It is
available only on native builds with TLS enabled; virtual TCP and browser WASM
remain unsupported. `sockets.tcpListen()` remains plain TCP.

## Implementation

- Added `FLAT_NATIVE_TLS_LISTEN` and the `tls.listen` native signature.
- Added native argument validation and the TLS listener task-bridge callback.
- Added runtime creation of the server context and automatic policy attachment.
- Added `examples/tls/server_echo.fl` and public API documentation.
- Added an end-to-end public-native test that connects with a verified TLS
  client and confirms plaintext echo through the existing TCP APIs.

## Validation

- `make -j2` — PASS.
- `make -B -j2 tls=0 flvm` — PASS (TLS-disabled build).
- `make -B -j2 tls=1 flvm flc` — PASS (TLS-enabled build restored).
- `make docs` — PASS, 85 sections.
- `bin/run_tests 'tls[19-22]' -v -e` — 4/4 PASS.
- Full test suite not run.
