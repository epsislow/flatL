# TLS runtime accept integration — stage 736

## Scope

This stage is an implementation audit and integration contract for wiring the
TLS server handshake into the existing `FlatRuntimeTcp` I/O callback. It does
not claim that `tls.listen()` is operational yet.

## Source audit findings

The current accept path in `src/common/flat_runtime_tcp.c`:

1. Clones a listener policy into `TcpPeer.policy` before registering the peer.
2. Registers the accepted descriptor for READ.
3. Publishes `connection` and `open` immediately only for peers without a policy.
4. Leaves policy peers unpublished, which is the correct initial gate.

The current peer I/O path still treats every READ as raw application data and
passes it to `tcp_publish_receive()`. This is not valid for TLS: bytes received
from a TLS peer are ciphertext and must never be exposed as FlatL socket data.

The TLS stream is currently stored through the generic peer attachment API.
`flat_runtime_tls_peer_stream_access()` acquires the TCP registry mutex before
calling its callback. The I/O callback also holds that mutex while processing
peer state. Calling the public attachment-access API from inside the I/O
callback would therefore recursively acquire the same mutex and deadlock.

## Required integration contract

The next implementation step must satisfy all of the following:

- Mark TLS peers explicitly at listener creation; do not infer TLS from an
  arbitrary opaque policy pointer or callback address.
- Create exactly one server `FlatTlsStream` for each accepted TLS peer, using
  the immutable per-peer policy snapshot.
- Keep TLS stream access under a single, well-defined lifetime/locking rule.
  The event callback may operate directly on the peer attachment while holding
  the registry lock, or take a safe retained reference before unlocking. It
  must not call `flat_runtime_tls_peer_stream_access()` while already holding
  that lock.
- On READ, feed ciphertext to `flat_tls_stream_feed()`, pump the handshake,
  drain generated ciphertext, and append it to the existing bounded TCP output
  queue. Preserve an input chunk exactly if TLS reports bounded backpressure.
- On WRITE, flush only ciphertext from the TCP output queue. Update READ/WRITE
  interest from the handshake state and queued output.
- Never pass pre-handshake ciphertext to `tcp_publish_receive()`.
- Do not publish `connection` or `open` merely because OpenSSL reports OPEN:
  the handshake's final ciphertext must also have left the TLS and TCP queues.
- A TLS peer must not become application-visible until the encrypted
  application-data path is also installed. Otherwise a post-handshake READ
  would still be mishandled as raw TCP. Until that path exists, keep the peer
  gated and do not publish application events.
- On handshake failure, EOF, cancellation, or runtime teardown, remove the
  descriptor from the poller and release the stream and policy exactly once.
- Preserve the raw TCP path and `task.spawnFor` handler result semantics.

## Recommended implementation sequence

1. Add an explicit TLS transport kind to the policy-listener registration path.
2. Initialize the TLS stream atomically for accepted TLS peers before their
   first I/O callback can process data.
3. Add a dedicated TLS branch in `tcp_io_callback` for ciphertext input and
   handshake output only.
4. Add focused real-socket tests for fragmented ClientHello, partial writes,
   output backpressure, EOF during handshake, handshake failure, and ensuring
   no raw ciphertext event is published.
5. In a separate stage, add post-handshake TLS plaintext read/write integration;
   only then enable `connection`/`open` publication after the flush barrier.

## Validation status

No runtime integration is implemented by this document. The existing TLS
primitive tests remain the validation baseline. The next code stage must add
new focused tests before claiming the accept path is integrated.
