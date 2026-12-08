# Stage 755 – Public FlatL `tls.connect()` Native API

## Goal

Expose the already implemented runtime-managed TLS client connection through a
public FlatL native without adding another socket abstraction or exposing TLS
handshake control to applications.

## Public contract

```flat
socketId = tls.connect(host, port, timeoutMs?, peerHostname?, caFile?)
```

- `host` is the TCP destination (hostname or numeric IPv4/IPv6 address).
- `port` is an integer from 1 through 65535.
- `timeoutMs` defaults to 10000 and accepts 1 through 300000. The runtime's
  existing deadline covers DNS, all TCP candidates, and TLS handshake.
- `peerHostname` defaults to `host` and is used for SNI and certificate
  hostname verification.
- `caFile` is an optional filesystem path to a PEM CA certificate bundle. It
  is not a FlatL `filePointer` ID. When omitted, OpenSSL's configured system
  trust paths are used. When supplied, that CA file is loaded as the trust
  source for the client context.

The native returns the client `socketId` immediately after peer registration.
The connection is asynchronous. The event source is obtained through the
existing `sockets.tcpPeerSource(socketId)` API. Existing `sockets.tcpSend()`,
`sockets.tcpClose()`, and socket event subscriptions are reused; application
payloads are plaintext only.

No public `tls.handshake()` is introduced. Handshake, verification, and
publication of `open` remain automatic inside the runtime.

## Implementation

- Register `tls` as a known optional native module.
- Add `FLAT_NATIVE_TLS_CONNECT` and its registry signature.
- Add the `tls.connect` native parser and runtime bridge.
- Create a verified client TLS context for each call and pass it to the
  existing `flat_runtime_tls_connect()` path. The stream's SSL object retains
  the SSL context reference after the temporary wrapper is destroyed.
- Preserve the existing runtime peer ID and event source model.
- Return the socket ID; callers use `sockets.tcpPeerSource()` for events.
- Keep the native unavailable on builds without TLS and on virtual TCP/WASM.

## Tests

`test/cases/tls/019_public_native_connect/` compiles a FlatL program that calls
`tls.connect()` with an explicit peer hostname and a relative CA-file path.
The program subscribes to `open` and sends plaintext only from the open handler.
A separate runtime hosts a real TLS listener and verifies the exact received
payload. This proves that the public native reaches the real runtime TLS path,
uses the supplied CA file, completes verification, and exposes plaintext via
the existing TCP API.

Commands executed for this stage:

- `make flvm tls=1 -j2`
- `bin/run_tests 'tls[19]'` (including five consecutive repetitions)
- `bin/run_tests 'tls[14-19]'`
- `bin/run_tests 'flvm[108,213]'`
- `make flvm tls=0 -j2`

The full FlatL test suite and Windows build were not run as part of this stage.

## Explicit non-goals

- No `tls.handshake()` API.
- No separate TLS socket/event type.
- No WSS implementation.
- No changes to raw TCP semantics.
- No claim that platform-specific OpenSSL packaging is complete.
