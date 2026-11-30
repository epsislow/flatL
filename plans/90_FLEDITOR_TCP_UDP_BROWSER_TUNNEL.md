# FLEditor WASM Virtual Sockets and Optional Tunnel

## Architecture correction — supersedes the standalone-gateway-first proposal

FLEditor is a static browser application. A user running FLEditor WASM must be
able to experiment with TCP/UDP-style sockets using only a browser. Requiring
a native standalone gateway as the normal execution path defeats this goal and
is not the intended product architecture.

The primary deliverable is a **WASM Virtual Socket Backend** integrated into
the FlatRuntime socket API. It simulates local network endpoints and packet
exchange inside the browser. The existing FlatL source code and socket event
contract should remain the same between native and WASM builds.

A remote WebSocket tunnel is an optional extension of the same virtual socket
backend. It is not required for local simulation, and users do not install or
run a separate gateway. A remote relay/adapter may be hosted by a provider or
operated by an advanced user, but that deployment is an infrastructure choice,
not a prerequisite for FLEditor.

## Target architecture

```text
FlatL program (same source on native and WASM)
        |
FlatTaskNativeBridge / existing sockets API
        |
FlatRuntime TCP + UDP facades and event broker
        |
Socket backend selector
        +-- Native backend: existing POSIX / Winsock implementation
        +-- WASM virtual backend
                +-- Local virtual network (default)
                +-- Optional WebSocket tunnel adapter
                         +-- remote relay/peer (optional infrastructure)
```

The virtual backend must not create real OS sockets in the browser. The local
network is an in-memory logical network. It routes datagrams between virtual
endpoints and models TCP connection/stream lifecycle as those features are
implemented. A shared virtual-network object allows multiple FlatRuntime
instances in one WASM module to communicate. Cross-tab, cross-browser and
external-network communication require an optional bridge such as WebSocket;
they are not implied by the in-memory simulator.

## Product modes

### Local simulator (default)

- Works offline and requires only the browser.
- Creates logical addresses, ports, listeners, peers and UDP endpoints.
- Routes packets between endpoints in the same virtual network.
- Uses bounded queues, deterministic backpressure and explicit errors.
- Publishes through the existing FlatRuntime socket event broker.
- Does not use a gateway, server process, OS socket or external service.

### Optional remote tunnel

- Reuses the same FlatL API, logical handles and runtime event semantics.
- Carries virtual socket operations over one internal browser WebSocket session.
- The WebSocket is private runtime infrastructure, not an application
  `wsConnect()` socket and not a FlatL-visible source ID.
- A remote relay/peer maps virtual endpoint operations to another runtime or,
  where permitted, to real native TCP/UDP sockets.
- Relay hosting is optional. It may be provided as a hosted service or run by
  an advanced user; neither mode is needed for local simulator use.
- UDP datagrams remain individually framed, but UDP tunneled over WebSocket
  inherits TCP ordering/reliability and head-of-line blocking.

## Public API and compatibility

Keep existing `sockets.tcp*` and `sockets.udp*` operations and event payloads.
The same FlatL source should compile and run natively and in FLEditor WASM.
Backend selection is a runtime/build capability decision, not a new language
syntax. Unsupported or disabled remote operations must fail clearly; they
must never pretend a real external socket was opened.

The native POSIX/Winsock backend remains unchanged by the simulator work.
Existing native runtime handle registries and event source IDs remain owned by
FlatRuntime. Virtual endpoint IDs are private backend identifiers and must not
leak into FlatL as OS descriptors.

## Implementation phases

### Phase 0 — socket contract audit (complete, archive 470)

- Map native registries, bridge callbacks, event payloads and lifecycle.
- Confirm WASM currently has no raw TCP/UDP implementation.
- Preserve source API and event semantics.

### Phase 1 — virtual network core (in progress)

