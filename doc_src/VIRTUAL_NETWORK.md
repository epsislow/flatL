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
The source graph and strict `-DFLAT_WASM_BUILD` compile checks passed in the
archive workspace. The user subsequently confirmed that the complete Termux
`rebuild` including the WASM build succeeded and that all 145 then-registered
`flvm` tests passed. This is the first confirmed real Emscripten build for the
virtual UDP integration.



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


## Virtual TCP transport core — archive 480

`FlatVirtualNet` now also contains a transport-only TCP model. It uses the same
shared network object as UDP, but TCP listener/peer handles and port namespace
are protocol-specific. The current core exposes:

- `flat_virtual_net_tcp_listen()` with fixed or ephemeral ports and bounded
  pending-accept backlog;
- `flat_virtual_net_tcp_connect()` and `flat_virtual_net_tcp_accept()` to
  create a paired client/server peer inside the virtual network;
- `flat_virtual_net_tcp_send()` with ordered byte-stream delivery and
  all-or-nothing bounded backpressure;
- `flat_virtual_net_tcp_peek()` / `flat_virtual_net_tcp_consume()` so a future
  runtime adapter can preserve stream bytes when its event queue is full;
- `flat_virtual_net_tcp_shutdown_write()` for independent write-half closure;
- `flat_virtual_net_tcp_close()` for abortive close, and listener stop semantics
  that reject new connects and close pending peers while preserving accepted
  connections;
- readiness callbacks for pending accepts and peer data/EOF/close conditions.

Each peer has a configurable maximum inbound byte queue (default 1 MiB), and
the network has a configurable aggregate queued-byte budget (default 16 MiB).
Storage is allocated lazily and grows only as bytes arrive, rather than
reserving the full queue for every idle peer. A receive reads any available
prefix of the byte stream; it never implies application message framing. After
a half-close, queued bytes are read before EOF is reported. An abortive close
discards unread remote bytes and reports CLOSED. The network remains
single-event-loop owned; callbacks run synchronously and must not call FlatL VM
handlers directly.

`flvm#146` validates listener/connect/accept, late readiness registration,
byte-exact ordered delivery, partial reads, per-peer and aggregate all-or-nothing
send backpressure, ring-buffer wraparound, independent half-close,
reverse-direction traffic after half-close, abortive close, listener backlog and
pending-connect cleanup on listener stop.

This is the transport core only. It is not yet connected to
`FlatRuntimeVirtualTcp`, the existing `sockets.tcp*` task bridge, or the FLEditor
WASM runtime. That is the next integration phase; the native TCP implementation
remains unchanged.
