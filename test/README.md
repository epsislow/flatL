## Synchronization suite (`sync`)

The synchronization primitives have a dedicated `sync` suite, separate from
the general runtime (`flvm`) suite:

```sh
bin/run_tests sync -v
bin/run_tests sync -v -e
```

| ID | Primitive | Coverage |
|----|-----------|----------|
| 001 | Mutex (`mx`) | Scheduler-aware ownership, FIFO handoff, poison/recovery and cancellation |
| 002 | Named Locks (`nl`) | Runtime-wide named ownership, try-lock, wait graph and cleanup |
| 003 | Resource Locks (`rl`) | Atomic namespace/key sets, fairness, ownership probes and cleanup |
| 004 | WaitGroup (`wg`) | Atomic task-ID registration, close, terminal outcomes, concurrent waiters and cancellation |
| 005 | Once (`oc`) | Native-to-VM block continuation, concurrent initialization, retry and cancellation recovery |
| 006 | Atomic (`at`) | Signed 64-bit linearizable operations, checked overflow and worker increments |
| 007 | Cross-primitive lifecycle | Shared handle namespace, mixed primitive use and runtime teardown |
| 008 | Cross-primitive stress | Repeated four-worker contention, Once/WaitGroup/Atomic and runtime teardown |
| 009 | Cooperative/WASM shim | Phase I primitives under the single-thread Emscripten synchronization shim |
| 010 | RWLock integration | Concurrent readers, writer FIFO, try operations, poison/recovery and owner cleanup |
| 011 | RWLock cancellation | Queued waiter removal and abandoned-reader handoff |
| 012 | RWLock deadlock | Circular writer dependencies rejected by the runtime wait graph |
| 013 | RWLock reader batching | Contiguous queued readers are granted together after a writer handoff |
| 014 | RWLock multi-reader deadlock | Wait-graph detects a cycle through a non-head active reader |
| 015 | RWLock stress | Repeated reader/writer contention, ownership accounting and teardown in cooperative and worker-pool modes |
| 016 | RWLock portability | Emscripten single-thread/no-pthreads shim, reader/writer contention and teardown |
| 017 | RWLock spawn references | Direct child-task handle references pin the lock before first use and release on child termination |
| 018 | RWLock invalid state handle | `rwState()` reports the common invalid-handle diagnostic after close |
| 019 | Barrier wait graph | Typed Task/Barrier-Generation graph avoids false peer cycles and detects external cycles |
| 020 | Barrier runtime state | Fixed cohort, reusable generation advancement, one-time waiter completion, permanent BROKEN state, and completed-generation result preservation |
| 021 | Barrier scheduler | Public `brCreate`/`brWait`, scheduler parking, and reusable generations |
| 022 | Barrier probes/close | Observer probes, participant failure, waiter false result, and safe close |
| 023 | Barrier PANIC fan-out | PANIC participant permanently breaks the cohort and wakes multiple waiters with false |
| 024 | Barrier cancellation | Cancelling a parked participant breaks the cohort and wakes a later participant with false |
| 025 | Barrier close-busy | Closing ACTIVE fails without mutating the barrier; a later participant failure still breaks it |
| 026 | Barrier stress (4) | Four participants complete 40 reusable generations, repeated across fresh cooperative and worker-pool runtimes |
| 027 | Barrier stress (8) | Eight participants complete 30 reusable generations, repeated across fresh cooperative and worker-pool runtimes |
| 028 | Barrier stress (16) | Sixteen participants complete 20 reusable generations, repeated across fresh cooperative and worker-pool runtimes |
| 029 | Barrier multiple cohorts | Two independent two-task barriers coexist in one runtime with Mutex, Resource Lock, RWLock, and Atomic lifecycle checks |
| 030 | Barrier/RWLock acyclic wait chain | Cross-cohort dependency chain through an RWLock writer is accepted without false deadlock detection |
| 031 | Barrier/RWLock real cycle | A real RWLock-owner/Barrier-cohort cycle is rejected with `sync.br.deadlock`; the survivor recovers and completes |
| 032 | Barrier portability | Two reusable Barrier generations execute through the Emscripten single-thread/no-pthreads shim and runtime teardown |
| 033 | Barrier close with live participant | A BROKEN Barrier cannot close while a registered participant remains live, even before arrival or parking |
| 176 | Runtime Mutex integration | Scheduler-aware FIFO handoff, worker-pool contention, poison recovery, task reference lifetime and cancellation cleanup |
| 177 | Runtime Named Lock integration | Runtime-wide named ownership, FIFO waits, try-lock, ownership checks, Channel transaction guard and cleanup |
| 178 | Runtime Resource Lock integration | Atomic namespace/key acquisition, conflict-aware FIFO, try-lock, partial unlock, typed keys and worker contention |

