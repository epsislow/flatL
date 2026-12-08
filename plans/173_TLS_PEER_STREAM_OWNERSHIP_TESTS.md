# TLS peer stream ownership tests

Focused validation for stage 727:

1. `test-tls-peer-stream-ownership`: peer-owned attachment, repeated ensure,
   scoped borrow, independent listener-context release, and exactly-once peer
   teardown release.
2. Existing `test-tls-runtime-peer-stream`: caller-owned compatibility helper
   still creates a server stream in HANDSHAKE state.
3. Existing runtime listener and TLS context ownership tests.
4. Existing TLS foundation, bounded stream, bridge, and TCP loopback tests.
5. Compile `src/common/flat_runtime_tcp.c` and
   `src/tls/flat_runtime_tls_listener.c` with `-Wall -Wextra -Werror`.

The TLS loopback test exercises the transport adapter and is not a full
FlatRuntimeTcp event-publication integration test. The new ownership test uses
controlled registry stubs to validate the adapter contract; the real runtime
TCP translation unit is separately compiled.
