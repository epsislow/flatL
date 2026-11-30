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
automatically attaches the module-lifetime virtual network. The user confirmed
that the full Termux rebuild including the Emscripten/WASM build succeeds after
archive 479. This confirms the build/link path; browser-level execution of this
specific example is tracked separately from the native-host `flvm#145` test.

## Validation — archive 477

- `flvm[134-145]`: PASS (12/12).
- `make -j2 all`: PASS.
- `make docs`: PASS (57 sections).
- Native-host runtime/task bridge E2E: PASS.
- Emscripten build: not available in the archive 477 workspace; subsequently
  confirmed successful by the user after archive 479.

## Emscripten build integration — archive 479

The complete project snapshot supplied for archive 479 includes the real
`Makefile.wasm`. Its `VM_SRC` now explicitly includes:

- `src/common/flat_runtime_virtual_udp.c`
- `src/net/flat_virtual_net.c`

The existing `src/common/flat_runtime_socket_event.c` remains in the WASM
source graph. The native POSIX/Winsock UDP/TCP runtime and transport sources
are deliberately not added to `Makefile.wasm`; browser WASM uses the in-memory
virtual UDP backend. The two virtual sources are included regardless of the
`http=0/1` option, so the runtime's virtual UDP references are link-complete
independently of the HTTP/WebSocket feature selection.

Validation for archive 479:

- `cc -std=c11 -Wall -Wextra -Werror -Iinclude -DFLAT_WASM_BUILD -fsyntax-only src/common/flat_runtime_virtual_udp.c src/net/flat_virtual_net.c`: PASS.
- Expanded `WASM_SRC` inspection for `http=0` and `http=1`: both virtual
  sources present; native TCP/UDP transport sources absent.
- `flvm[15,141-145]`: PASS (6/6).
- `make -j2 all`: PASS; `make docs`: PASS (57 sections).
- The user subsequently reported that the complete Termux `rebuild`, including
  the actual Emscripten/WASM build, succeeds and all 145 then-registered `flvm`
  tests pass.

## Next

Virtual UDP's source integration and actual WASM build are now confirmed. The
next networking milestone is virtual TCP transport/runtime integration; the
transport-only core is introduced in archive 480 and documented in plan 96.
