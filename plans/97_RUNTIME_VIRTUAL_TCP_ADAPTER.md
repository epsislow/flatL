# Runtime Virtual TCP Adapter

## Goal

Connect the in-memory TCP transport in `FlatVirtualNet` to the existing
FlatRuntime TCP event/source contract and the unchanged FlatL `sockets.tcp*`
TaskNativeBridge API. The native POSIX/Winsock TCP implementation remains the
default whenever no virtual network is attached.

## Runtime adapter

Added `FlatRuntimeVirtualTcp` in:

- `include/flat_runtime_virtual_tcp.h`
- `src/common/flat_runtime_virtual_tcp.c`

A runtime attaches an externally owned network with
`flat_runtime_virtual_tcp_attach(runtime, network)`. Multiple runtimes may
attach to the same network. The network must outlive all attached runtimes and
all calls must remain on its serialized event loop.

The adapter provides:

- `listen` with runtime-owned listener source ID and bound-port query;
- synchronous `connect` with runtime-owned client peer source ID;
- automatic accept of pending server peers and `socket/connection` event
  publication with listener ID, peer ID/source ID and local/remote metadata;
- `socket/open`, `socket/receive`, `socket/error` and `socket/close` events;
- exact byte-stream receive events with `transport=tcp`, `data` and `eof`;
- `tcp_send` result mapping: 0 accepted, 1 backpressure (no bytes accepted),
  -1 invalid/closed/error;
- independent write-half shutdown and EOF after buffered bytes;
- event broker backpressure using peek/publish/consume. A WAIT-policy full
  subscription pauses the peer without consuming stream bytes; consuming a
  receive event calls back into the adapter to resume delivery. Fatal event
  publication failures close the peer and publish error/close events.

The runtime task bridge now selects the virtual adapter whenever the runtime
has an attached virtual network. Native builds without one continue to call the
existing `flat_runtime_tcp_*` OS backend. Under `FLAT_WASM_BUILD`, TCP bridge
callbacks are now available and route to the virtual adapter. FLEditor's
one-shot runner attaches both virtual UDP and TCP adapters to the same
module-lifetime `FlatVirtualNet`.

## Tests

`flvm#147` uses two independent FlatRuntime instances attached to one shared
network and checks:

1. listener bind and `socket/connection` metadata;
2. client and accepted-peer `socket/open` events;
3. exact byte-stream delivery, including an embedded NUL;
4. 256-entry event subscription backpressure and automatic recovery of the
   257th queued byte without loss or reordering;
5. client write-half shutdown, server EOF, and a server-to-client reply after
   the client's write side is closed;
6. server write-half shutdown and client EOF;
7. listener stop state and deterministic peer/runtime/network teardown.

Run:

```sh
bin/run_tests 'flvm[147]' -v -e
```

The test uses the existing C case runner. No Python test runner is introduced.

## Validation and boundary — archive 481

- `flvm[15,141-147]`: PASS (8/8) in the archive workspace.
- `make -j2 all`: PASS.
- `Makefile.wasm` includes `src/common/flat_runtime_virtual_tcp.c` beside the
  virtual UDP adapter and shared `src/net/flat_virtual_net.c`; native OS TCP
  transport sources remain excluded from the WASM source list.
- The user previously confirmed archive 479's full Termux rebuild including
  WASM and all 145 then-registered `flvm` tests passed. That validation predates
  this TCP adapter; a new Termux `rebuild` and browser TCP E2E are still needed.
- No `.git` metadata is present in the supplied archive snapshot, so branch,
  commit and uncommitted-work status cannot be independently checked here.

Not yet implemented: a FlatL-level TCP echo example and FLEditor starter
example, then real Emscripten link/browser validation of the TCP adapter.
Native TCP behavior is not modified.


## FlatL TCP validation follow-up — archive 482

The runtime adapter is now exercised through the language surface by
`flvm#148`. The example `docs/fleditor_site/examples/virtual_tcp_echo_half_close.fl`
uses `sockets.tcpListen`, `tcpSource`, `tcpConnect`, `tcpPeerSource`,
`tcpSend`, `tcpShutdownWrite`, `tcpStop` and `tcpClose`, with `task.spawnFor`
handlers and Channel state. It sends two separate writes, accumulates arbitrary
receive chunks into one response, and verifies that the server can echo the
request after the client half-closes its write side. Both endpoints observe EOF.

The same program is included in the FLEditor example manifest. This is a
native-host FlatRuntime test using the in-memory network; a fresh user Termux
Emscripten rebuild and actual browser execution are still required to close the
WASM validation item for TCP.
