# FlatL Virtual TCP End-to-End

## Goal

Validate that the existing FlatL `sockets.tcp*` API operates through the
in-memory `FlatVirtualNet` backend, without exposing adapter-specific calls to
FlatL programs and without changing native POSIX/Winsock behavior.

## Program

The canonical source is
`docs/fleditor_site/examples/virtual_tcp_echo_half_close.fl`; the same source is
compiled by `flvm#148`. It performs the following sequence:

1. Bind a logical TCP listener and subscribe to its `socket/connection` event.
2. Connect a client to the listener using the ordinary `sockets.tcpConnect`
   call and subscribe to the client peer's `socket/receive` events.
3. When the connection event arrives, obtain the accepted peer ID/source and
   install its receive subscription before sending application data.
4. Send two separate chunks and call `sockets.tcpShutdownWrite` on the client.
5. The server echoes each receive chunk and waits for EOF before shutting down
   its own write side.
6. The client concatenates all receive chunks and compares the complete
   response only after receiving EOF.
7. Stop subscriptions, stop the listener and close both peer handles.

The test deliberately does not assume that one `tcpSend` maps to one receive
event. TCP is a byte stream; event boundaries are implementation-dependent.

## Test harness

`test/cases/flvm/148_virtual_tcp_flatl_e2e/` contains the source, case
manifest and a C harness. The harness compiles the program with `flc`, creates
a `FlatRuntime`, attaches a `FlatVirtualNet` through
`flat_runtime_virtual_tcp_attach`, and drives the cooperative scheduler.
After the root finishes, it reaps all terminal tasks created by `task.spawnFor`
before destroying the runtime.

Run:

```sh
bin/run_tests 'flvm[148]' -v -e
```

## Validation and boundary — archive 482

- `flvm#148` validates FlatL-level listen/connect, connection callback, receive
  subscriptions, multiple writes, stream accumulation, echo and bidirectional
  half-close.
- The same source is registered in the FLEditor starter example manifest.
- The native TCP backend remains unchanged.
- This archive's C harness validates the runtime virtual backend; the user's
  fresh Termux Emscripten rebuild and actual browser execution are still
  required before marking TCP WASM validation complete.
