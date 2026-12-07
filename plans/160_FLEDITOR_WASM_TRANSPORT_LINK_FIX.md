# Archive 708 — FLEditor WASM transport link fix

## Cause

After the previous fix added `flat_runtime_tcp.c` and `flat_runtime_udp.c` to
`Makefile.wasm`, those translation units introduced references to their lower-level
transport/service implementations. The WASM source list still omitted those files.

Undefined symbols reported by Termux:
- `flat_io_service_remove`
- `flat_tcp_socket_close`
- `flat_tcp_buffer_destroy`
- `flat_udp_socket_close`

## Fix

Added the missing runtime transport dependencies to `VM_SRC` in `Makefile.wasm`:
- `src/common/flat_io_reactor.c`
- `src/common/flat_io_service.c`
- `src/net/flat_tcp_transport.c`
- `src/net/flat_udp_transport.c`

This follows the dependency set already used by the native `Makefile` VM source list.
No runtime shutdown behavior was changed.

## Validation

- Confirmed each newly listed source exists.
- Confirmed the source list includes the implementations defining all reported symbols.
- Confirmed no duplicate entries for these four files in `Makefile.wasm`.
- An actual Emscripten link was not run in this environment because `emcc` is unavailable.
  Validate on Termux with `make fleditor-wasm-optional`.
