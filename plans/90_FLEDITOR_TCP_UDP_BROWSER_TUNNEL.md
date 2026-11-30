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
- [x] Reconcile the Emscripten-specific `Makefile.wasm` source graph; user confirmed the full Termux rebuild including WASM succeeds.
- [x] User confirmed all 145 then-registered `flvm` tests pass after archive 479.

### Phase 2 — virtual TCP

- [x] Implement virtual listener, bounded pending-accept queue and paired peers in `FlatVirtualNet` (archive 480).
- [x] Implement ordered byte-stream queues, partial reads, all-or-nothing send backpressure and EOF (archive 480).
- [x] Implement independent write-half shutdown, abortive close and readiness callbacks (archive 480).
- [x] Add transport-core tests for connect/listen/accept, ring wraparound, backlog, backpressure, half-close and teardown (`flvm#146`).
- [ ] Add the FlatRuntime virtual TCP adapter and runtime-owned socket source IDs.
- [ ] Route the existing TCP `FlatTaskNativeBridge` callbacks through the virtual adapter in WASM.
- [ ] Add multi-runtime FlatL connect/listen/echo and lifecycle stress tests.

### Phase 3 — WASM backend integration

- [x] Enable UDP task-bridge callbacks in the runtime source; they select the attached virtual adapter under WASM and preserve native UDP fallback outside WASM.
- [x] Preserve the established UDP receive event payload and automatic event-consumed backpressure recovery.
- [x] Attach a default local virtual network to FLEditor's one-shot WASM runtime.
- [x] Add the virtual UDP sources to the Emscripten-specific `Makefile.wasm`; user confirmed the full Termux rebuild including WASM succeeds.
- [ ] Integrate the virtual TCP core into FlatRuntime and enable TCP task-bridge callbacks in WASM.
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

Archives 474–479 implement the virtual UDP path from the in-memory transport
core through FlatRuntime, `FlatTaskNativeBridge`, FLEditor's module-lifetime
network and the real Emscripten source graph. The user confirmed that archive
479's complete Termux rebuild, including WASM, succeeds and that all 145 then
registered `flvm` tests pass. The native OS UDP implementation remains
unchanged. Archives 472–473 retain FLT1 framing/session primitives as optional
remote-relay groundwork only; the local simulator does not depend on them.

Archive 480 adds the transport-only virtual TCP listener/peer core to the same
`FlatVirtualNet` object. TCP is not yet attached to FlatRuntime or the FlatL task
bridge. The next step is runtime event/source integration; native OS TCP
remains unchanged.


## Archive 480 boundary — virtual TCP core

The user confirmed that archive 479 rebuilt successfully in Termux, including the
full Emscripten/WASM build, and that `flvm` passed 145/145 tests. Archive 480
extends the existing `FlatVirtualNet` with a transport-only TCP listener/peer
model and adds `flvm#146`. It does not yet expose TCP through FlatRuntime or the
FlatL task bridge. Native TCP is unchanged. The next step is a runtime adapter
that publishes the existing `connection`, `open`, `receive`, `error` and `close`
event contracts without invoking VM handlers from network callbacks.
