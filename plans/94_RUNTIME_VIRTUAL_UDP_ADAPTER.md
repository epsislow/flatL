# Runtime Virtual UDP Adapter

## Scope

The adapter introduced in archive 475 is now attached to `FlatRuntime` and
selected by the UDP callbacks in `FlatTaskNativeBridge` whenever a virtual
network is attached (archive 476). Native builds without an attached virtual
network continue to use the existing OS UDP implementation. Archive 477 adds
a FlatL-level request/reply test that exercises this bridge through the task
scheduler.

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
event broker WAIT/backpressure result leaves the datagram queued. The runtime calls
`flat_runtime_virtual_udp_event_consumed()` automatically from
`flat_runtime_event_next()` after freeing a receive-event slot, resuming queued
delivery without a caller-side hook.

## Tests

`flvm#144` creates two independent FlatRuntime instances, attaches both to one
FlatVirtualNet, binds separate endpoints, subscribes to the receiver's socket
receive event, and verifies the data, transport and remote endpoint metadata. It
also verifies empty datagrams and automatic recovery after the default 256-entry
event queue fills. `flvm#145` compiles and executes a FlatL request/reply program
through `sockets.udp*`, `task.spawnFor` and Channel, with the virtual network
attached to its runtime.

## Not yet done

- Reconcile the actual Emscripten-specific `Makefile.wasm` source graph and run a real browser/WASM UDP E2E test.
- Add the TCP virtual backend.
