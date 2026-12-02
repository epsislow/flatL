# Headless FLEditor WASM Remote Tunnel E2E

This test runs the real `docs/fleditor_site/wasm/flatl.js` and matching
`flatl.wasm` in Node.js 22+. It uses Node's built-in WebSocket client as the
host WebSocket implementation; the FLT1 browser adapter, Remote Tunnel C
exports, route selection and FlatL virtual TCP runtime are the production
WASM build. It does not use Playwright, Chromium, a browser UI, npm packages,
or a second JavaScript implementation of FLT1.

From the repository root:

```sh
make fleditor-wasm
bin/run_tests remote_tunnel_wasm --categ=integ_nat -v -e
# or
make test-remote-tunnel-wasm
```

The runner starts an isolated loopback relay and a real TCP echo server, then:

1. loads the built FLEditor WASM module;
2. configures Remote Tunnel TCP routing through the same exported C functions
   used by FLEditor settings;
3. connects and authenticates using the compiled browser WebSocket adapter;
4. runs `docs/fleditor_site/examples/remote_tcp_echo_tunnel.fl`;
5. verifies the echoed application payload and successful FlatL termination;
6. disconnects and cleans up the relay, echo server and temporary config.

The relay only permits loopback destinations on ports 8000-8100 in this fixture.
`FLAT_TUNNEL_WASM_ECHO_PORT` can select another port in that range.

## UDP E2E

`udp_e2e_runner.mjs` starts the same loopback FLT1 relay fixture plus a real Node.js UDP echo server, loads the built FLEditor `flatl.js`/`flatl.wasm`, configures an exact UDP route, and runs `remote_udp_echo_tunnel.fl`. The test uses the production C UDP runtime adapter and the production browser WebSocket/FLT1 client. No browser UI, Playwright, Chromium, npm packages, or alternate FLT1 implementation is involved.

Run with:

```sh
bin/run_tests remote_tunnel_wasm --categ=integ_nat -v -e
```
