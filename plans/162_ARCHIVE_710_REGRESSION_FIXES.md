# 162 — Archive 710 regression fixes

## FLEditor cache version contract

Bumped the Remote Tunnel cache token to `remote-udp-tunnel-2` consistently in:
- `docs/fleditor_site/index.html` (settings JS, theme JS, settings CSS)
- `docs/fleditor_site/js/fleditor.js` (WASM loader)
- `test/fleditor/networking_smoke.mjs` (contract expectation)

## FLVM lifecycle test link

The focused `flvm[15]` command now links `flat_shutdown_coordinator.c` and
`flat_uiweb_native_stub.c`, which are referenced by the runtime lifecycle
implementation.

Because this test explicitly compiles with TCP and UDP disabled, its C test
file supplies no-op `flat_runtime_tcp_close_all` and
`flat_runtime_udp_close_all` implementations. This avoids linking the full
transport stacks into a test that is intentionally isolated from them.

## Deterministic resource-lock deadlock test

Replaced the timing-based `task.sleep(5)` race in sync case 003 with a
two-participant `sync.br` barrier. Both tasks acquire their distinct first
resource, rendezvous, and only then attempt the other task's resource. This
constructs the wait cycle deterministically in both cooperative and native
worker-pool modes.

## Validation

Targeted command:

```sh
bin/run_tests fleditor[1] flvm[15] sync[3] -v -e
```

Result:
- Passed: 3
- Failed: 0
