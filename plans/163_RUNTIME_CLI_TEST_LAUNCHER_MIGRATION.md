# Runtime CLI Test Launcher Migration

## Goal

Prefer the public native CLI (`flatl run`, `flatl crun`, `flvm`) with `-r` / `--runtime` and `-t N` / `--threads N` for end-to-end tests of user-visible FlatL program behavior. Avoid compiling a bespoke C launcher when the assertion can be expressed by running a `.fl`/`.fb` program through the CLI.

## Audit result against archive 662

The existing runtime-oriented C tests are not all redundant launchers. Several directly exercise host/runtime APIs and invariants that a FlatL program cannot observe or control:

- `flvm/015_runtime_lifecycle`: inspects lifecycle states, admission rejection, CREATED task ownership, and explicit shutdown transitions.
- `flvm/017_runtime_reuse`: invokes the same `FlatRuntime` for multiple VM runs and verifies reuse after failure/teardown.
- `flvm/026_runtime_channels`: directly validates cross-VM value transfer, ownership, invalid owner IDs, transaction rollback, and task lifecycle through C APIs.
- `flvm/029_channel_lock_contention`: orchestrates precise host-side contention and wait-graph cases.
- `flvm/041_runtime_shutdown`: directly requests DRAIN/CANCEL and inspects task/lifecycle states and escalation.
- `flvm/042_runtime_worker_pool`: validates worker startup arguments, injected worker-create/join failures, lifecycle, join behavior, and multi-runtime worker mode.
- `flvm/043+` worker stress/integration tests: several use test-only hooks or inspect internal task/wait-graph state.

These C tests remain appropriate white-box tests. Replacing them with CLI invocations would remove assertions, not simplify the same coverage.

## CLI coverage added

`flvm/022_runtime_cli_channel_integration` compiles a standalone FlatL Task + Channel program and runs it through:

- `flvm -r` (cooperative runtime)
- `flvm -r -t 4` (native worker pool)
- `flatl crun -r -t 4` (public source-to-runtime CLI path)

It compares complete stdout across execution modes and checks expected Channel/list/object results. No C launcher is compiled.

Existing `flvm/006_runtime_cli_cooperative`, `flvm/007_runtime_cli_workers`, and `flvm/008_runtime_cli_argument_validation` already cover CLI option behavior and remain the canonical option tests.

## Migration rule going forward

1. New user-visible Task/MQ/Sync/HTTP scenarios must use CLI execution in `exs_mq`, `exs_sync`, `exs_http` (and/or focused existing suites).
2. Keep C launchers only when they test host APIs, test-only fault injection, internal state, or lifecycle transitions not expressible from FlatL.
3. Where a C test and CLI test cover related behavior, retain both: C for white-box invariants, CLI for the actual user experience.
4. Do not use suite-prefix matching; invoke suites explicitly.
