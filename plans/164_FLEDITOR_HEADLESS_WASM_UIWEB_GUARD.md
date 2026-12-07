# 164 — Headless WASM UIWeb bridge guard

The Node `fleditor-wasm-test` smoke runs the WASM module without a browser DOM.
The UIWeb EM_JS bridge previously read `window.fleditorUiWebHost` directly,
which throws `ReferenceError` in Node before the bridge can report that no
browser host is installed.

All ten bridge entry points now guard the browser global with
`typeof window !== 'undefined'`. In headless mode, reset/shutdown remain
successful no-ops; operations requiring a UIWeb host continue to return their
existing unavailable/error result. Browser behavior is unchanged.

Validation:
- Source inspection confirms all direct `window.fleditorUiWebHost` reads are
  guarded.
- Rebuild and run `make fleditor-wasm-test` in the Emscripten-enabled Termux
  environment to validate the generated WASM artifact and Node smoke.
