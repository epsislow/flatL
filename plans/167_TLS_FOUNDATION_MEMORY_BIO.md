# Stage 716 — TLS foundation (memory BIO engine)

## Scope

Start TLS implementation without changing the existing FlatL TCP event model.
This stage deliberately stops before exposing a public native module or
attaching TLS to TCP peers.

## Decisions

- Use OpenSSL as the first native TLS provider.
- Use memory BIOs so the TLS state machine never owns sockets or performs
  blocking network I/O.
- Keep one TLS connection object per existing TCP peer in the later runtime
  integration.
- Client verification is enabled by policy; default trust paths or an explicit
  CA file are supported, and hostname verification/SNI are configured per
  client connection.
- Server contexts require a certificate chain and matching private key.
- mTLS server policy is supported by requiring and verifying client
  certificates against a configured CA file.
- Require TLS 1.2 or newer and disable compression and renegotiation.
- `WANT_READ`/`WANT_WRITE` map to a cooperative `WANT_IO` result.

## Implemented

- `include/flat_tls.h` and `src/tls/flat_tls.c` provide context, connection,
  handshake, ciphertext feed/drain, plaintext read/write, state, version,
  cipher, and error accessors.
- A native in-memory client/server handshake and plaintext roundtrip test is
  provided, with a localhost-only self-signed fixture.
- `doc_src/natives/tls.md` records current capabilities and explicit gaps.

## Not in scope

- No changes to `FlatRuntimeTcp`, socket events, `task.spawnFor()`, or TCP queue
  behavior yet.
- No `tls` native module registration and no public FlatL examples yet.
- No native platform adapter validation beyond the OpenSSL provider available
  to the build.
- No browser/WASM TLS support and no changes to HTTPS.

## Next stage

Integrate the TLS state machine with the existing runtime TCP peer registry:
feed ciphertext from receive events, drain ciphertext through bounded send
queues, and translate decrypted plaintext to existing receive events. The
handshake must be resumable without blocking the I/O thread or scheduler.
