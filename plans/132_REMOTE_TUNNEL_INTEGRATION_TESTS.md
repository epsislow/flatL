# 132 — Remote Tunnel native and WASM integration test suites

## Goal

Keep the relay/protocol integration checks separate from the end-to-end
FLEditor WASM integration while using one test-runner category for both.

## Naming contract

- Suite `remote_tunnel`, category `integ_nat`: native host commands exercise
the standalone FLT1 relay, authentication, TCP channel forwarding and OS TCP
socket behavior. It does not load the FLEditor WASM module.
- Suite `remote_tunnel_wasm`, category `integ_nat`: native Node.js commands load
the actual FLEditor Emscripten module and exercise its production browser
WebSocket adapter, tunnel C exports, TCP route configuration and FlatL virtual
TCP runtime against the real relay and a loopback TCP echo server.

`integ_nat` means the test harness executes native integration commands; it is
not a claim that the tested implementation is native-only. The suite name
identifies whether the WASM integration is part of the test.

## Commands

```sh
bin/run_tests remote_tunnel --categ=integ_nat -v -e
bin/run_tests remote_tunnel_wasm --categ=integ_nat -v -e
bin/run_tests --categ=integ_nat -v -e
```

Convenience targets: `make test-remote-tunnel` and
`make test-remote-tunnel-wasm`. The latter builds `fleditor-wasm` first.

## WASM test boundary

The WASM test runs headlessly in Node.js 22+; no Chromium or Playwright. It
must use the compiled FLEditor module and the actual `flat_wasm_tunnel_*`
exports. It must not reimplement FLT1 in JavaScript as a substitute for the
production WASM client. The test starts and cleans up its own relay, echo
server and temporary configuration. A missing Emscripten build artifact is a
hard test failure with a build hint, never a skipped/pass result.

## Validation for archive 529

- Native suite `remote_tunnel` passed 2/2 under `--categ=integ_nat`.
- WASM suite is registered and discovered by `bin/run_tests`.
- Both Node runner files pass `node --check`; Makefile dry-run resolves the
  `test-remote-tunnel-wasm` target and invokes the WASM build before the suite.
- Actual WASM E2E execution remains pending in an environment with `emcc` and
  the generated `docs/fleditor_site/wasm/flatl.wasm`.
