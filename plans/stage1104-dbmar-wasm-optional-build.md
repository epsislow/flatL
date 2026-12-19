# Stage1104 — Optional DBMAR WASM build configuration

## Scope

Make DBMAR an independent optional feature in the Emscripten/WASM build. HTTP remains independently selectable, and DBMAR requires HTTP.

## Build contract

- `make fleditor-wasm http=1 dbmar=0`: HTTP enabled, DBMAR WASM adapter excluded.
- `make fleditor-wasm http=1 dbmar=1`: HTTP and DBMAR WASM adapter enabled.
- `make fleditor-wasm http=0 dbmar=0`: HTTP and DBMAR disabled.
- `http=0 dbmar=1` is rejected because DBMAR WASM uses the HTTP transport.
- `dbmar` accepts only `0` or `1`.

The top-level Makefile forwards `dbmar` to Makefile.wasm, including the optional rebuild path. A WASM build-configuration stamp tracks `http`, `dbmar`, `dom`, `env`, and `dblm`, ensuring that switching feature flags rebuilds the shared `flatl.js` output.

## Test behavior

`fleditor-wasm-dbmar-config-smoke` is part of `make test-mjs`:

- with `dbmar=0`, it prints an explicit `SKIP` and succeeds;
- with `dbmar=1`, it checks that the build stamp declares HTTP and DBMAR enabled and that both generated WASM artifacts exist.

This is a build-configuration smoke test, not yet a DBMAR-to-Bridge/MariaDB end-to-end test. Runtime E2E coverage remains a subsequent stage.

## Validation

- JavaScript syntax checked with `node --check`.
- Makefile dry-run checks cover both `dbmar=0` and `dbmar=1` configurations.
- A real Emscripten build and `make test-mjs` need to be run in the user's Termux environment.
