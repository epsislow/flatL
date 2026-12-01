# FLEditor Remote Tunnel endpoint profile — archive 516

## Goal

Expose relay endpoint configuration in FLEditor Settings without coupling it
to the browser-local Virtual Network Simulator.

## Delivered

- A dedicated Remote Tunnel subsection under Settings → Networking.
- Protocol selection: `ws` or `wss`.
- Host/IP field supporting DNS names, IPv4 and IPv6. The user enters only the
  host, e.g. `127.0.0.1`; protocol and port are separate fields. IPv6 is
  bracketed correctly when constructing the URL.
- Port validation (1..65535), connect timeout and maximum frame-size settings.
- Automatic persistence of non-secret endpoint settings.
- Authentication token stored only in the current tab's `sessionStorage`; it
  is not serialized into the persistent profile.
- Validated URL preview and Copy WebSocket URL action.
- Documentation distinguishes endpoint configuration from a live tunnel.

## Runtime boundary discovered

`FlatTunnelWsBrowserClient` is built around a caller-owned `FlatRuntime`; its
event subscriptions and transport must be polled on the browser/main thread,
and the runtime must outlive the client. FLEditor currently runs scripts via
`flat_runtime_run_scheduled()`, which creates and destroys a runtime for each
run. A correct persistent Connect/Disconnect feature therefore needs an
explicit runtime/client owner and lifecycle design. This archive does not
pretend that a saved endpoint profile is a live connection and does not add a
nonfunctional Connect button.

## Next implementation step

Add a module-lifetime remote-tunnel runtime service or an equivalent owner;
expose connect, poll, disconnect and status through narrow WASM exports; wire
HELLO/AUTH callbacks and bounded event polling; then add Connect/Disconnect,
connection timeout, reconnect policy and live relay status in FLEditor. The
service must remain separate from the local virtual simulator.

## Validation

- `make fleditor-networking-smoke`
- `make fleditor-theme-smoke`
- URL cases: `127.0.0.1`, DNS host, `::1`, bracketed IPv6, malformed hosts,
  URL injection/path input and out-of-range ports.
