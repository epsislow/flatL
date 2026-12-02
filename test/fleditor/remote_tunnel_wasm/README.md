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
