# Receive backpressure

When a WAIT-policy receive subscriber cannot accept a TLS plaintext fragment,
the runtime retains that fragment and pauses socket reads. After the scheduler
reports consumption, the runtime publishes the retained fragment and resumes
the TLS record pump so additional plaintext already buffered inside the TLS
stream is not stranded. Processing is bounded per resume notification; further
buffered data is continued by subsequent event-consumption notifications.

# TLS

## Current implementation status

The TLS work is currently an internal native C foundation, not yet a public
FlatL native module. HTTPS in `http` remains independent and unchanged.

### TLS engine

`flat_tls.h` / `src/tls/flat_tls.c` provide OpenSSL contexts and a TLS
connection backed by Memory BIOs. The engine does not create sockets, threads,
or perform blocking network I/O. It exposes handshake, ciphertext feed/drain,
plaintext read/write, state, negotiated version, cipher, and error accessors.

### Bounded stream adapter

`flat_tls_stream.h` / `src/tls/flat_tls_stream.c` add a bounded adapter suitable
for integration with the existing TCP event loop:

- TCP receive chunks can be fed as arbitrary fragments; TLS record boundaries
  are handled by OpenSSL.
- `flat_tls_stream_pump()` advances handshake/decryption without waiting for
  network I/O.
- `flat_tls_stream_write()` encrypts plaintext and reports bounded-output
  backpressure with `FLAT_TLS_WANT_IO`.
- `flat_tls_stream_drain()` exposes ciphertext for the existing TCP send queue.
- `flat_tls_stream_read()` exposes decrypted application bytes.

The adapter bounds both queued plaintext and ciphertext, including encrypted
input waiting in the TLS engine. `flat_tls_stream_feed()` returns `1` when its
bounded encrypted-input budget is full; the caller must retain that TCP chunk
and retry after pumping. The adapter owns no TCP socket; `FlatRuntimeTcp`
attaches one server stream to each accepted TLS-policy peer and drives it from
the existing I/O service.

## Design constraints

- TLS is layered over the existing TCP transport; it must not create a second
  socket abstraction.
- Handshake and record processing are cooperative and nonblocking.
- TCP event callbacks remain responsible for bounded queues, backpressure,
  event publication, and socket lifetime.
- TLS application `receive` events contain decrypted plaintext only. Ciphertext
  remains inside the TLS stream and the ordinary TCP output queue.
- `tcp.send` on a TLS accepted peer queues plaintext and encrypts it through the
  attached stream before bytes enter the socket output queue.
- TLS application queues are bounded and share the runtime-wide queued-byte
  accounting; backpressure returns `1` without discarding accepted plaintext.
- Server-side accepted connections must be configured for TLS before raw
  application bytes can be published; the runtime integration must therefore
  attach TLS policy at listener creation, not race after the connection event.
- TLS contexts must outlive all connections created from them.

## Tests

- `make test-tls-foundation TEST_BIN=/tmp/flatl_tls_foundation`
- `make test-tls-stream TEST_BIN=/tmp/flatl_tls_stream`
- `make test-tls-shutdown TEST_BIN=/tmp/flatl_tls_shutdown`

The stream test exchanges the handshake in tiny fragments and verifies a
plaintext round trip through encrypted TCP-style byte chunks.

## Runtime server transport integration (stage 740)

The TLS-policy listener path now creates a server `FlatTlsStream` before
registering an accepted peer with the existing I/O service. The same
`tcp_io_callback` handles both handshake and application records:

- During handshake, socket bytes are fed as ciphertext and generated
  ciphertext is written through the peer's existing bounded TCP output queue.
- `connection` and `open` are published only after the handshake reaches OPEN
  and the final handshake flight has been flushed.
- After publication, socket ciphertext is fed/pumped and only drained plaintext
  is sent to the existing `receive` event broker.
- `tcp.send` queues plaintext for TLS peers, encrypts it nonblocking, and puts
  resulting ciphertext in the ordinary TCP output queue. Raw TCP send behavior
  is unchanged.
- Receive-event backpressure retains the exact plaintext fragment and pauses
  socket reads until the event broker reports consumption.
- TLS plaintext and ciphertext queues are bounded and included in runtime
  queued-byte accounting.

`tcp.shutdown_write()` on a TLS peer drains queued application plaintext and
ciphertext, emits TLS `close_notify`, flushes that record through the ordinary
TCP output queue, and only then performs the TCP write-half shutdown. Incoming
TLS `close_notify` is consumed by the TLS engine; the application receives EOF
only after the close-notify exchange is complete and buffered plaintext has
been published. TCP EOF without an authenticated TLS `close_notify` is treated
as a TLS truncation/error, not as a clean application EOF. `tcp.close()` remains
an immediate abort/teardown operation; callers that need an orderly half-close
must use `tcp.shutdown_write()` first.

## Not implemented yet

The public `tls.connect()` client API and TLS client connect/handshake path,
WSS, and platform-specific OpenSSL packaging remain future work. HTTPS in `http` remains
independent and unchanged. TLS is still an internal C/runtime transport path,
not yet a complete public FlatL `tls` native module.


