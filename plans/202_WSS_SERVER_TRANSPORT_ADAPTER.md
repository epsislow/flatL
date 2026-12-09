# Stage 762 — WSS Server Transport Adapter Design

## Goal

Prepare the existing native WebSocket server registry for a TLS-backed peer
transport without changing the current `ws.listen()` behavior. This is an
architecture/readiness stage; it does not expose `wss.listen()` yet.

## Findings from Stage 761 source

- `FlatWsServerRegistry` owns listeners and peers independently from the raw
  TCP runtime registry.
- `WsPeerRec.value` is currently a raw descriptor.
- The incremental HTTP Upgrade object performs direct `recv()` / `send()` on
  that descriptor.
- The frame input path calls `flat_ws_server_peer_recv_nonblocking()` on the
  descriptor, and the outbound queue flush calls
  `flat_ws_server_peer_send_bytes_nonblocking()`.
- The runtime I/O reactor watches the raw peer descriptor and drives the
  incremental Upgrade and frame-reader states.
- `FlatTlsStream` is already a bounded nonblocking Memory-BIO adapter. It owns
  TLS state but deliberately does not own or access a socket; the caller feeds
  ciphertext, pumps TLS, drains ciphertext, and reads/writes plaintext.

Therefore `wss.listen()` cannot safely reuse `tls.listen()` as-is. The WSS
listener must remain a WebSocket listener whose accepted peers each acquire a
server-role `FlatTlsStream` from a cloned listener TLS policy.

## Intended architecture

### Listener

- Keep a WebSocket listener registry entry and its existing accept/readiness
  lifecycle.
- Add an optional cloned TLS server policy to the listener record.
- Plain `ws.listen()` stores no TLS policy and follows the current path.
- `wss.listen()` loads certificate/key into a TLS context and stores that policy.
- On accept, clone/create one independent server-role TLS stream for the peer.
  The peer record owns that stream; the listener retains only its policy.

### Peer state machine

1. `TLS_HANDSHAKE`: reactor reads ciphertext, feeds the TLS stream, pumps it,
   and flushes generated ciphertext. No HTTP parser or WebSocket event is
   allowed to run in this state.
2. `HTTP_UPGRADE`: after TLS reaches OPEN, the existing incremental HTTP
   Upgrade parser consumes decrypted plaintext and its 101 response is queued
   as plaintext through TLS.
3. `OPEN`: the existing RFC 6455 frame reader consumes decrypted plaintext;
   outbound frames enter the existing bounded queue and are encrypted while
   flushing.
4. `CLOSING`: send the WebSocket CLOSE response first, then perform TLS
   `close_notify` when the queued frame has drained.
5. `CLOSED` / `FAILED`: release the peer TLS stream exactly once, then close
   the underlying descriptor through the existing registry ownership path.

### Transport abstraction

Introduce a per-peer transport interface used by HTTP Upgrade and WebSocket
frame I/O. The raw TCP implementation remains the default. The TLS-backed
implementation exposes plaintext read/write semantics while the reactor owns
ciphertext socket I/O and readiness interest. The parser and frame codec remain
unchanged and must never receive ciphertext.

The abstraction must preserve:

- partial reads and writes;
- bounded ciphertext/plaintext queues and explicit backpressure;
- correct READ versus WRITE readiness, including TLS WANT_READ/WANT_WRITE;
- no busy-loop when TLS has no pending output;
- no loss of bytes when TLS records contain data beyond the current HTTP
  header or WebSocket frame;
- one owner for peer descriptor and TLS stream teardown;
- graceful WebSocket CLOSE followed by TLS close_notify, with bounded shutdown
  and forced-close fallback.

## Public API target (later stage)

```flat
listener = wss.listen(host, port, certificateFile, privateKeyFile, backlog?)
```

The listener/peer operations should mirror `ws.listen()` and reuse the same
socket source event model. `ws.listen()` remains clear-text and unchanged.

## Required tests before exposing `wss.listen()`

- Existing raw WebSocket listener, Upgrade, frame, backpressure, and close
  suites remain unchanged and pass.
- TLS handshake success and failure for accepted WebSocket peers.
- Client sends HTTP Upgrade only after TLS is OPEN.
- Server's 101 response is encrypted and client sees plaintext HTTP headers.
- Fragmented and coalesced TLS records do not lose HTTP/frame bytes.
- Text, binary, ping/pong, and close frame round trips over WSS.
- Partial ciphertext writes and bounded-queue backpressure resume correctly.
- Peer close during TLS handshake, HTTP Upgrade, frame receive, and outbound
  flush releases resources exactly once.
- TLS close_notify and timeout/forced-close paths.
- Multiple simultaneous peers each own independent TLS stream state.
- Build with TLS disabled retains the current `ws.listen()` implementation
  and does not reference TLS symbols.

## Stage boundary

No source implementation or public `wss.listen()` API is added in this stage.
The next implementation stage should begin with the peer transport abstraction
and a focused transport-level test harness. Only after that abstraction is
integrated into the reactor, Upgrade parser, frame reader, and outbound queue
should the public `wss.listen()` native be registered.