## Runtime subsystem suites

Dedicated runtime regressions are grouped by subsystem, independently of the
`categ` field. Run them with:

```sh
bin/run_tests mq -v -e
bin/run_tests task -v -e
bin/run_tests schedule -v -e
bin/run_tests sync -v -e
```

### Message Queue suite (`mq`)

The 41 MQ cases preserve their original IDs (179–211 and 215–222). They cover
bounded storage, runtime ownership, ACK/NACK and NO_REPLY, retry/DLQ
administration, statistics, blocking send/receive, typed wait-graph deadlock
detection, task-held queue references, allocation-failure rollback,
competing consumers, and ACK/cancellation settlement.

### Task suite (`task`)

The 16 task cases preserve their original IDs: 23–25, 30, 40, 57, 62, 64,
66–70, 101, 213 and 214. They cover cooperative wait/cancel, spawn arguments,
task stress, panic handling in spawned VMs, event subscriptions and dispatch
options, sleep, cancellation and shutdown.

### Scheduler suite (`schedule`)

The three scheduler cases preserve IDs 22, 37 and 38 and cover cooperative
scheduling, ready-queue synchronization and scheduler dispatch ownership.

The `sync` suite retains its original 32 primitive tests and includes runtime
Mutex/Named Lock/Resource Lock integration cases at IDs 176–178. The `flvm`
suite remains the home for general VM/runtime and cross-subsystem integration
coverage. `categ` remains orthogonal: benchmark cases use `categ = "bench"`
regardless of their suite.

# Tests

Project documentation is in **English** — see [doc_src/README.md](../doc_src/README.md).

Automated checks live under **`cases/`** — one directory per case:

```text
cases/<suite>/<id>_<name>/case.toml
```

Run from repo root:

```bash
make test                           # flc + flvm (default)
make test-flatl                     # same discovered cases; pipeline [flatl] in case.toml
bin/run_tests <suite> -v          # e.g. flatl, json, docgen
bin/run_tests <suite>[id-range] -v
bin/run_tests --flatl             # same as make test-flatl (after build)
bin/run_tests -w 40               # wrap progress dots (default 40)
```

See [doc_src/TOOLCHAIN.md](../doc_src/TOOLCHAIN.md) for filters, `case.toml` fields, and **portability** (Windows vs WSL, shell vs `io_generate_tests`).

### JSON / collection I/O (`cases/json/`)

Tests for `json.*`, `io.in_list` / `in_object` / `in_bools`, `null`, simple-list rules.  
Guide: [doc_src/LIST_OBJECT.md](../doc_src/LIST_OBJECT.md).

```bash
bin/run_tests json -v
make json_generate_tests   # regenerate from src/json_generate_tests/main.c
```

