# TLS Runtime Plaintext Backpressure Resume

## Scope

Stage 741 fixes the receive-side resume path for TLS peers when the runtime event
broker applies WAIT backpressure.

## Behavior

- A TLS record pump may have more decrypted plaintext buffered than the broker
  can accept in one publication window.
- The first blocked fragment is retained in `TcpPeer.pending_receive`, and socket
  READ readiness is paused as before.
- Once the scheduler reports event consumption, the retained fragment is
  published first.
- For TLS peers, the runtime then pumps the TLS stream again and publishes
  further already-decrypted plaintext, in bounded passes, until the stream is
  drained or the broker applies backpressure again.
- If another fragment is blocked, the normal `pending_receive`/`read_paused`
  mechanism is re-established. No new socket read is enabled prematurely.
- Raw TCP resume behavior is unchanged.

## Locking and work bounds

The resume operation uses the existing TCP registry mutex and the same
nonblocking TLS stream operations as the I/O callback. It performs at most eight
pump/publication passes per scheduler-consumption notification; this bounds
work in the callback path. Further buffered plaintext is resumed by subsequent
consumption notifications.

## Remaining work

This stage does not implement TLS `close_notify`, peer-initiated orderly TLS
shutdown, client-side `tls.connect()`, or WSS. It also does not change the
existing bounded ciphertext input behavior; a later stage must retain and retry
socket bytes if `flat_tls_stream_feed()` reports input backpressure rather than
failing the peer.
