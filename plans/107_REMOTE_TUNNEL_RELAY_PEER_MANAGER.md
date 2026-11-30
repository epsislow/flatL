# 107 — Native Remote Tunnel Relay Peer Manager

## Goal

Provide the native in-process listener and peer lifecycle required before a
standalone FLT1 relay service can be built. Keep this component optional and
independent from the browser-local virtual network simulator.

## Scope delivered in archive 492

- Own one native WebSocket listener and expose the bound port.
- Bound active peers, pending HTTP upgrades, frame/message size and listen backlog.
- Accept connections incrementally and advance HTTP Upgrade without blocking
  other peers when a client sends only a partial request.
- Assign monotonic nonzero peer IDs and maintain one gateway/session/frame
  reader per upgraded peer.
- Route per-peer AUTH verification, authenticated messages, errors and close
  notifications to host callbacks.
- Preserve partial RFC 6455 headers, masks, payloads and fragmented messages
  across TCP reads and relay poll calls.
- Process a bounded maximum of eight completed WebSocket events per peer per
  poll call.
- Expose send, close-peer, stats, stop and destroy operations.
- Test two concurrent loopback clients, an incomplete upgrade, a WebSocket
  frame split over multiple TCP writes, peer admission limits and cleanup.

## Constraints and known limitations

- One serialized host event loop; callbacks must not re-enter or destroy the
  relay. The host owns callback context.
- `on_peer_open` indicates completed WebSocket Upgrade, not successful FLT1
  authentication. Only operation messages after AUTH are dispatched.
- Native gateway sends are synchronous. There are no per-peer or aggregate
  outbound queues or write-readiness scheduler yet; slow peers can block a
  host callback. Do not treat this component as production-ready service.
- No destination allowlist/policy, TCP/UDP forwarding, flow-credit accounting,
  relay executable, CLI/configuration, heartbeat scheduler or FLEditor UI.
- `poll(timeout)` blocks on listener readiness only when there are no active or
  pending peers. With existing peers it is nonblocking and the host must drive
  it repeatedly.

## Acceptance criteria

- [x] Strict C11 compile with warnings as errors.
- [x] Active and pending capacities are enforced independently.
- [x] Incomplete HTTP Upgrade does not block another peer's upgrade or traffic.
- [x] Split TCP writes are correctly reassembled into one WebSocket message.
- [x] Two authenticated peers have distinct stable IDs and isolated sessions.
- [x] Over-capacity peer is rejected and stop releases active and pending slots.
- [x] `flvm#156` passes repeatedly and under ASan/UBSan/leak detection.
- [x] Native build, docs, FLEditor smoke and WASM source graph checks pass.
- [ ] Add bounded per-peer/aggregate outbound queues and readiness-driven writes.
- [ ] Add destination authorization and TCP forwarding.
- [ ] Add UDP forwarding and WINDOW_UPDATE credit accounting.
- [ ] Add standalone relay executable, config/CLI/health and FLEditor controls.

## Next

Implement outbound frame queues and write readiness first. The gateway callback
must enqueue complete WebSocket frames without blocking; queue limits must be
per-peer and aggregate, with deterministic handling of queue saturation and
peer teardown. Only then add destination policy and forwarding.