Catalog: **`src/json_generate_tests/main.c`** (40 cases). Regenerating rewrites `case.toml` without **`[flatl]`** — restore those blocks for **`make test-flatl`** ([TOOLCHAIN.md](../doc_src/TOOLCHAIN.md#run_tests)).

### `flatl` driver (`cases/flatl/`)

Smoke tests for **`bin/flatl`** (`compile`, `run`, `crun`). **`make test`** uses root **`flc`/`flvm`**; **`make test-flatl`** uses **`[flatl]`** on all pipeline cases (plus these six direct checks).

```bash
bin/run_tests flatl -v
```

See [doc_src/TOOLCHAIN.md](../doc_src/TOOLCHAIN.md#flatl-driver-optional-ux). Pipeline cases include an optional **`[flatl]`** block (`crun` or `compile`+`run`) used by **`make test-flatl`**.

### `func:callVM` microbench (`cases/bench/`)

AM-1 call-site check: **20 000** nested `inc(s)` calls — **desugar** vs **`OP_CALL_FUNCTION`**.

**Native executor (`#ne_`) vs FlatL (`#fl_`)** — pairs **`004`–`011`**: tight loops, triple-nested unique chain, unique→global mixed calls, outer with two inner unique calls (all **`func:callVM 1`**). Case **`012`** runs `compare_ne_fl_executor.sh` (4 scenarios, `flvm --time`, min run ms over **`FLAT_NE_FL_BENCH_ROUNDS`**).

```bash
make test-bench
bin/run_tests --categ=bench
sh test/bench/compare_callvm_loop.sh .      # desugar vs opcode
sh test/bench/compare_ne_fl_executor.sh .  # #ne_ vs #fl_ timings on stderr
```

Cases use **`categ = "bench"`** — excluded from **`make test`** / **`--categ=default`**. Case **`003`** gates **P1-lite**: B not slower than A (+5% slack). Case **`012`** is informational unless **`FLAT_NE_FL_REQUIRE_FASTER=1`** (then ne must be ≤ fl + **`FLAT_NE_FL_BENCH_SLACK`** %). Override rounds: `FLAT_CALLVM_BENCH_ROUNDS=5`, `FLAT_NE_FL_BENCH_ROUNDS=5`.

Reference **`#ne_` vs `#fl_`** numbers and how to read **`ne_vs_fl_pct`**: [doc_src/natives/executor.md § Benchmarks](../doc_src/natives/executor.md#benchmarks-ne_-vs-fl_).

### Optional natives (`cases/native/`)

`use native math.trig with trig`, manifest in `.fb`, lazy plugin load, alias/canonical calls, link-time union, compile errors. Docs: [doc_src/natives/README.md](../doc_src/natives/README.md). Requires **`bin/libflat_math_trig.so`** and **`bin/libflat_math_stats.so`** on Unix (`make all`).

```bash
bin/run_tests native -v
```

### Portability (`cases/port/`)

Runs **`bin/port_check`** (self-test for **`flat_str`**). Rules: [doc_src/PORTABILITY.md](../doc_src/PORTABILITY.md).

```bash
bin/run_tests port -v
bin/port_check
```


## Clock suite (`cases/clock/`)

Nine pipeline tests for monotonic time and stopwatch resources, including dynamic growth beyond the former 64-stopwatch and 256-lap limits. Spec: [doc_src/natives/clock.md](../doc_src/natives/clock.md).

```bash
bin/run_tests clock -v
```

## Date suite (`cases/date/`)

One hundred and two pipeline tests for **`date.*`** and **`str.to_date` / `to_time` / `to_datetime`** (format tokens, `parse_auto`, offset, epoch, modifiers). Spec: [doc_src/natives/date.md](../doc_src/natives/date.md).

| Goal | Command |
|------|---------|
| Run date suite only | `bin/run_tests date -v` |
| Regenerate case folders (maintainers) | `make date_generate_tests` |

Deterministic **`now`** / **`today`** cases set **`FLAT_DATE_NOW_SEC`** (and sometimes **`FLAT_DATE_RUN_OFFSET`**) in `case.toml` **`run =`** lines.

## I/O suite (`cases/io/`)

Thirty pipeline tests for `io.*` / `str.to_*` (stdin simulation, stdout checks). Spec: [doc_src/IO.md](../doc_src/IO.md).

| Goal | Command |
|------|---------|
| Run all tests (including I/O) | `make test` or `bin/run_tests io` |
| Run one suite | `bin/run_tests io -v` |

**Fixtures are in git** — you do not need to regenerate to run tests.

### Regenerating I/O cases (maintainers)

When you add or change scenarios, edit **`src/io_generate_tests/main.c`**, then:

```bash
make io_generate_tests
```

Regeneration overwrites **`case.toml`** without **`[flatl]`**. Re-add **`[flatl]`** (`crun` or `compile`+`run`) for pipelines that need **`make test-flatl`** — see [TOOLCHAIN.md — `[flatl]` section](../doc_src/TOOLCHAIN.md#run_tests).

This builds **`bin/io_generate_tests`** (C11, no Node/Bash logic) and rewrites `cases/io/NNN_*/program.fl` and `case.toml`.

Optional: `test/cases/io/gen_cases.sh` — thin Bash wrapper that execs `bin/io_generate_tests`.

### Windows note

- **Regenerate stubs:** only a C compiler + `make io_generate_tests` (or compile `io_generate_tests` yourself).
- **Run the full suite:** `run_tests` runs each pipeline line through **`sh`** on Unix and, on Windows, through **`sh.exe` from `PATH`** (use **MSYS2 UCRT64** so GNU `sh` is available). That matches **`VAR=value`**, **`</dev/null`**, **`printf | flvm`**. Pure **cmd.exe** without **`sh.exe` on PATH** is not supported for the full suite — use **WSL** or see [TOOLCHAIN.md — Portability](../doc_src/TOOLCHAIN.md#portability-windows-shell-and-io-tests).
- **Run programs:** `flc` / `flvm` work like any native binaries; redirect stdin manually if you skip `run_tests`.

### Performance baselines (`cases/perf/`)

The `perf` category contains independent informational microbenchmarks. Each case compiles
its own FlatL source once, reports compiler time separately, then runs the resulting bytecode
for `FLAT_PERF_ROUNDS` repetitions and reports best/average VM execution time. Compilation
is therefore excluded from the execution measurements. No machine-dependent timing threshold
is used.

Current scenarios:

| ID | Scenario | Focus |
|----|----------|-------|
| 001 | `vm_loop` | VM loop / per-op overhead |
| 002 | `string_churn` | String allocation and pool cleanup |
| 003 | `collection_pool_churn` | List/object allocation and collection pool cleanup |
| 004 | `list_push_cow` | Repeated list push / COW |
| 005 | `list_set_remove_cow` | List set/remove / COW |
| 006 | `object_set_cow` | Object set / COW |
| 007–010 | `vars_16` … `vars_1024` | Expression variable lookup at increasing table sizes |
| 011 | `nested_collections` | Nested list/object access |
| 012 | `handle_churn` | Repeated collection handle replacement and release |
| 032 | `udp_tunnel_client` | Native Remote Tunnel UDP adapter throughput by socket fan-out and payload size |

Run the whole category or an individual case:

```bash
bin/run_tests --categ=perf -v
bin/run_tests perf[1] -v
bin/run_tests perf[7-10] -v
```

Increase repetitions for more stable comparisons, e.g. `FLAT_PERF_ROUNDS=9 make test-perf`.
These are diagnostic baselines, not claims that a single scenario isolates one internal function
perfectly; interpret them alongside profiling and source inspection.

### Test implementation language policy

Automated test cases and test runners use the existing `bin/run_tests` framework
with C/C++ or Node.js helpers where native/browser integration requires them.
Do not add Python test cases, Python mutation helpers, or Python test runners.

## Remote Tunnel integration suite (`cases/remote_tunnel/`)

A dedicated `remote_tunnel` suite exercises the real loopback FLT1 relay and
TCP forwarding path. It is tagged `integration` and is intentionally excluded
from the default test category:

```sh
bin/run_tests remote_tunnel --categ=integration -v -e
bin/run_tests remote_tunnel[1] --categ=integration -v -e
make test-remote-tunnel
```

The suite requires Node.js 22+ (built-in WebSocket client) and
`bin/flat-tunnel-relay` (`make flat-tunnel-relay`). It starts and stops its own
relay and TCP echo server, uses a temporary loopback-only config and dummy
credential, and does not require the FLEditor browser UI. The current E2E case
validates FLT1 negotiation/authentication, TCP open, session/channel flow
control, TCP data forwarding, byte-exact echo, and cleanup. This is the
protocol/relay E2E layer; browser/WASM execution remains a separate test layer.
See [FLEditor Remote Tunnel test services](fleditor/remote_tunnel/README.md).

- `sync#019` — typed wait-graph vertices for tasks and barrier generations; verifies direct/indirect cycles, multi-owner edges, normal group rendezvous without false peer cycles, real external cycles through arrived participants, and generation isolation.

- `sync#020` — isolated Barrier state-machine coverage: fixed participant cohort, duplicate arrival handling, generation vertex rotation, waiter retry completion exactly once, generation reuse, permanent BROKEN state, and completed-generation result preservation across a later break.
- `sync#021` — public `sync.brCreate`/`sync.brWait` scheduler parking, fixed-cohort rendezvous, and two reusable generations in cooperative and native worker-pool modes.
- `sync#022` — `brGen`/`brState` observer probes, participant FAIL causing permanent BROKEN, parked waiter returning `false`, and `brClose` succeeding after waiter cleanup in cooperative and native worker-pool modes.
- `sync#023` — a participant PANIC caused by an invalid Barrier handle permanently breaks the cohort and wakes two parked participants with `false` in cooperative and native worker-pool modes.
- `sync#024` — native worker-pool cancellation of a participant parked in `brWait` permanently breaks the Barrier; a delayed participant later enters `brWait` and receives `false`. The harness waits until the root is also parked in `task.wait`, ensuring cancellation occurs after Barrier creation and channel setup.
- `sync#025` — a non-participant observer attempting `brClose` on ACTIVE receives `sync.br.close-busy`; the barrier remains ACTIVE until a cohort participant fails, after which parked waiters receive `false` and close succeeds.

- `sync#026` — four participants complete 40 consecutive reusable Barrier generations; five fresh runtime repetitions in cooperative and native worker-pool modes verify all 160 successful arrivals and final generation 40.
- `sync#027` — eight participants complete 30 consecutive reusable Barrier generations; five fresh runtime repetitions in both scheduler modes verify all 240 successful arrivals and final generation 30.
- `sync#028` — sixteen participants complete 20 consecutive reusable Barrier generations; five fresh runtime repetitions in both scheduler modes verify all 320 successful arrivals and final generation 20.
- `sync#029` — two independent fixed cohorts each complete two Barrier generations while participants exercise Mutex, Resource Lock, and RWLock read ownership; after both cohorts finish, the coordinator exercises exclusive RWLock ownership. Five fresh runtimes in cooperative and native worker-pool modes verify both generation counters and all four completions.

- `sync#030` — deterministic acyclic cross-cohort wait chain: one task waits at Barrier A, another waits for an RWLock writer held by a participant waiting at Barrier B, and the final Barrier B participant releases the chain. Ten fresh runtimes in cooperative and native worker-pool modes verify the chain completes without a false `sync.br.deadlock`.
- `sync#031` — deterministic real cycle: one cohort participant owns an RWLock while another waits for that lock; the owner then attempts `brWait`, which must fail with `sync.br.deadlock`. The Barrier becomes permanently BROKEN, the RWLock waiter receives recovery ownership, repairs/unlocks, then observes `brWait == false`. Ten fresh runtimes in cooperative and native worker-pool modes verify the diagnostic and survivor cleanup.

- `sync#033` — a BROKEN Barrier cannot be closed while a registered participant remains live even if it has not arrived or parked; the test checks `sync.br.close-busy` and runs in cooperative and native worker-pool modes.

### Runtime CLI vs C runtime harnesses

Use `flvm -r` / `flatl run -r` / `flatl crun -r` for end-to-end FlatL programs that need the cooperative FlatRuntime scheduler. Add `-t N` to exercise native worker threads. Prefer these public CLI paths for user-visible Task, Channel, MQ, Sync, and HTTP examples; they avoid a bespoke C launcher and validate the same execution path users invoke.

Keep C runtime harnesses when they directly inspect host APIs, lifecycle/task states, wait graphs, ownership internals, test-only fault injection, or worker startup/join failures. Those are white-box tests, not redundant launchers. See [plans/163_RUNTIME_CLI_TEST_LAUNCHER_MIGRATION.md](../plans/163_RUNTIME_CLI_TEST_LAUNCHER_MIGRATION.md) for the audited cases and migration policy.

Core shutdown coordinator smoke test:

```sh
test/core/shutdown_coordinator_smoke.sh

The shutdown coordinator smoke test also covers graceful DRAIN, forced CANCEL escalation, and repeat polling.
```
