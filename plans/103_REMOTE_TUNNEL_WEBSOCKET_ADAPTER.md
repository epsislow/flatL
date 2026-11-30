# 103 — Remote Tunnel WebSocket/FLT1 client adapter

## Goal

Create a transport-independent client session boundary that binds complete
WebSocket binary messages to the FLT1 frame and operation-payload codecs. Keep
WebSocket implementation details outside the protocol state machine so the
same adapter can later be hosted by FLEditor's browser WebSocket API or the
native WebSocket transport.

## Scope delivered in archive 488

- [x] Add `FlatTunnelWsAdapter` create/start/receive/send/ping/close APIs.
- [x] Require complete binary WebSocket messages containing exactly one FLT1
      frame; reject text, continuation, malformed, truncated and oversized input.
- [x] Implement client handshake as HELLO → HELLO_ACK → AUTH → AUTH_OK.
- [x] Add frame type 7 `HELLO_ACK` with an exact two-byte selected-version
      payload; reject any selected version other than v1.
- [x] Hold credentials only in a bounded temporary adapter buffer while
      awaiting HELLO_ACK, then securely clear after AUTH send or any terminal
      outcome.
- [x] Handle AUTH_ERROR and session ERROR diagnostics without retaining
      decoded frame memory.
- [x] Automatically answer FLT1 PING with PONG.
- [x] Permit one outstanding FLT1 PING and require matching PONG nonce.
- [x] Forward authenticated operation messages through a borrowed callback.
- [x] Propagate send failure, protocol failure, auth rejection and transport
      close exactly once.
- [x] Add `flvm#152` and document API, state machine, credential lifetime,
      transport contract and remaining integration boundary.

## Explicitly not delivered

- [ ] Browser/native WebSocket binding.
- [ ] Relay-side WebSocket server/session adapter.
- [ ] TCP/UDP forwarding, flow-credit accounting or destination policy.
- [ ] Reconnect/heartbeat timers.
- [ ] FLEditor Connect/Disconnect controls.
- [ ] Relay executable, config schema and CLI.

## Validation

- `flvm#152` focused state/codec/transport-callback tests.
- Existing `flvm#141`, `#142`, `#151` tunnel regression tests.
- Strict C11 compile with warnings as errors, sanitizers, native build and docs.

## Next

Bind this adapter to one real WebSocket transport at a time, beginning with a
small native loopback integration test. Then implement the relay-side handshake
and only after both peers interoperate add TCP/UDP forwarding and FLEditor UI.