### Accepted-peer policy ownership (stage 725)

The runtime now snapshots an independent clone of a listener transport policy
for each accepted peer. Stopping the listener can release its own context
without invalidating policy associated with already accepted peers. Internal C
callers can request another owned clone with
`flat_runtime_tcp_peer_policy_clone()` and must release it using the returned
release callback. A return value of `1` means the peer has no transport policy;
`0` means a clone was returned; `-1` means invalid peer or clone failure.

This is ownership groundwork only. It does not yet create a `FlatTlsStream`
for the peer, implement a FlatL `tls.handshake()` native, suspend/resume a
handler task, or encrypt/decrypt the runtime TCP data path. The explicit
connection-handler handshake contract from stage 724 remains the target.

### Cooperative handshake readiness (internal C API)

The runtime-owned peer adapter exposes
`flat_runtime_tls_peer_handshake_events()`. After each handshake step it
returns `FLAT_IO_EVENT_WRITE` while the stream has outgoing ciphertext queued,
then `FLAT_IO_EVENT_READ` once that ciphertext has been drained and the peer
response is needed. It returns `0` when the handshake reaches OPEN and `-1` for
an invalid or failed stream. The caller must invoke `tcp_wait_io` only after
this function returns, outside the TCP peer attachment callback/registry lock.

This is scheduler-integration groundwork, not a public FlatL native yet. The
runtime still does not feed accepted-peer TCP receive bytes into TLS or route
TLS ciphertext into the TCP output queue automatically.

### Application-record adapter validation (stage 739)

The bounded stream adapter now exposes
`flat_tls_stream_pending_plaintext()` so the runtime can inspect the amount of
already-decrypted application data waiting to be drained without attempting a
read. This complements `flat_tls_stream_pending_ciphertext()` and supports
explicit backpressure decisions in the event-loop integration.

`make test-tls-application-records TEST_BIN=/tmp/flatl_tls_app` exercises a
completed client/server handshake followed by bidirectional application data:
plaintext is encrypted into TLS records, transferred in fragmented TCP-like
chunks, decrypted by the opposite stream, and drained from its bounded
plaintext queue. The test also checks that the pending-plaintext count tracks
queue occupancy and returns to zero after consumption.

This validates the TLS record layer and bounded adapter only. `FlatRuntimeTcp`
still needs to route `tcp.send` through `flat_tls_stream_write()` and route
socket ciphertext through `flat_tls_stream_feed()` / `flat_tls_stream_pump()` /
`flat_tls_stream_read()` before application events can be published. Runtime
backpressure, EOF, and TLS close-notify are not claimed as implemented here.

## Runtime encrypted-input backpressure (stage 742)

`FlatRuntimeTcp` now retains a complete socket ciphertext chunk when
`flat_tls_stream_feed()` reports bounded-input backpressure. The retained
fragment is peer-owned, limited to one `TCP_READ_CHUNK`, and retried only after
the TLS stream has been pumped. The runtime does not read another socket chunk
while that fragment remains pending, so the rejected bytes are neither lost
nor duplicated.

The same retry rule applies during the automatic server handshake and during
application-record processing. After scheduler consumption frees plaintext
capacity, the runtime resumes the TLS pump, retries retained ciphertext, and
re-enables READ readiness only after the entire fragment has been accepted.
The retained input is released with the peer during normal close/cancellation.

This stage addresses the `flat_tls_stream_feed()` backpressure boundary. It
does not implement TLS `close_notify`, graceful half-close, or the outbound
TLS client connect path. A full real-socket `FlatRuntimeTcp` backpressure stress
test remains a follow-up validation item.


## TLS graceful shutdown and EOF (stage 743)

The TLS engine and bounded stream adapter now expose nonblocking graceful
shutdown and transport EOF operations. `flat_tls_stream_shutdown()` starts the
TLS `close_notify` exchange and makes the generated alert available through
`flat_tls_stream_drain()`. The stream pump advances the reciprocal shutdown
after receiving the peer alert. `flat_tls_stream_feed_eof()` marks the Memory
BIO input as exhausted; EOF without a peer `close_notify` is rejected as a TLS
error (truncated stream).

For TLS peers, `flat_runtime_tcp_shutdown_write()` now drains queued plaintext,
flushes its encrypted records, emits and flushes `close_notify`, and only then
performs the underlying TCP write-half shutdown. A clean TLS EOF is published
only after close-notify processing and pending plaintext publication. The
existing `flat_runtime_tcp_close()` remains immediate teardown and does not
wait for a graceful exchange.

`make test-tls-shutdown TEST_BIN=/tmp/flatl_tls_shutdown` validates a full
bidirectional close-notify exchange and rejects abrupt transport EOF without
close-notify. This test exercises the TLS stream adapter; runtime socket-level
shutdown ordering remains subject to a dedicated FlatRuntimeTcp integration
test.
