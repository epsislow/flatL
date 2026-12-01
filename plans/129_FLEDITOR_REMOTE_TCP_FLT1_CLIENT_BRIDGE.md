# FLEditor Remote TCP FLT1 Client Bridge

## Goal

Connect `FlatRuntimeVirtualTcp` external peers to authenticated FLT1 channel
messages without changing the FlatL socket API or coupling the local virtual
network to Remote Tunnel.

## Implemented in archive 521

- Add `FlatTunnelRuntimeTcpClient`, a client-side bridge between the runtime's
  `FlatRuntimeVirtualTcpRemoteOps` contract and FLT1 `TCP_OPEN`, `TCP_OPENED`,
  `TCP_DATA`, `TCP_SHUTDOWN_WRITE`, `TCP_CLOSE`, `WINDOW_UPDATE` and `ERROR`
  messages.
- Preserve the runtime socket ID as the FLT1 channel ID after validating that
  it fits the protocol's 32-bit channel field.
- Keep per-channel and session send credit. Outbound data is not accepted by
  the bridge until both credits cover the complete write; successful sends
  consume both credits.
- Advertise a configurable session receive window after AUTH and a per-channel
  receive window after TCP_OPENED.
- Copy inbound DATA into a bounded FIFO. Only one receive event per channel is
  published at a time; the next queued frame is attempted after the FlatL
  `receive` event is consumed. This preserves order and bounds memory.
- Return per-channel WINDOW_UPDATE credit after each consumed receive event.
- Preserve TCP half-close: `TCP_SHUTDOWN_WRITE` becomes a FlatL EOF receive
  event; `TCP_CLOSE` waits until queued stream bytes/EOF have been delivered,
  then publishes the socket close event.
- Keep `resume()` as the specific retry callback for a previously
  backpressured event, and add a separate `event_consumed()` callback for
  regular flow-control accounting.

## Test coverage

`flvm#171` verifies route selection, TCP_OPEN channel mapping, OPENED, session
and per-channel credit, outbound DATA, inbound ordered DATA, receive-credit
replenishment, half-close and final close. `flvm#170` remains a regression test
for the external runtime adapter's existing asynchronous and backpressure
contract.

## Explicit remaining work

Archive 521 provides and tests the reusable runtime/FLT1 bridge core. It does
not yet wire this bridge into the FLEditor browser client's `on_message`
callback or attach it to the one-shot WASM execution runtime. It also does not
yet transfer the persisted FLEditor routing rules into the C runtime. Those
are required before browser-to-relay-to-destination TCP traffic is considered
end-to-end complete.

The next stage must:

1. Bind the bridge to the active one-shot runtime when its virtual TCP adapter
   is attached, and detach it before runtime destruction.
2. Feed authenticated browser-client FLT1 messages into the bridge and send
   bridge messages through `flat_tunnel_ws_browser_client_send()`.
3. Transfer the exact Host/Port rules, default transport and fallback policy
   from FLEditor settings to the runtime route callback.
4. Treat bounded inbound bridge exhaustion as a terminal/paused transport
   condition; never silently drop a TCP frame.
5. Run browser/WASM E2E against a real relay and a TCP echo destination.

## Build integration

The new source is included in native `HTTP_SRC` and `Makefile.wasm` source
lists. The native harness is `make test-tunnel-runtime-tcp-client` and is
registered as `flvm#171` in `bin/run_tests`.

## Completion in archive 522

Archive 522 completes the browser integration boundary described above: the
per-run bridge is attached/detached through WASM runtime hooks, authenticated
messages are dispatched into it, outbound frames use the persistent browser
client, and the persisted TCP routing policy is copied into native route state
before each run. Transport loss fails active peers, and a later authenticated
session can restart an idle bridge without carrying channel IDs across sessions.

The remaining browser-to-live-relay E2E is still an environment validation item;
UDP routing remains out of scope for this TCP stage. See
`130_FLEDITOR_REMOTE_TCP_WASM_BRIDGE_INTEGRATION.md`.
