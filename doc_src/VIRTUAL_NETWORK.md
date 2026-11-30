# Virtual Network (WASM simulator)

## Purpose

FlatL's browser/WASM runtime cannot open arbitrary operating-system TCP or UDP
sockets. The virtual network provides an in-memory simulator so programs can
use the existing `sockets.tcp*` and `sockets.udp*` API without installing a
local service or connecting to an external gateway.

The simulator is not external network access. It routes only between virtual
endpoints attached to the same `FlatVirtualNet` instance. Browser tabs and
separate browsers do not share that memory automatically.

## UDP core primitive

`include/flat_virtual_net.h` and `src/net/flat_virtual_net.c` provide a
transport-only UDP routing core:

- logical host/port endpoints and private monotonic socket IDs;
- exact host routing and wildcard destination binds (`*` / `0.0.0.0`);
- configurable ephemeral port allocation (default 49152–65535);
- one queued item per datagram, including zero-length datagrams;
- FIFO receive order and remote endpoint metadata;
- per-endpoint datagram-count and byte-budget limits;
- explicit `BACKPRESSURE`, `NO_ROUTE`, bind-conflict and capacity results;
- truncation consumes/discards the whole datagram and reports its original size.

Host names are logical labels. The core performs no DNS, socket syscalls,
WebSocket communication or FlatL event publication. It is owned by one
serialized event loop; callers provide synchronization if they later choose a
multi-threaded ownership model.

## Runtime integration status

`include/flat_runtime_virtual_udp.h` and
`src/common/flat_runtime_virtual_udp.c` provide a runtime-owned adapter attached
through `flat_runtime_virtual_udp_attach(runtime, network)`. The network remains
externally owned and must outlive every attached runtime. Separate runtimes can
share the same network object. Attach the network before starting tasks or
running VMs on that runtime; the virtual network is currently single-event-loop
owned and is not a cross-thread transport.

The runtime allocates source IDs and publishes the established
`socket/receive` payload (`transport`, `data`, `remoteAddress`, `remotePort`,
`localAddress`, `localPort`). The `FlatTaskNativeBridge` UDP callbacks now select
the virtual adapter when attached. Native builds without an attached virtual
network continue to use the existing OS UDP implementation; the native UDP
transport implementation itself is unchanged.

After a receive event is consumed with `flat_runtime_event_next()`, the runtime
automatically resumes delivery from the virtual endpoint. The adapter uses
peek/consume, so a full event queue does not lose the next datagram. `flvm#144`
verifies two runtimes exchanging normal and empty datagrams, then fills the
256-entry subscription queue and checks automatic delivery resumption while
draining it.

FLEditor's `flat_runtime_run_scheduled()` now attaches a module-lifetime
in-memory virtual network automatically under `FLAT_WASM_BUILD`. Each one-shot
runtime owns its adapter and closes its endpoints during teardown; the shared
network object survives between runs in the loaded WASM module. This makes the
local simulator the default for FLEditor's existing one-shot runner without a
separate gateway or application-level setup.

The complete source snapshot used for archive 479 includes the project's
actual `Makefile.wasm`. Its `VM_SRC` explicitly includes
`src/common/flat_runtime_virtual_udp.c` and `src/net/flat_virtual_net.c`, while
keeping native POSIX/Winsock TCP/UDP transport sources out of the browser
build. Both virtual sources remain included with either `http=0` or `http=1`.
The two files pass strict compile-only validation with `-DFLAT_WASM_BUILD`, and
the expanded WASM source list contains the expected virtual sources. The actual
Emscripten link and FLEditor browser E2E remain unverified here because `emcc`
is unavailable in this environment; run `make fleditor-wasm` in the Termux
Emscripten environment before declaring browser validation complete.



## FlatL-level request/reply example — archive 477

`docs/fleditor_site/examples/virtual_udp_request_reply.fl` is included in the
FLEditor starter examples manifest. It uses only the existing FlatL APIs:
`sockets.udpBind`, `sockets.udpSource`, `sockets.udpSendTo`,
`task.spawnFor`, and `channel`. A server-side receive handler replies with the
application payload `pong:ping`; the client validates that exact response.
There is no protocol-specific ACK behavior. In FLEditor WASM the one-shot
runtime attaches the in-memory virtual network automatically. This example
requires the virtual backend; it is not intended to resolve its logical host
names through a native OS UDP network.

`flvm#145` compiles this same FlatL program with `flc`, attaches a virtual
network to a runtime, executes the bytecode through the cooperative scheduler,
and checks the successful request/reply output.
