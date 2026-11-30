# FlatL Virtual UDP End-to-End

## Goal

Prove that the virtual UDP backend is usable through ordinary FlatL source and
existing native APIs, not only through C adapter calls.

## Program flow

`test/cases/flvm/145_virtual_udp_flatl_e2e/program.fl` and the matching
FLEditor starter example:

1. Bind a logical server endpoint (`node-server:9001`) and an ephemeral client
   endpoint (`node-client`).
2. Subscribe to both receive sources with `task.spawnFor`.
3. Send `ping` from the client to the server.
4. The server receive handler replies to `event.remoteAddress` and
   `event.remotePort` with `pong:ping`.
5. The client handler writes the response to a Channel; the main task validates
   it and closes subscriptions and sockets.

The response is application data. There is no special ACK opcode or hidden
acknowledgement behavior.

## Test harness

`flvm#145` compiles the FlatL source using `bin/flc`, creates a FlatRuntime,
attaches one FlatVirtualNet, creates/starts the root task and drives the normal
cooperative scheduler. It asserts successful completion and the program's
success output. The test is registered in `bin/run_tests`; no Python test
runner is introduced.

## FLEditor example

The same `.fl` source is included in
`docs/fleditor_site/examples/virtual_udp_request_reply.fl` and the FLEditor
examples manifest. Under `FLAT_WASM_BUILD`, `flat_runtime_run_scheduled()`
automatically attaches the module-lifetime virtual network. The browser example
still requires a real Emscripten build and browser execution to be validated.

## Validation — archive 477

- `flvm[134-145]`: PASS (12/12).
- `make -j2 all`: PASS.
- `make docs`: PASS (57 sections).
- Native-host runtime/task bridge E2E: PASS.
- Emscripten build and browser run: NOT RUN (`emcc` unavailable; supplied
  source tree has no `Makefile.wasm`).

## Next

Inspect/recover the project's real Emscripten build source graph, add the
virtual network/adapter objects to it without pulling in POSIX/Winsock transport
sources, then execute this exact example in FLEditor WASM. After UDP is proven
in-browser, implement the virtual TCP stream/listener model separately.
