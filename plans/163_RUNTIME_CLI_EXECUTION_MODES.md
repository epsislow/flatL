# Runtime-managed native CLI execution modes

## Goal

Expose FlatRuntime execution directly through the native `flatl` and `flvm` CLIs so users and integration tests can run Task/Channel/MQ/Sync programs without custom C launchers.

## CLI contract

- `-r` / `--runtime`: one-shot FlatRuntime execution using the cooperative scheduler.
- `-t N` / `--threads N`: one-shot FlatRuntime execution using N native worker threads; requires `-r`; accepted range is 1..256.
- No flags: preserve the existing standalone `flat_vm_run_opts()` behavior.
- `flatl run`, `flatl crun`, and `flvm` expose the same options.
- WASM builds reject native worker-thread mode; cooperative runtime mode remains available.

## Implementation

- Added `flat_runtime_run_workers()` alongside `flat_runtime_run_scheduled()`.
- Shared the one-shot runtime setup, root task lifecycle, task/channel cleanup, and result propagation.
- Worker mode starts the runtime worker pool, waits for the root task result, requests DRAIN, waits for terminal shutdown, and joins workers before resource cleanup.
- Wired both options through `flatl run`, `flatl crun`, and `flvm`.
- Added CLI integration cases for cooperative and worker-thread execution.

## Validation

- `make -j2`.
- `bin/run_tests 'flvm[006-007]' -v -e`.
- Manual native checks for `flatl crun -r`, `flatl crun -r -t 2`, and `flvm -r -t 2`.

## Follow-up

- Add more CLI invalid-argument tests and worker-mode stress/ASan coverage.
- Use these CLI modes for future `exs_mq`, `exs_sync`, and `exs_http` example suites.
