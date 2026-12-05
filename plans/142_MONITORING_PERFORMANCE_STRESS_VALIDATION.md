# Plan 142 — Monitoring Performance & Stress Validation

## Scope
- Remove idle Monitoring timer callbacks while Monitoring is OFF.
- Keep the regular 1-second sampler only while Monitoring is enabled and a
  program is running.
- Keep the 200-ms Memory sampler only while the Memory section is selected.
- Verify that OFF prevents optional terminal task-history writes.
- Add a repeatable WASM A/B benchmark for task-heavy runs with history OFF/ON.
- Stress the bounded 500-entry history and verify dropped/evicted accounting.

## Performance boundaries
- Runtime scheduler/task state remains active as required for execution.
- Optional terminal task-history recording is skipped when monitoring is OFF.
- No native Monitoring UI is introduced.
- Native runtime builds do not compile the `FLAT_WASM_BUILD` task-history ring.

## Validation
- Source smoke checks timer start/stop lifecycle and OFF gating.
- WASM benchmark reports median OFF/ON elapsed time without machine-specific
  pass/fail thresholds.
- Twelve 48-worker runs overflow the 500-entry history and verify retained
  capacity plus dropped count.
- Native VM perf suite remains a separate baseline and is not claimed to
  measure WASM telemetry overhead.


## Validation performed (Archive 629)
- `make -s all`: PASS.
- Monitoring performance source smoke: PASS (9 checks).
- Related FLEditor settings/inspector/lifecycle diagnostics smokes: PASS.
- `make -s docs`: PASS.
- Native performance selection `perf[1-12,14,16-32]`: 30/30 PASS (five rounds).
- Task scheduler stress/lifecycle cases `flvm[30,214]`: 2/2 PASS.
- The unfiltered performance category was also attempted: 30/33 passed. Existing
  pool-string cases #13/#15 failed with `assign.parse`; E2E UDP case #33 could
  not run because `docs/fleditor_site/wasm/flatl.wasm` is absent.
- `emcc` is unavailable in this environment, so the real WASM A/B benchmark
  (`make fleditor-monitoring-perf`) is implemented but not executed here. No
  WASM telemetry overhead percentage is claimed from the native benchmarks.
