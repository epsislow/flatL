# WASM Virtual Network Core — UDP foundation

## Goal

Provide a browser-only, in-memory virtual UDP network primitive that can later
be owned/shared by FlatRuntime instances. It performs no OS socket calls, DNS,
network I/O, WebSocket I/O or VM/event publication. It is a transport primitive;
FlatRuntime remains responsible for FlatL handles, source IDs and events.

## Implemented in archive 474

- `include/flat_virtual_net.h` and `src/net/flat_virtual_net.c`.
- Multiple logical UDP endpoints identified by private monotonic 64-bit IDs.
- Exact host/port routing with wildcard (`*` / `0.0.0.0`) destination binds.
- Ephemeral port allocation from a configurable range (default 49152–65535).
- Bind conflict detection, endpoint capacity and no-route errors.
- One allocated queue node per datagram; empty datagrams remain valid queue items.
- Per-endpoint bounded datagram count and byte budget; queue-full send returns
  BACKPRESSURE without accepting the packet.
- FIFO delivery and remote host/port metadata.
- Receive truncation consumes/discards the complete datagram and reports its
  original length; later datagrams remain receivable.
- Explicit close drains queued datagrams. IDs are monotonic and not reused.
- Single serialized event-loop ownership is documented; synchronization is
  intentionally not added at this primitive layer.

## Test coverage

`flvm#143` uses a C harness in `bin/run_tests` and covers exact route/metadata,
zero-length datagrams, FIFO ordering, wildcard destination bind, ephemeral
ports, bind conflicts, queue backpressure, close/no-route and truncation
recovery. No Python test or runner is used.

## Runtime adapter and bridge integration — archive 476

- `include/flat_runtime_virtual_udp.h` and `src/common/flat_runtime_virtual_udp.c`.
- `flat_runtime_virtual_udp_attach(runtime, network)` attaches an externally
  owned shared network; each runtime owns its adapter/endpoint registry and
  allocates source IDs from its own FlatRuntime.
- The UDP callbacks in `FlatTaskNativeBridge` now select the virtual adapter
  when one is attached. Native builds without an attached virtual network keep
  using the existing OS UDP implementation.
- Receive notifications publish the established `socket/receive` event
  payload. Delivery uses non-consuming peek + explicit consume, preserving
  queued datagrams when the event broker applies WAIT backpressure.
- `flat_runtime_event_next()` now automatically resumes virtual UDP delivery
  after consuming a socket receive event.
- `flvm#144` verifies two FlatRuntime instances sharing one network, normal and
  zero-length datagrams, metadata and automatic event-queue backpressure recovery.
- `Makefile` includes the virtual adapter/core in the common VM source graph.
- `flat_runtime_run_scheduled()` automatically attaches one module-lifetime
  shared virtual network under `FLAT_WASM_BUILD`; each run's adapter closes its
  endpoints on runtime teardown, while the in-memory LAN survives between runs.

## FlatL end-to-end validation — archive 477

- Added `flvm#145`, which compiles and executes a real FlatL program against a
  runtime attached to `FlatVirtualNet`. The program binds client and server
  endpoints, subscribes with `task.spawnFor`, sends `ping`, replies with
  `pong:ping`, and validates the response through a Channel.
- Added the same program to `docs/fleditor_site/examples/` and registered it in
  the FLEditor examples manifest.
- Validation: `flvm[134-145]` PASS (12/12); `make -j2 all` PASS; `make docs`
  PASS (57 sections). The test exercises the FlatL task bridge and scheduler,
  but it is a native-host test with an explicitly attached virtual network,
  not an Emscripten browser run.

## Not yet implemented

- Reconciliation of the Emscripten-specific `Makefile.wasm` source graph; that
  file is absent from the supplied archive, and `emcc` is unavailable here.
- Actual Emscripten link and FLEditor WASM UDP E2E validation.
- Virtual TCP streams/listeners, optional WebSocket tunnel and relay, and
  FLEditor Networking Settings.

## Next step

Reconcile the actual `Makefile.wasm` source graph and run the FLEditor browser
example under a real Emscripten build. The FlatL-level native-host request/reply
test now exists as `flvm#145`.