- [x] Add a portable in-memory UDP endpoint/packet-routing primitive.
- [x] Bound endpoint count, datagram count and queued bytes.
- [x] Preserve zero-length datagrams, datagram boundaries and FIFO order.
- [x] Add wildcard bind, ephemeral ports, no-route and truncation behavior.
- [x] Add a FlatRuntime virtual UDP adapter with runtime-owned source IDs and the established receive-event payload.
- [x] Add explicit shared-network attachment for independent FlatRuntime instances.
- [x] Select the virtual adapter in `FlatTaskNativeBridge` callbacks when attached; preserve the native OS backend when no virtual adapter is attached.
- [x] Automatically resume virtual UDP delivery from `flat_runtime_event_next()` after a receive event is consumed.
- [x] Add a two-runtime shared-network C integration test, including empty datagrams and automatic backpressure recovery (`flvm#144`).
- [x] Attach a module-lifetime default virtual network to FLEditor's one-shot WASM runtime; each run closes its own endpoints.
- [ ] Reconcile the Emscripten-specific `Makefile.wasm` source graph and run the FLEditor WASM E2E test.

### Phase 2 — virtual TCP

- [ ] Implement virtual listener, pending accept queue and peer pairs.
- [ ] Implement ordered byte-stream queues, partial send/backpressure and EOF.
- [ ] Implement independent half-close and deterministic close/error events.
- [ ] Add multi-runtime connect/listen/echo and lifecycle stress tests.

### Phase 3 — WASM backend integration

- [x] Enable UDP task-bridge callbacks in the runtime source; they select the attached virtual adapter under WASM and preserve native UDP fallback outside WASM.
- [x] Preserve the established UDP receive event payload and automatic event-consumed backpressure recovery.
- [x] Attach a default local virtual network to FLEditor's one-shot WASM runtime.
- [ ] Add the new virtual UDP sources to the Emscripten-specific `Makefile.wasm` and verify the link.
- [ ] Implement the virtual TCP backend and enable TCP task-bridge callbacks in WASM.
- [ ] Verify identical FlatL examples on native and FLEditor WASM.

### Phase 4 — optional remote tunnel

- [ ] Define remote peer/relay roles and endpoint addressing.
- [ ] Reuse or revise the `FLT1` framing primitive for virtual packet/stream
      messages; local simulation must not depend on the relay handshake.
- [ ] Add WebSocket transport with bounded outbound buffering and reconnect
      semantics that close stale logical channels rather than resurrecting them.
- [ ] Test two browser/WASM runtimes through a relay and browser-to-native peer.
- [ ] Document optional relay deployment without requiring users to install it.

### Phase 5 — FLEditor Settings and examples

- [ ] Add Networking settings: simulator enable, TCP enable, UDP enable,
      local/shared virtual network, optional tunnel enable and endpoint URL.
- [ ] Add packet/queue limits and connection timeout controls.
- [ ] Show local simulator/tunnel status and capability diagnostics.
- [ ] Add FLEditor examples for UDP request/reply, TCP echo and two-runtime
      virtual networking.

### Phase 6 — hardening

- [ ] Validate endpoint/channel ownership, stale callbacks and runtime teardown.
- [ ] Stress bounded queues, zero-length UDP, maximum datagrams and stream
      backpressure.
- [ ] Add security policy and authentication for optional remote relays.
- [ ] Run native, Termux, Windows/Winsock and browser/WASM test matrices.

## Design constraints

- No standalone gateway is required for local FLEditor use.
- No browser code may call arbitrary TCP/UDP OS APIs; they are unavailable.
- A local virtual network is an explicit simulator, not a claim of external
  network reachability.
- Multiple runtime instances share the network only when attached to the same
  virtual-network object. Browser tabs do not implicitly share memory.
- The runtime event broker remains the sole path for FlatL socket events.
- TCP is a byte stream; UDP is a sequence of bounded datagrams.
- All queues and resource counts are bounded and observable through errors.
- No Python test cases or Python test runners; use C/C++ or Node.js and the
  existing `bin/run_tests` framework.

## Current boundary

Archive 474 adds the standalone virtual UDP routing primitive. Archive 475
adds the runtime adapter. Archive 476 attaches that adapter to FlatRuntime,
selects it from the UDP task-bridge callbacks when attached, wires
event-consumed backpressure recovery, and automatically attaches a
module-lifetime virtual network in FLEditor's one-shot WASM runner. The native
OS UDP implementation remains unchanged. The supplied archive does not contain
`Makefile.wasm`, and this environment has no `emcc`, so actual WASM link/E2E
validation remains open. The `src/tunnel/` FLT1 framing/session
primitives from archives 472–473 remain optional remote-relay groundwork.
