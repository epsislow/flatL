# Plan 135 — Remote Tunnel UDP channel multiplexing and isolation

## Goal

Prove that multiple `FlatRuntimeVirtualUdp` sockets can share one authenticated FLEditor FLT1 session while retaining independent channel state, receive delivery, queue accounting and close semantics.

## Lifecycle hardening

The UDP client keeps a shared inbound retry queue because the FlatL runtime event queue may be full. Removing a UDP channel must therefore remove only the queued inbound datagrams associated with that channel's virtual socket. Otherwise a closed socket can leave stale datagrams in the global retry queue, consume the shared pending budget, and delay unrelated sockets.

`channel_remove()` now purges inbound retry entries for the removed socket and decrements the shared pending datagram/byte counters. Other channels and their pending traffic remain untouched.

## Native regression coverage

Added `flvm#173` and `make test-tunnel-runtime-udp-multiplex`. The test verifies:

- two virtual UDP sockets receive distinct FLT1 channel IDs;
- outbound datagrams are sent on their respective channels and preserve socket identity;
- a configured `max_channels=2` rejects a third channel without disturbing the first two;
- inbound replies are published only to the matching socket's receive subscription;
- a saturated receive queue can retain an additional inbound datagram, then closing that socket purges its pending datagram and releases the shared queue budget;
- late datagrams for the closed channel are ignored;
- the surviving socket continues receiving traffic;
- a freed channel slot can be reused by a third socket;
- all active channels close cleanly.

## WASM end-to-end coverage

Added `remote_udp_multiplex_tunnel.fl`, which opens two UDP sockets, sends both requests before waiting for either reply, and verifies that the responses are delivered to the correct per-socket state. The existing UDP E2E runner accepts `FLAT_TUNNEL_WASM_UDP_MULTIPLEX=1` to execute this program through the same production WASM module, FLEditor bridge, FLT1 relay and real UDP echo server. The corresponding `remote_tunnel_wasm#3` case is categorized as `integ_nat`.

## Validation

Host-side validation:

- `flvm#172` — PASS;
- `flvm#173` — PASS;
- `node --check test/fleditor/remote_tunnel_wasm/udp_e2e_runner.mjs` — PASS;
- `bin/flatl compile` for `remote_udp_multiplex_tunnel.fl` — PASS;
- `node test/fleditor/examples_smoke.mjs` — PASS.

The full WASM E2E requires `make fleditor-wasm` and must be run in the Termux environment with the generated `docs/fleditor_site/wasm/flatl.wasm` present.
