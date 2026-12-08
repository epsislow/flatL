# Stage 724 — Explicit TLS Handshake in the Connection Handler

## Decision

TLS handshake is initiated explicitly by FlatL application code inside the
`connection` event handler spawned by `task.spawnFor`. `FlatRuntimeTcp` must
not perform the handshake before publishing `connection` or `open`.

This preserves the existing event/task model and makes the `tls.handshake`
operation visible and intentional to the application.

## Event and task lifecycle

1. The TLS listener is created with an immutable, listener-owned server
   `FlatTlsContext` (stage 723).
2. TCP accepts a peer and publishes the ordinary `connection` event. The
   event payload retains the existing socket/source identifiers.
3. The existing `task.spawnFor(source, 'socket', 'connection', #handler)`
   mechanism starts the handler. No TLS handshake is implicit in this step.
4. The handler calls `tls.handshake(connection)` explicitly.
5. The handshake operation is cooperative. It may make progress immediately
   or suspend while waiting for socket readability/writability. It must never
   block the runtime I/O callback or create a second event loop.
6. `OK` means the TLS handshake completed and application TLS I/O may proceed.
   `FAIL` means the operation failed; the handler's ordinary FlatL failure
   semantics apply and the peer's TLS/socket resources are cleaned up.
7. A TLS peer must not deliver application plaintext before handshake success.

## Important distinction: block result vs TLS result

The `OK`/`FAIL` returned by a `task.spawnFor` handler is the normal block/task
completion result. It is not the TLS handshake result.

The `tls.handshake(connection)` native operation has its own completion
contract: it returns/continues with success only when the handshake is complete,
and fails through the normal native/task error path on a fatal TLS error. A
nonblocking `WANT_IO` condition is an internal suspension/progress state, not
an application-visible successful handshake and not a handler `FAIL`.

Do not invent a special `task.spawnFor` return convention for TLS. Do not
reinterpret handler `OK` as TLS success or handler `FAIL` as a TLS protocol
failure.

## `connection` and `open`

- `connection` is the accepted TCP peer notification and is published before
  the application chooses whether to call `tls.handshake`.
- `open` remains the transport's ordinary TCP-open notification. It must not
  be redefined as “TLS handshake complete” in this stage.
- TLS application readiness is established by successful completion of the
  explicit `tls.handshake` call.
- The TLS implementation must gate plaintext reads/writes on that readiness.

## Resource ownership and failure paths

- The listener owns its cloned server context independently of the caller.
- Each peer's TLS stream/connection is created lazily when the handler first
  calls `tls.handshake` (or by an equivalent explicit TLS binding step).
- A peer that is never upgraded to TLS remains an ordinary TCP peer; this
  makes the listener policy's role explicit and must be resolved before the
  final public API is frozen (TLS-only listener vs opt-in TLS upgrade).
- Handshake failure closes/destroys only the TLS state and associated peer
  according to the final TLS socket ownership contract; it must not affect
  unrelated peers or the listener.
- Handler cancellation, handler `FAIL`, peer close, listener stop, and runtime
  shutdown must all release per-peer TLS resources exactly once.

## Unresolved API decision before implementation

The current C foundation exposes `flat_tls_handshake(FlatTlsConnection *)`
and `flat_tls_stream_pump(FlatTlsStream *)`; it does not yet expose a FlatL
native `tls.handshake(connection)` function. Stage 724 therefore records the
semantic contract, not a claim that the FlatL native is already implemented.

Before implementing the native, decide whether `tls.listen` creates a
TLS-required listener (raw peers cannot proceed to application I/O without
handshake) or whether the handler may selectively upgrade a raw TCP peer.
The safer default for a function named `tls.listen` is TLS-required, while
`tls.wrap`/`tls.upgrade` would be a separate explicit opt-in API if needed.

## Acceptance criteria for implementation stage 725+

- A real FlatL `tls.handshake(connection)` native is available.
- It cooperatively waits for network readiness; no blocking handshake and no
  second event loop.
- It uses the TLS policy owned by the listener and binds TLS state to exactly
  one peer.
- Handshake success enables plaintext I/O; handshake failure cannot publish
  application plaintext.
- `task.spawnFor` handler `OK`/`FAIL` semantics remain unchanged.
- Tests cover delayed/fragmented handshake, success, invalid certificate or
  protocol failure, handler cancellation/FAIL, peer close during handshake,
  listener stop, runtime shutdown, and concurrent peers.
- Tests use the existing `bin/run_tests` harness; do not run the full suite by
  default.
