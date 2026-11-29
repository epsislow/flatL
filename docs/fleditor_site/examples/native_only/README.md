# Native-only socket examples

These examples are included as source references in the FLEditor examples tree,
but they cannot run in the browser WASM playground. Raw `sockets.udp*` APIs
require a native `FlatRuntime`; browser WASM does not expose arbitrary UDP
sockets. Run the originals with the native POSIX demo host documented in
`doc_src/RAW_SOCKET_TRANSPORTS.md`.

- `raw_udp_server_reply.fl` — receives one datagram and sends an application-defined reply.
- `raw_udp_client_request.fl` — sends a request and verifies the reply.
