# 128 — FLEditor Remote TCP runtime peers

## Goal

Give the existing runtime-owned virtual TCP adapter a transport-neutral external
peer contract. A runtime can decide, per destination, to keep a connection on
the local in-memory Virtual Network or create an asynchronous external peer that
will later be backed by an FLT1 channel. FlatL continues to use the same
`sockets.tcpConnect`, `tcpSend`, `tcpShutdownWrite`, `tcpClose` and socket-event
surface for either transport.

## Delivered in archive 520

- Add optional per-runtime `FlatRuntimeVirtualTcpRemoteOps` with explicit route,
  asynchronous open, send, write-half-close, close and receive-resume callbacks.
- `route()` returns local, remote or reject; the local Virtual Network path is
  unchanged when no remote ops are installed or the route callback selects it.
- Allocate runtime-scoped socket IDs in a reserved numeric range below 2^53 (FlatL numbers remain exact) for external peers, separate from
  the in-memory VirtualNet peer ID range.
- Represent remote connection establishment as asynchronous: `tcpConnect`
  returns the socket/source IDs while the peer is connecting; the `open` socket
  event is published only after `flat_runtime_virtual_tcp_remote_open()`.
- Add explicit APIs to deliver remote receive data/EOF and connection failures
  into the existing FlatL socket event broker.
- Preserve the event broker's WAIT backpressure contract: remote receive returns
  `-2` without consuming the caller's frame; after a receive event is consumed,
  the remote `resume` callback asks the transport owner to retry the same frame.
- Route outbound send, shutdown-write and close through the external callbacks,
  retaining the existing 0/1/-1 send result contract.
- Add `flvm#170` with a deterministic fake external transport, including route
  selection, delayed open, binary data with embedded NUL, outbound backpressure,
  inbound event-queue saturation/retry, EOF, half-close and cleanup.

## Validation

- `bin/run_tests 'flvm[170]' -v -e`
- Regression: `flvm[147-148]` (local virtual TCP behavior must remain unchanged).
- `make -j2 all`
- FLEditor networking smoke and docs generation.

## Boundary / next

Archive 520 establishes the runtime external-peer abstraction and its lossless
backpressure handoff, but it does not yet bind these callbacks to the persistent
browser FLT1 client or parse/apply the persisted FLEditor routing rules inside
`flat_runtime_run_scheduled()`. The next stage wires the external callbacks to
`TCP_OPEN`, `TCP_OPENED`, `TCP_DATA`, `TCP_SHUTDOWN_WRITE`, `TCP_CLOSE` and
`WINDOW_UPDATE`, then configures the runtime from the persisted policy. UDP
remains a separate follow-up; local TCP/UDP simulator ownership remains
independent from the remote client lifecycle.
