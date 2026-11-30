# Runtime Virtual UDP Adapter

## Scope

Archive 475 adds the first FlatRuntime-facing adapter over `FlatVirtualNet`.
It is deliberately an additive adapter API, not yet a replacement for the
existing native `flat_runtime_udp_*` API and not yet selected by the WASM task
bridge. This isolates event payload and multi-runtime ownership behavior before
changing the established backend facade.

## API and ownership

- `FlatRuntimeVirtualUdp` is created for one `FlatRuntime` and one externally
  owned `FlatVirtualNet`.
- Multiple adapters belonging to different runtimes may share the same network.
- The adapter owns its virtual endpoint registry and runtime socket source IDs.
- The network remains externally owned and must outlive all attached adapters.
- All adapter/network operations currently require one serialized event loop;
  this is not a thread-safe shared-network implementation.

## Event delivery

A bound endpoint registers a network notification. Sending a datagram queues it
on the destination endpoint and synchronously notifies that endpoint's adapter.
The adapter publishes the established `socket/receive` event shape:
`transport`, `data`, `remoteAddress`, `remotePort`, `localAddress`, `localPort`.
Zero-length datagrams are published as an empty string. Runtime event source IDs
are allocated by the owning runtime and are distinct from private virtual
endpoint IDs.

The adapter uses non-consuming `peek` followed by explicit `consume`, so an
event broker WAIT/backpressure result leaves the datagram queued. The host calls
`flat_runtime_virtual_udp_event_consumed()` after freeing a receive-event slot
to resume delivery. Automatic wiring of this hook into `flat_runtime_event_next`
is intentionally deferred until backend selection is integrated.

## Tests

`flvm#144` creates two independent FlatRuntime instances, attaches both to one
FlatVirtualNet, binds separate endpoints, subscribes to the receiver's socket
receive event, and verifies the data, transport and remote endpoint metadata. It also verifies
that an empty datagram is delivered as an empty string and that the 257th event
is retained in the virtual endpoint while the default 256-entry event queue is
full, then delivered after event consumption resumes the adapter.

## Not yet done

- Replace or select the existing `flat_runtime_udp_*` facade for WASM.
- Wire UDP callbacks into `FlatTaskNativeBridge` under `FLAT_WASM_BUILD`.
- Automatically resume virtual delivery from `flat_runtime_event_next`.
- Add a real Emscripten build and FLEditor WASM E2E case.
- Add the TCP virtual backend.
