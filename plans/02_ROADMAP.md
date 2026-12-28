## Stage1005 — DBLM indexCheck Performance Optimization

Optimize avoidable LMDB cursor operations in `dblm.indexCheck()` while retaining both integrity passes, the single-snapshot contract, and unique/non-unique semantics. Use exact `MDB_GET_BOTH` lookup for non-unique duplicate indexes, reuse the primary cursor for reverse primary-key lookups, and hoist the environment max-key-size query. See [1005_DBLM_INDEXCHECK_PERFORMANCE.md](1005_DBLM_INDEXCHECK_PERFORMANCE.md). Runtime validation is pending.

---

## Stage1004 — DBLM Performance Diagnostics

Add opt-in measurements for rebuild metadata reads, DBI registry scans, catalog-cache loads/copies, and `dblm.indexCheck`, plus perf case #48. This is a measurement-only stage: no changes to index/cache algorithms, transaction behavior, durability, or persisted formats. See [1004_DBLM_PERFORMANCE_DIAGNOSTICS.md](1004_DBLM_PERFORMANCE_DIAGNOSTICS.md). Diagnostics are enabled with `FLAT_DBLM_PERF_DIAG=1` and disabled by default.

---

# Task Runtime & Channels — roadmap de implementare

**Versiune document:** 1.0 (plan)  
**Data:** 2026-11-25  
**Status (archive 356):** archive 351 FLEditor WASM Task/Channel integration was validated by the user on Termux (`make fleditor-wasm-test`) and manually in the browser with all three examples. Archive 352 implements block-scoped panic wildcard handlers (`#panic.#target.any`) with caller-chain and task-VM coverage. Archives 353–356 add Lexbor DOM construction/mutation, `setHtml`, `createFrag` and shallow/deep `clone`. The user reports the complete default suite on archive 356 as `Passed: 1176 Failed: 0 Total: 1176`. The next proposed direction is documented, but not implemented, in [66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md](66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md). Browser execution remains single-threaded; it does not start OS workers or browser Web Workers. Windows worker execution and broader cross-platform validation remain open; this is not blanket thread-safety certification. Archives 306–307 add focused real-worker audits for task.wait/Channel contention and wait-graph/Channel-waiter cancellation; archives 309 and 315 extend HTTP/DOM lifecycle and task-cleanup race coverage. Archive 316 expands concurrent first-use loading coverage across distinct native plugin modules and tests plugin loading against capability freeze. Archive 317 adds deterministic worker-create and worker-join failure injection, covering every partial-start index and retryable join cleanup. Archive 318 validates process-wide worker-mode reference ownership across multiple runtimes. Archive 319 serializes same-runtime join ownership and clarifies POSIX/Windows native handle semantics. Archive 320 adds a repeated multi-graph worker cancellation stress case (`flvm[47]`) with eight concurrent cancellation callers and DRAIN/cleanup validation. Archive 321 adds multi-Channel transaction contention and concurrent cancellation across DRAIN completion plus post-join CANCEL cleanup (`flvm[48]`). Archive 322 adds converging DAG cancellation (`flvm[49]`), archive 323 adds live staged cancellation on deeper DAGs (`flvm[50]`), and archive 324 adds reproducible seeded DAG topology/cancellation coverage (`flvm[51]`), archive 325 adds mixed DRAIN/CANCEL escalation soak (`flvm[52]`), archive 326 adds task-failure isolation across 100 runtime lifecycles (`flvm[53]`), and archive 327 adds a host-compiler regression for the single-thread Emscripten synchronization branch and clean worker-start rejection (`flvm[54]`). Cross-platform validation remains open. This remains a staged concurrency validation effort, not blanket thread-safety certification.

**DOM module checkpoint (archive 356):** archives 353–356 add node construction/mutation, contextual HTML fragment replacement (`setHtml`), detached `DocumentFragment` construction (`createFrag`) and shallow/deep node cloning (`clone`). This is the Lexbor in-memory DOM, not a browser live-DOM bridge. Focused DOM coverage and final validation are recorded in `plans/65_DOM_NODE_CLONING.md`; see plans 63–65.

## Direcția generală

Implementarea se face în straturi: mai întâi un runtime cooperativ izolat, apoi Channel cu mutex și tranzacții, apoi worker pool cu thread-uri reale. UI Runtime este o etapă separată, dependentă de contractele Channel și de constrângerile platformei.

## F0 — Foundation (înainte de v1.0)

### F0.1 — Audit

- Audit `flat_vm_run_opts()` și durata de viață a `VmState`.
- Audit executor global, frame stack, panic drain.
- Audit VCX active runtime și call-instruction resolver.
- Inventar stare globală VM/native: RNG, locale, native runtime reset, stdio și module native.
- Documentarea dependențelor și a riscurilor înainte de refactor.

### F0.2 — Logger central

- Logger comun cu categorii TASKS și CHANNELS.
- CLI `--show-tasks-log`, `--show-channel-log`.
- Logging off implicit și fast path fără alocare/formatare.
- Output live `stdout`; buffer opțional cu limită și dropped counter.
- Sequence number monoton.
- Teste pentru flags, filtrare, output, buffering și limită.

### F0.3 — Execution context refactor

**Status în arhiva 254: implementat structural; validarea completă a suitei rămâne separată.** Binding-ul executorului, frame stack-ul, call-instruction stack-ul și ID-ul call-instruction sunt deținute de contextul execuției. VM-ul transmite explicit VCX-ul și ID-ul call-instruction către native calls.

- [x] Mutarea binding-ului executorului și frame stack-ului din globale în context explicit per execuție/task.
- [x] Mutarea bookkeeping-ului call instruction în `FlatExecutorContext`; resolver-ul primește explicit `VmState`.
- [x] Eliminarea VCX active runtime/resolver global; native calls folosesc `FlatNativeCtx.vcx` și `FlatNativeCtx.call_instr_id`.
- [x] Panic drain și stack cleanup sunt scoped la contextul VM curent.
- [x] Testele existente pentru nested calls, unique/global executor și panic unwind trec (`func`, `fmod`).

**Criteriu de ieșire F0:** contextul de execuție poate fi creat/curățat independent fără să afecteze alt context; logger-ul poate fi activat fără impact când este dezactivat. F0 nu livrează încă `task.spawn`, scheduler sau Channel.

### F0.4 — Global State Audit & Isolation

**Status în arhiva 261: auditul principal al stării runtime este aproape închis; rămâne verificarea transversală și contractul final pentru host/WASM.**

- [x] Inventarierea globalelor mutabile relevante pentru VM/runtime.
- [x] Mutarea RNG-ului din stare process-globală în `VmState` și transmiterea prin `FlatNativeCtx.rng`.
- [x] Test de izolare pentru două instanțe RNG.
- [ ] Clasificarea finală a globalelor după ownership: process / VM / task; verificarea WASM bridge și a staging-ului host.
- [x] Mutarea date run state în `VmState` și transmiterea prin `FlatNativeCtx.date`.
- [x] Separarea manifestului per VM, inițializarea embedded registry-ului o singură dată și sincronizarea lazy loading-ului opțional; handler-ul este invocat în afara lock-urilor.
- [x] Audit locale, stdio, path/env, memory streams și logger; logger-ul este sincronizat, iar staging env/path rămâne configurare de proces înainte de run.
- [x] Identificată limita WASM singleton pentru last-result getters; criteriile complete de freeze/sincronizare pentru worker pool rămân de definit.
- [x] Mutat compiler panic-site/schema emission state în context local per compilare.

F0.4 nu declară VM-ul reentrant sau thread-safe. Registry-ul native este sincronizat, dar environment/path staging și WASM result bridge au încă limite de proces/instanță. Nu începe schedulerul până când ownership-ul stării necesare execuției persistente este clar și cleanup-ul este testat.

## v1.0 — Cooperative Task Runtime

Scop: task-uri reale, cooperative, pe un singur thread OS.

**Progres archives 276–279:** task registry C, scheduler round-robin, wait/cancel și native `task.spawn`/`task.wait`/`task.state` cu argumente numite sunt implementate. Lista de mai jos păstrează separat funcționalitățile încă neimplementate.

Livrabile:

1. [x] Model C `FlatTask`, `FlatTaskId` și lifecycle (`CREATED`, `RUNNABLE`, `RUNNING`, `WAITING`, `COMPLETED`, `FAILED`, `CANCELLED`).
2. [x] VM și VCX separat pentru fiecare task.
3. [x] Scheduler cooperativ round-robin cu quantum per turn, inclusiv `WAITING` și wakeup.
4. [x] `task.spawn(block, ...)`, `task.wait(taskId)` și `task.state(taskId)`; parametrii block-ului sunt legați din argumentele spawn.
5. [x] Persistența stării VM necesare suspendării/reluării: instruction pointer, call stack, loop frames și state necesar native execution.
6. [x] Izolare failure între task-uri; un task FAILED nu oprește schedulerul. Cancellation la safe point este implementată.
7. [x] Extinderea generală a panic block handler cu `.any`, inclusiv forma `#panic.#worker.any`; ordinea include block-ul faulting, caller blocks și fallback global.
8. [x] Cleanup determinist VM/VCX și executor scopes; Channel transactions sunt rollback + unlock la terminarea task-ului.
9. [x] Logging real al lifecycle-ului și testare runtime prin `bin/run_tests`.
10. [x] `task.result(taskId)` pentru metadata terminală; nu este return value al block-ului.

Criterii de acceptare:

- două task-uri au VCX-uri independente;
- task-ul poate fi pornit, așteptat și observat în stările documentate;
- panic-ul unui task nu oprește alt task;
- handler-ul `.any` este rezolvat în ordinea documentată și poate face jump în același context task;
- nu rămân scope-uri, VCX-uri sau resurse abandonate după succes/eșec.

## v1.5 — Shared Channels & Transactions

Scop: partajare explicită a datelor între task-uri. Archive 280 implements the runtime-owned C API and storage/transaction semantics; the FlatL native surface and task-handle transfer remain next.

Livrabile:

1. [x] Pool de Channel-uri runtime-owned și handle NUMBER (`FlatChannelId`).
2. [x] Native `channel.create()` pentru crearea handle-urilor runtime-owned.
3. [x] C API și natives `channel.set` / `channel.var` cu deep-copy între pool-uri.
4. [x] Semantica de copiere pentru primitive, strings, LIST și OBJECT; VAL_FILE este respins.
5. [x] Gate atomic per Channel și sincronizare C1 pentru fiecare `set`/`var` (nu este încă mutex pthread).
6. [x] C API și natives `channel.lock`, `channel.unlock`, `channel.revert` pentru tranzacții C2.
7. [x] Ownership tranzacțional prin task ID numeric.
8. [x] Snapshot deep-copy, revert și commit explicit.
9. [x] Auto-revert + release la terminare, failure, cancellation sau destroy al task-ului.
10. [x] Native `channel.destroy()` pentru distrugere explicită după ce task-urile nu mai folosesc handle-ul.
11. [x] Transfer numeric al handle-urilor prin `task.spawn()` și acces comun din task-uri diferite.
12. [x] Prioritate scheduler pentru task-urile care dețin tranzacții, astfel încât quantum-ul să nu fragmenteze o tranzacție cooperativă.
13. [x] `--show-channel-log` emite evenimente Channel structurate; `channel.log()` rămâne helper de diagnostic neimplementat.
14. [x] Teste pozitive/negative, copy LIST/OBJECT, transaction, revert, cleanup la failure și handle sharing.
15. [x] Wait/retry pentru native Channel la contendență; wakeup la commit și terminal cleanup, fără wakeup la revert.
16. [x] `task.result(taskId)` pentru rezultate terminale.

Criterii de acceptare:

- fiecare operație individuală protejează structura Channel;
- read-modify-write multi-operație este corect doar în tranzacție, conform contractului;
- un task nu poate elibera lock-ul altui task;
- panic/terminare nu lasă lock activ;
- canalele diferite nu se blochează reciproc.

## v2.0 — Parallel Runtime / Worker Pool

Scop: execuție efectivă simultană pe mai multe thread-uri OS.

Livrabile:

1. [x] POSIX worker pool pthread and worker loop; fixed-size startup, barrier, partial-start rollback, condition-variable idle wait and join are implemented in archive 305. Windows and Emscripten behavior still require toolchain validation.
2. [x] Core scheduler/ready-queue/Channel synchronization and worker lifecycle are implemented; remaining module/dependency audits are tracked separately.
3. [x] Mutex real per Channel prin `FlatMutex` (POSIX pthread / Windows SRWLOCK / Emscripten single-thread no-op).
4. [x] Ownership logic bazat pe `flat_task_id`, niciodată exclusiv pe `pthread_t`.
5. [x] Principal global-state ownership audit and native worker capability preflight/gates implemented; per-module and dependency validation remains in progress.
6. [x] DRAIN/CANCEL shutdown, waiting-task blocked status, worker error escalation and join implemented; expanded wait-graph cancellation regression added in archive 307.
7. [ ] Broader stress matrix for multi-writer, arbitrary wait graphs, simultaneous cancellation, deadlock and cleanup. Archives 320–322 add independent/converging graphs and Channel contention (`flvm[47–49]`); archive 323 adds deterministic varied fan-out and staged cancellation at RUNNING/WAITING safe points (`flvm[50]`). Seeded reproducible DAG topologies are now covered by archive 324 (`flvm[51]`); mixed DRAIN/CANCEL escalation under randomized load and long-duration soak remain open.
8. [ ] Validate Windows worker execution and actual Emscripten build; [x] single-thread Emscripten worker startup rejection is covered by a host-compiler branch simulation in archive 327.

Criterii de acceptare:

- mai multe task-uri rulează efectiv în paralel;
- fără corupere a Channel sau runtime;
- panic-ul unui task nu afectează pool-ul;
- shutdown-ul eliberează toate resursele;
- testele relevante trec pe platformele suportate.

## v2.5 — UI Runtime (etapă separată)

Scop: reguli pentru UI thread și bridge între UI și logică.

Direcție propusă:

- un singur UI owner thread per proces/instanță WASM;
- apelurile `ui.*` din alt task produc o eroare precum `task.ui.wrong_thread`;
- workers nu apelează direct natives de randare/widget;
- Channel bridge pentru evenimente/stare UI ↔ logică;
- integrare cu suspendare/reluare VM în WASM (Asyncify și constrângerile browser threading);
- prototip în FLEditor: input UI → Channel → FlatL și actualizări înapoi.

Nu intră aici un toolkit UI complet, layout engine sau binding la React.

## v3.0 — Event-driven Task Dispatch & Host Event Sources (implementation starting)

Scop: asocierea unui block FlatL cu un event source prin `task.spawnFor()`, astfel încât fiecare eveniment să poată crea o execuție FlatL nouă, fără polling și fără a lega Task runtime de un anumit transport.

- [x] Definește primul contract runtime generic: `(sourceId, sourceKind, eventName)` și ownership prin deep-copy în cozi bounded (arhiva 359).
- [x] Implementează brokerul, dispatch-ul automat în scheduler și API-ul C pentru handler persistent (arhivele 359–363).
- [x] Expune `task.spawnFor(sourceId, sourceKind, eventName, #handler, ...args)` și `task.stopFor(subscriptionId)` în FlatL (arhiva 364).
- [x] Definește și implementează în API-ul C modurile `parallel` (implicit) și `serial`, cu FIFO și cel mult un handler activ pentru abonările seriale (arhiva 365).
- [x] Expune selectarea modului în native-ul FlatL (`task.spawnForMode`) și implementează `maxActive` prin `task.spawnForLimit` (arhiva 367).
- [ ] Implementează coada bounded configurabilă și overflow/backpressure.
- [ ] Definește failure isolation, panic, cancellation, source close și runtime shutdown.
- [ ] Implementează dispatch generic folosind un event source intern de test.
- [ ] Integrează un prim event source nativ/socket după alegerea backend-ului de event loop.
- [ ] Proiectează sesiunea persistentă FLEditor WASM; runner-ul actual `flat_runtime_run_scheduled()` este one-shot și distruge runtime-ul la final.
- [ ] Integrează browser WebSocket/SSE/timer și UI events după stabilirea capabilităților și a UI bridge-ului.

Capabilitățile trebuie raportate explicit per platformă: TCP/UDP raw sunt disponibile numai pe backend-uri native; browser WASM poate expune WebSocket, SSE, Fetch completion, timer și UI events prin API-urile browserului. Nu se emulează raw TCP/UDP în browser.

Contractul conceptual stabilit pentru `task.spawnFor()` este `task.spawnFor(sourceId, sourceKind, eventName, #handler, arg1, ...)`: `sourceId` este NUMBER, iar `sourceKind` este explicit. Toate transporturile din `sockets` folosesc același kind `'socket'`; WebSocket/TCP/UDP rămân detalii ale adaptorului sockets. Nu introducem obiecte sau resurse OO. Ordinea și criteriile detaliate, inclusiv testarea exclusiv prin `bin/run_tests` și `test/cases/`, sunt în [66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md](66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md). Implementarea a început cu infrastructura generică runtime de înregistrare/livrare a evenimentelor; arhiva 364 expune deja API-ul FlatL `spawnFor`/`stopFor`. Semantica existentă `task.spawn`, `task.wait` și `task.result` rămâne neschimbată.

## Ordine tehnică de lucru

1. Audit înainte de cod.
2. Mini-spec pentru ownership, lifecycle, yield/wait, panic și erori.
3. Teste în `test/cases/` prin `bin/run_tests`.
4. Implementare incrementală, fără amestecarea schedulerului cooperativ cu pthread.
5. Diagnostic structurat pentru stări interne.
6. Teste negative și cleanup/fault paths.
7. Build, suite relevante, apoi regresie completă.
8. Actualizare documentație în același commit cu schimbarea.

Estimările din planul original sunt orientative și nu reprezintă angajamente calendaristice.

## Runtime readiness checkpoint — archive 262

The transversal audit has now covered the previously identified process globals and several hidden function-local caches. Environment/path staging snapshot operations, libcurl first-use, Windows QPC initialization, math-mdim debug initialization, native signature fallback text, WASM module-list formatting, and Windows temp-script sequencing have been made concurrency-safe at their respective boundaries. See [03_RUNTIME_AUDIT.md](03_RUNTIME_AUDIT.md) for the current ownership matrix and limitations.

This checkpoint is **not** a declaration of general thread safety. Before persistent tasks/scheduler work, still define the WASM bridge's instance model, keep host process environment immutable during VM runs, audit parser/linker shared state and plugin-owned globals, and specify VM persistence/cleanup semantics. The next engineering step should be a focused parser/linker audit and an explicit runtime host configuration object design, not a pthread worker pool.

## Runtime readiness checkpoint — archive 263

Parser/linker/compiler source paths have been audited for shared mutable state. Parser/linker workspaces are invocation-local; the larger import graph/module workspaces are now heap-owned per link call to avoid large worker-thread stack frames. FlatL syntax classification is ASCII-defined and no longer depends on process locale. A new `FlatHostConfig` can be independently initialized or captured from legacy staging and passed through `FlatVmOptions`; the VM snapshots it at run start. Existing callers that omit it retain legacy behavior.

Remaining constraints before scheduler design: relative paths still depend on a stable process working directory; source files must not be externally modified during linking; WASM remains a single-instance bridge with fixed compile paths and singleton result state; native plugins can have their own globals; process environment reads and process-wide services remain process-owned. The next step is to define the runtime-instance lifecycle and WASM/host ownership contract, then perform a final integration audit. Do not start the pthread worker pool yet.

## Runtime lifecycle checkpoint — archive 264

An opaque `FlatRuntime` now owns an immutable deep copy of `FlatHostConfig` and provides a run boundary that supplies this configuration to each VM. Runtime destruction is rejected while calls are active; callers must externally synchronize the start of new calls against destruction. VM state remains per invocation and is not yet persistent across yield/resume. The next step is a runtime resource ownership audit and explicit lifecycle/error semantics before introducing persistent VM/task state. Do not add a worker pool yet.

## Runtime resource ownership checkpoint — archive 265

The `FlatRuntime` resource audit is complete. `FlatRuntime` owns the immutable host configuration snapshot; mutable execution resources (VCX, executor, CSV/DOM/HTTP/IO/file/pools, RNG/date and VM env/path snapshots) remain per `VmState` invocation. Native plugin availability, loaded libraries, logger, locale, libcurl global initialization, and fallback memory-stream registry remain process-owned. Bytecode and VM output buffers remain caller-owned. `flvm[17]` now proves that a real VM execution error tears down invocation resources and that the same runtime can execute successfully again afterward.

The next step is to specify the persistent VM/task boundary before implementation: distinguish a reusable runtime from a persistent VM instance, define VM states and ownership of bytecode/options, specify cooperative yield points and resume invariants, and define panic/cancel/destroy behavior. Do not add pthread workers or Channels until the single-thread cooperative lifecycle is specified and tested.

## Persistent VM/task lifecycle specification — archive 266

The normative contract is now in `doc_src/TASK_RUNTIME_MODEL.md`. `FlatRuntime`, `FlatTask`, and `FlatVm` have separate roles. Task lifecycle states and transitions are fixed; cooperative yield is permitted only at completed bytecode-instruction boundaries; resume continues at the saved next IP; bytecode and scalar options are VM-owned; output pointers are never retained across yields; panic/failure/cancellation cleanup is task-local; and `task.wait` is scheduler-level rather than an OS blocking wait.

Archive 266 is intentionally a specification checkpoint, not a feature implementation. The next code milestone is to move the continuation state out of the stack-local `flat_vm_run_opts()` frame into a heap-stable opaque `FlatVm`, refactor the opcode loop to support bounded stepping, and preserve `flat_vm_run_opts()` as a run-to-completion wrapper. Do not expose `FlatTask` natives or add Channels/pthreads until bytecode ownership, resume equivalence, call/loop/executor/panic continuation, and cleanup tests pass.


## FlatVm implementation checkpoint — archive 267

An opaque `FlatVm` ownership handle is now implemented. It snapshots bytecode, scalar options, and host configuration at creation and provides a one-shot run-to-completion API with a value result. This validates ownership boundaries and removes caller-lifetime dependencies for these inputs. It does **not** yet move `VmState` or the instruction pointer out of `flat_vm_run_opts()` and does not provide yield/resume. The next milestone remains continuation-state extraction and bounded stepping; task scheduling remains blocked on that work.


## VM continuation implementation checkpoint — archive 268

`VmState` is now heap-allocated at a stable address during each `flat_vm_run_opts()` invocation, preventing its address from changing after VCX/executor pointers are bound into it. This is an intermediate ownership improvement only: IP, guard scratch arrays, and the opcode loop remain invocation-local, and teardown still occurs before returning. The next step is to move all continuation state into the persistent `FlatVm` handle and introduce bounded stepping/yield/resume.


## VM continuation ownership checkpoint — archive 269

The invocation's instruction pointer, entry-block index, and guard scratch arrays now live in `VmState` rather than as independent locals in `flat_vm_run_opts()`. Step/jump counters and call/loop frames were already part of `VmState`. This consolidates the interpreter continuation data model and removes the unused borrowed `FlatVmOptions *` field from `VmState`. It is still a per-invocation state object: `flat_vm_run_opts()` allocates it, initializes all resources, runs to terminal state, tears it down, and frees it. The next structural step is to make the opaque `FlatVm` own this initialized state across calls; no stepping/yield/resume is available yet.


## FlatVm lifecycle outcomes — archive 270

The public `FlatVmState` now distinguishes successful completion (`FLAT_VM_COMPLETED`) from execution failure (`FLAT_VM_FAILED`), and `flat_vm_is_terminal()` provides a common terminal-state check. `FLAT_VM_TERMINAL` remains a compatibility alias for successful completion. This is an API/lifecycle clarification only; persistent VM continuation and bounded stepping remain the next implementation milestone.

## FlatVm initialized-state ownership — archive 272

`FlatVm` now creates and owns the initialized `VmState` at `flat_vm_create()`. The state remains at a stable heap address through the READY lifecycle; `flat_vm_execute()` consumes that owned state, and `flat_vm_destroy()` releases it. A READY VM destroyed without execution tears down initialized runtime resources exactly once. The compatibility `flat_vm_run_opts()` uses the same internal state create/execute/destroy bridge, preserving its run-to-completion API. This is persistent ownership, not yet persistent execution: terminal execution tears down resources and there is still no step budget, `YIELDED`, or resume API.

Archive 272 validation: `make all -j2` PASS; `make docs` PASS (46 sections); `flvm[1-17]` PASS in the combined run and `flvm[18]` PASS separately; `func[1-37]` PASS (31 discovered cases); `vcx` started but timed out after 6 cases, so the suite is not declared PASS. The full default suite (1153 discovered tests) was not run.


## F0.6 — Persistent VM stepping (archive 273)

- [x] Add `flat_vm_step()` with an instruction budget and `FLAT_VM_YIELDED`.
- [x] Yield only between completed opcode dispatches; preserve the VM's complete heap-owned state for resume.
- [x] Preserve run-to-completion compatibility APIs.
- [x] Add a basic one-opcode-budget resume test.
- [ ] Expand equivalence coverage to calls, loops, executor scopes, panic handlers, and observable side effects before implementing scheduler/task abstractions.


## F0.6 — control-flow resume coverage (archive 274)

Added `test/cases/flvm/020_vm_stepping_control_flow`. The test compiles one program that combines nested block calls, a `for` loop, a `foreach` loop, nested unique executor scopes with `func:callVM 1`, and a jump-limit panic recovered by `#panic.any`. It runs the same bytecode once through `flat_vm_run_opts()` and once through repeated `flat_vm_step()` calls with rotating budgets of 1–3 opcodes. It checks that both executions complete with the same exit code and termination, and that the stepped execution yielded at least once. The program also checks loop results and nested function output before entering the recovered-panic path.

This closes the first control-flow continuation coverage milestone. It does not establish full output-side-effect equivalence, arbitrary native-call preemption, or task/scheduler readiness. Caller-owned output pointer lifetime across yields remains a separate acceptance test.

## Persistent FlatVm stepping checkpoint — archive 275

The opaque `FlatVm` now supports cooperative instruction-budget stepping and resume. Archive 275 strengthens the regression boundary: `flvm[20]` compares captured stdout byte-for-byte between the run-to-completion interpreter and stepped execution over nested calls, loops, executor scopes, and panic recovery. `flvm[21]` verifies logical `FAIL`, unhandled panic, terminal-step rejection, and destruction immediately after yield. The step budget remains distinct from the cumulative `max_steps` limit, and a native call is still non-preemptible.

The VM stepping contract is sufficiently covered to begin designing the `FlatTask` ownership/lifecycle API, but this checkpoint does not implement tasks or a scheduler. Before that implementation, define task ID allocation, runtime registry ownership, scheduling quantum/result propagation, panic isolation, wait dependency handling, and runtime-destroy behavior. Keep pthread workers and Channels out of the first cooperative task milestone.


## Cooperative task runtime checkpoint — archive 276

The first C-level task/scheduler layer is implemented in `include/flat_task.h` and `src/common/flat_runtime.c`. `FlatRuntime` owns task records; each task owns a persistent `FlatVm`, a monotonic runtime-local ID, lifecycle state, and terminal result. Tasks are explicitly started from `CREATED` to `RUNNABLE`. The scheduler is synchronous, single-threaded, and round-robins runnable tasks by ID, calling `flat_vm_step()` with a caller-supplied instruction quantum. Yielded tasks become runnable again; completed and failed tasks become terminal independently.

The host must destroy task records before destroying the runtime. Task IDs are not reused. Task registry/scheduler APIs are confined to the scheduler-driving host thread. This checkpoint does not implement `WAITING`/wakeup, cancellation, task natives (`task.spawn` / `task.wait`), Channels, or pthread workers.


### Cooperative tasks — archive 277

C-level wait/wakeup and safe-point cancellation are now available. Waiters resume when their target completes, fails, or is cancelled; targets cannot be destroyed while dependants are waiting. Cancellation is accepted only between scheduler turns for CREATED/RUNNABLE/WAITING tasks. Waiting-cycle detection, FlatL task natives, Channels, and worker threads remain future work.


### FlatL task natives — archive 279

The language-level task surface is available through `use native task`: `task.spawn(#block, ...)`, `task.wait(taskId)`, and `task.state(taskId)`. Spawn starts a child VM at a named block in the same bytecode and binds positional values to that block's declared parameter names. Scalars, strings, LISTs, and OBJECTs are deep-copied into the child's private VM pools; file handles are rejected. `.fb` v14 adds BPAR metadata for block parameter names, while the loader remains compatible with v3–v13. Wait is cooperative: it records a dependency, completes the native instruction, and yields the current task without blocking the scheduler thread. State query exposes the numeric lifecycle enum. Next work should define explicit Channel handle transfer and review wait-cycle detection; do not add pthread workers until the cooperative semantics and shared-data ownership are stable.


### Runtime Channels — archive 280

The C-level Channel foundation is implemented in `include/flat_channel.h` and `src/common/flat_channel.c`. `FlatRuntime` owns the Channel registry and monotone numeric IDs. Each Channel owns independent string/collection pools; `set` and `var` deep-copy supported values across VM pools, while file handles are rejected. C1 operations are serialized by a per-Channel C11 atomic gate. C2 transactions use a deep snapshot and nonzero task-ID ownership; `unlock` commits and `revert` restores the snapshot while keeping the logical lock. Non-owner access returns busy. A task's open Channel transactions are automatically rolled back and unlocked on completion, failure, cancellation, or destruction.

Archive 281 exposes `channel.create/set/var/lock/unlock/revert/destroy`. Channel IDs are ordinary NUMBER values and can be passed through `task.spawn`. The scheduler prioritizes runnable transaction owners until they release their locks; `task.wait()` is rejected while the current task owns a transaction. `channel.destroy()` is explicit and is not reference-counted. No pthread/VM thread-safety claim is made; the future worker-pool milestone must audit/replace the cooperative atomic gate as appropriate.

## Channel/task lifecycle checkpoint — archive 282

Archive 282 closes three cooperative-runtime gaps: the C task wait graph rejects a new edge that would create a cycle; direct numeric Channel IDs passed through `task.spawn()` are held as task references until terminal cleanup; and the existing `--show-channel-log` category now receives structured Channel operation events. The handle-lifetime rule is intentionally conservative because Channel IDs remain ordinary NUMBER values: a direct numeric spawn argument equal to a live Channel ID is treated as a handle. Nested LIST/OBJECT contents are not scanned. Non-owner transaction waiting and pthread worker safety remain future work.

### Cooperative contention and task results — archive 283

Channel transaction contention is now scheduler-aware for FlatL task natives. A contending `channel.lock`, `channel.set`, or `channel.var` suspends the task and retries the same native instruction after the transaction is released. The task keeps a Channel reference while waiting. `task.result(taskId)` exposes a terminal task execution summary as an OBJECT, and `flvm[29]` / `flvm[30]` cover contention and bounded runtime stress. The next milestone should audit remaining scheduler edge cases and expand regression coverage before any pthread worker pool is attempted.


## Cooperative scheduler correctness checkpoint — archive 284

- [x] Confirmat contractul distinct `yield completed` versus `retry pending`: task.wait avansează după native; Channel contention păstrează IP-ul pe instrucțiunea care trebuie reîncercată.
- [x] Confirmată re-verificarea lock-ului la înregistrarea waiter-ului, pentru a acoperi unlock-ul intervenit între busy și wait registration.
- [x] Confirmată păstrarea referinței Channel pe durata WAITING și eliberarea ei numai la cleanup terminal.
- [x] Extins `flvm[29]` pentru a verifica wakeup/retry după cancellation și failure a owner-ului, pe lângă unlock normal.
- [x] Rulate `flvm[29]` și `flvm[30]` individual; ambele PASS.

**Următorul pas:** audit focalizat al interacțiunii dintre wait graph, Channel references și task destruction; apoi regresie mai largă. Nu începe P1/pthreads.


## Cooperative lifecycle checkpoint — archive 285

- [x] Confirmed task destroy rejects targets with incoming wait dependencies.
- [x] Confirmed WAITING tasks must be cancelled before destroy and cancellation clears their outgoing dependency.
- [x] Confirmed Channel waiter references survive wakeup/transition to RUNNABLE and are released on cancellation/terminal cleanup.
- [x] Extended `flvm[29]` with owner-destroy, waiter-cancel, wake-before-retry, and Channel-destroy ordering checks.
- [x] Kept runtime implementation unchanged because the audited guards/cleanup paths satisfy these cooperative cases.

**Next:** continue the wait-graph and resource-lifetime audit across task cancellation, owner terminal cleanup, Channel destruction, and runtime destruction; then run a broader regression set. Do not start pthread workers until host-thread API confinement is replaced by an explicit synchronization design.


## Cooperative multi-Channel suspension guard — archive 286

- [x] Identified that a task holding a transaction on Channel A could otherwise enter WAITING after contention on Channel B.
- [x] Rejected Channel `lock` contention for a task that already owns any Channel transaction.
- [x] Applied the same guard to the shared retry-registration path used by contended `channel.set` and `channel.var`.
- [x] Added regression coverage for all three operations; each task fails rather than suspending, and terminal cleanup releases the transaction it held on Channel A.
- [x] Documented the invariant in `plans/01_DECISIONS.md`, this roadmap, the runtime audit, implementation status, and `TASK_RUNTIME_MODEL.md`.

**Validation:** `make all -j2` PASS; `flvm[29]` PASS with the three new multi-Channel cases. Broader regression results are recorded in `04_IMPLEMENTATION_STATUS.md`.

**Next:** audit the remaining task wait graph and Channel wakeup cases with multiple Channels and multiple waiters, then inspect runtime teardown and cleanup ordering. Keep pthread/worker-pool work blocked until the task registry, scheduler, VM/native state, and process services have an explicit cross-thread ownership/synchronization design.


## Cooperative multi-Channel wait graph checkpoint — archive 287

- [x] Verify one owner can hold transactions on two distinct Channels.
- [x] Verify a waiter on Channel A wakes on A's commit while a waiter on Channel B remains tied to the same owner until B is aborted during owner terminal cleanup.
- [x] Verify both waiters become RUNNABLE after the owner completes and independently retry/complete.
- [x] Repair the archive-286 no-suspend regression setup: after Channel 1 had been destroyed, the old test still attempted to lock Channel 1 and therefore failed before reaching the intended contention. The test now uses the actual live Channel IDs (3 and 4), so it proves lock ownership on Channel 3 before contending on Channel 4.
- [x] Keep the regression in `flvm[29]` and the existing `bin/run_tests` framework.

**Next:** audit chained task.wait + Channel-owner dependencies and task-target terminal wakeup ordering. Keep pthread workers blocked until the complete scheduler/task/Channel registry protocol is redesigned for concurrent host callers.


## Cooperative chained wait graph checkpoint — archive 288

- [x] Verify a Channel waiter can be the target of a separate `task.wait()` dependency.
- [x] Verify another task can wait directly for the transaction owner at the same time.
- [x] Verify Channel unlock wakes only the Channel waiter, leaving both `task.wait()` dependants WAITING.
- [x] Verify completion of the Channel waiter wakes its dependent, without waking the task waiting directly for the owner.
- [x] Verify owner completion later wakes the independent direct waiter.
- [x] Record why a mixed cycle through an active Channel owner is excluded by the existing no-suspend-while-owning-transaction invariant; do not overstate this as general deadlock freedom.
- [x] Keep the regression in `flvm[29]` and the existing `bin/run_tests` framework; runtime implementation unchanged.

**Next:** audit cancellation/failure at each point in a chained dependency (`owner`, Channel waiter, and downstream task waiter), then verify complete runtime teardown after all edges and Channel references have been cleared. Keep pthread workers blocked.

## Cooperative chained cancellation/failure checkpoint — archive 289

- [x] Verify cancellation of a Channel transaction owner wakes the Channel waiter and direct `task.wait()` dependants independently.
- [x] Verify a task waiting on a Channel waiter is woken when that intermediate waiter is cancelled.
- [x] Verify wakeup is not transitive: the dependent remains subject to its own next operation and may contend on the still-locked Channel until the owner releases it.
- [x] Verify a Channel waiter that wakes, retries its lock successfully, and then fails still wakes its downstream `task.wait()` dependent through terminal cleanup.
- [x] Keep the tests in `flvm[29]` and the existing `bin/run_tests` framework; runtime implementation unchanged.
- [x] Destroy all tasks in the new chains before `flat_runtime_destroy()` and verify teardown succeeds.

**Validation:** `flvm[23]`–`flvm[30]` PASS in individual runs; `native` 22/22 PASS; `native_use` 6/6 PASS; `make all -j2` PASS; `make docs` PASS (49 sections). Full default suite (1165 discovered tests) not run. No pthread/thread-safety claim.

**Next:** audit runtime teardown and resource cleanup with unresolved WAITING/RUNNABLE tasks, retained Channel references, and invalid destroy ordering. Keep pthread workers blocked.


## Cooperative runtime teardown checkpoint — archive 290

- [x] Verify `flat_runtime_destroy()` rejects a runtime with a CREATED task and registered Channel.
- [x] Verify a RUNNABLE task holding an active Channel transaction prevents runtime destruction; task cancellation rolls back the transaction before task/Channel removal.
- [x] Verify a WAITING Channel waiter prevents task/runtime destruction and keeps the Channel pinned.
- [x] Verify owner cancellation wakes the waiter but does not remove its task record or Channel reference; runtime and Channel destruction remain rejected until the waiter is cancelled/destroyed.
- [x] Verify terminal task records still keep the runtime alive until explicit `flat_runtime_task_destroy()`.
- [x] Verify successful teardown order: task cancellation/terminal cleanup → task record destruction → Channel destruction → runtime destruction.
- [x] Recreate a fresh runtime and verify task/Channel IDs and registries start independently.
- [x] Keep all regression coverage in the existing `bin/run_tests` framework (`flvm[29]`); no Python test runner or standalone test framework.

**Audit conclusion:** no runtime implementation change was needed. Existing counters and ownership guards enforce the explicit teardown contract in the tested cooperative cases. `flat_runtime_destroy()` does not force-cancel tasks or destroy Channels. The host must prevent new API calls from starting concurrently with destroy; this remains outside the supported thread-safety contract.

**Next:** perform a final cooperative-runtime readiness review: enumerate process-owned services still shared by VM invocations, classify which state can be per-worker versus process-wide, and write the worker-pool synchronization/ownership design before implementing pthread workers. Do not start pthread implementation in this checkpoint.


## Worker-pool architecture specification checkpoint — archive 291

- [x] Reinspect the archive-290 source rather than treating earlier chat summaries as proof.
- [x] Classify runtime/task/VM/Channel ownership and identify which current structures are not protected by a complete cross-thread protocol.
- [x] Specify worker ownership, queue/dispatch, wakeup races, cancellation safe points, Channel lock ordering, native/plugin policy, output behavior, shutdown and platform fallback in `plans/06_WORKER_POOL_SPEC.md`.
- [x] Record the concrete unsynchronized mutable HTTP multipart sequence in `src/lib/mod_http.c` as a pre-worker blocker.
- [ ] Complete the static mutable-state audit for every embedded native module and supported optional plugin.
- [ ] Resolve worker-mode cancellation API semantics and drain/cancel shutdown API before coding.
- [ ] Implement and test the runtime scheduler mutex/queue/worker ownership protocol.
- [ ] Add deterministic multi-worker race tests and sanitizer validation.

**Conclusion:** archive 291 is specification-only. It does not add pthread, change task API behavior, claim thread safety, or mark v2.0 complete. The current `FlatRuntime` atomic gate and per-Channel atomic gate protect selected critical sections only; task registry/state/wakeup/scheduler operations are not yet a complete concurrent protocol.

**Next:** continue the pre-implementation audit by enumerating mutable static state across all embedded native modules and optional plugin entry points, then decide whether unknown plugins are serialized per module or rejected in worker mode. Fix the confirmed HTTP multipart sequence race before any concurrent-native test is treated as safe.


## Native module thread-safety audit checkpoint — archive 292

- [x] Inventory mutable file-scope state in embedded native modules and built-in optional plugin entry points.
- [x] Classify native handler state as VM/context-owned, process-owned, runtime-shared, or externally owned.
- [x] Audit process-wide native registry/plugin host, environment staging, path default, locale, logger, memory-stream fallback, timer initialization, HTTP/curl initialization, RNG ownership and WASM bridge state.
- [x] Fix the HTTP multipart sequence race using a process-wide atomic sequence allocator.
- [x] Add `flvm[31]`, a pthread regression that concurrently allocates 40,000 HTTP boundary sequence values and verifies uniqueness/completeness.
- [x] Run the actual HTTP multipart cases `http[28-32]` after the refactor.
- [x] Record worker-mode plugin capability semantics: `THREAD_SAFE`, `SERIALIZED`, `UNSUPPORTED`; unknown third-party plugins default to `UNSUPPORTED` until explicitly declared.
- [ ] Verify external dependency thread-safety for Lexbor, PCRE2, libcurl and supported platform C runtimes.
- [ ] Implement plugin capability metadata and worker-mode enforcement.
- [ ] Add concurrent complete-VM tests after the worker scheduler is implemented.
- [ ] Run ThreadSanitizer and AddressSanitizer/UndefinedBehaviorSanitizer builds.

**Conclusion:** archive 292 removes one confirmed native-side race and documents the mutable process-owned state. It does not make the runtime scheduler, task APIs, Channel registry, wait graph, cancellation or teardown thread-safe. Worker implementation remains blocked.

**Next:** settle the exact public plugin capability declaration and host lifecycle/freeze API, then design the synchronization boundary for `task`/`channel` native bridges. Do not add pthread workers until the scheduler and runtime lifetime protocol are implemented and tested.


## External dependency concurrency audit checkpoint — archive 293

- [x] Review bundled PCRE2 10.49 configuration and compare FlatL per-call object ownership with upstream multithreading guarantees.
- [x] Review bundled Lexbor 3.0.0 ownership and global allocator setup; classify DOM as `PENDING_THREAD_SAFETY_VALIDATION` with `SERIALIZED` as the preferred fallback if independent concurrency cannot be certified.
- [x] Review libcurl easy-handle ownership, global initialization, signal behavior and resolver caveats.
- [x] Add `flat_http_prepare()` for host-side libcurl initialization before worker creation (WASM no-op).
- [x] Set `CURLOPT_NOSIGNAL=1L` on every native easy handle.
- [x] Document deployment checks for `CURL_VERSION_THREADSAFE`, resolver backend, and system-library variants.
- [ ] Add plugin capability metadata/enforcement and finalize worker output serialization policy.
- [ ] Settle public cancellation-request and shutdown/drain API semantics.
- [ ] Implement scheduler mutex/queue/worker ownership and task dispatch token.
- [ ] Add complete-VM concurrency tests for independent PCRE2, DOM and HTTP operations.
- [ ] Validate supported OS/C runtime and system dependency matrix under sanitizers.

**Conclusion:** archive 293 hardens HTTP worker preflight and narrows external dependency uncertainty. PCRE2 is a strong candidate under the bundled no-JIT build; libcurl is conditionally compatible when preinitialized and configured as documented; Lexbor's status is pending validation, not unsupported. Archive 294 records a process-wide serialized DOM fallback if independent-context concurrency cannot be certified. This is not permission to start pthread workers: scheduler/task/Channel synchronization remains the primary blocker.

**Next:** settle cancellation-request and shutdown semantics plus plugin capability metadata, then design the platform thread abstraction and runtime lock/lifetime protocol. Keep actual worker creation blocked until those contracts are implemented and tested.


## Lexbor worker-mode classification checkpoint — archive 294

- [x] Replace the ambiguous “DOM disabled/not certified” wording with the explicit audit status `PENDING_THREAD_SAFETY_VALIDATION` (not a runtime capability).
- [x] Preserve `THREAD_SAFE`, `SERIALIZED`, and `UNSUPPORTED` as the only eventual capability values.
- [x] Record `SERIALIZED` as the preferred fallback if independent per-VM Lexbor use cannot be certified.
- [x] Include Lexbor-backed document destruction in the serialization boundary; a handler-only gate would miss `lxb_html_document_destroy()` called from `flat_dom_runtime_destroy()` during VM teardown.
- [ ] Add deterministic concurrent complete-VM DOM tests for bundled Lexbor and each supported system-Lexbor build.
- [ ] Run DOM concurrency tests under ThreadSanitizer and AddressSanitizer/UndefinedBehaviorSanitizer.
- [ ] Decide `THREAD_SAFE` versus `SERIALIZED` from test results and dependency/source guarantees; reserve `UNSUPPORTED` for a demonstrated uncontainable constraint.

**Conclusion:** archive 294 is a documentation and architecture-decision checkpoint only. It does not add a DOM mutex, enable DOM in worker mode, or claim Lexbor thread safety. If the concurrent tests cannot establish safe independent-context use, the implementation fallback is one process-wide DOM gate around every Lexbor operation, including VM/DOM teardown.

**Next:** settle cancellation-request and drain/cancel shutdown contracts plus plugin capability metadata, then implement the runtime synchronization/lifetime protocol. DOM remains pending; do not start pthread workers yet.


## Lexbor independent-context concurrency checkpoint — archive 295

- [x] Add a pthread regression using the bundled Lexbor 3.0.0 amalgamation used by `mod_dom.c`.
- [x] Exercise independent document creation, HTML parsing, CSS parser/selector creation and lookup, attribute mutation/readback, HTML serialization, and document/parser/selector destruction.
- [x] Run eight concurrent threads for 2,000 document lifecycles.
- [x] Run the focused test under ThreadSanitizer and AddressSanitizer/UndefinedBehaviorSanitizer.
- [x] Re-run existing FlatL DOM integration regressions.
- [ ] Run equivalent tests against each supported system-Lexbor build; no system Lexbor package was available in this validation environment.
- [ ] Run complete-VM DOM concurrency tests after the worker scheduler and runtime lifetime protocol are implemented.
- [ ] Decide `THREAD_SAFE` versus `SERIALIZED` from complete-VM, build-matrix and sanitizer evidence.

**Conclusion:** bundled Lexbor's independent document/parser/selector contexts passed the focused pthread stress test and both sanitizer configurations. This supports, but does not complete, the `THREAD_SAFE` qualification. The test directly exercises Lexbor rather than concurrent FlatL VMs; scheduler, runtime, native bridge, and VM teardown concurrency remain untested. Keep DOM `PENDING_THREAD_SAFETY_VALIDATION` and retain `SERIALIZED` as the fallback.

**Next:** continue resolving the pre-worker contracts (plugin capability metadata, cancellation-request API, shutdown drain/cancel modes, and runtime/task/Channel synchronization). Do not start worker creation until those contracts are implemented. Complete-VM DOM testing belongs after that scheduler milestone.

## Cancellation and shutdown contract checkpoint — archive 296

- [x] Separate cancellation request, worker-owned cancellation execution, and terminal `CANCELLED` publication.
- [x] Define safe-boundary behavior: a running VM is never cancelled or destroyed by the requesting thread; cancellation waits until `flat_vm_step()` returns at the next scheduler-visible safe boundary, normally the configured quantum boundary.
- [x] Define cancellation cleanup order across Channel rollback, outgoing wait-edge removal, Channel-reference release, VM cleanup, terminal publication and dependent wakeup.
- [x] Define DRAIN and CANCEL pool lifecycle modes, including CREATED-task behavior, new-submission rejection, unresolved WAITING detection, escalation and worker join.
- [x] Record a future worker acceptance matrix for request races, cancellation cleanup, DRAIN/CANCEL, join/destroy and sanitizer stress.
- [x] Preserve the current cooperative API unchanged; no asynchronous cancellation API or pthread implementation is introduced.

**Archive 296 result:** specification-only milestone. The existing `flvm[23]` and `flvm[29]` regressions cover cooperative cancellation and cleanup; selected regressions are rerun for this checkpoint. Future implementation must add real worker tests for the matrix in `09_CANCELLATION_SHUTDOWN_SPEC.md`.

**Next:** settle plugin capability metadata and enforcement (`THREAD_SAFE`, `SERIALIZED`, `UNSUPPORTED`, with unknown plugins denied by default), then design the scheduler mutex/condition-variable and task dispatch ownership protocol. Only after those contracts are implemented should pthread workers be created. Complete-VM Lexbor testing remains a post-scheduler gate.


## Native module capability metadata checkpoint — archive 297

- [x] Add explicit module capability enum: `THREAD_SAFE`, `SERIALIZED`, `UNSUPPORTED`, plus audit-only `PENDING_THREAD_SAFETY_VALIDATION`.
- [x] Add conservative built-in module defaults, including `dom` pending→serialized and `task`/`channel` unsupported.
- [x] Preserve the existing plugin initializer ABI and add the optional `flat_native_plugin_thread_capability()` symbol.
- [x] Mark bundled optional plugin shared objects explicitly; legacy external plugins without metadata default to `UNSUPPORTED`.
- [x] Add metadata freeze API and worker preflight that rejects unsupported modules and returns the effective execution policy.
- [x] Add `flvm[34]` for policy mapping, unknown-module rejection, capability freeze and concurrent metadata reads.
- [ ] Implement per-module mutex gates for `SERIALIZED` modules and integrate policy preflight into the worker dispatcher.
- [ ] Cover all Lexbor calls including `flat_dom_runtime_destroy()` with the DOM gate if DOM remains serialized.
- [ ] Run complete-VM concurrency tests for each built-in module/dependency before upgrading any pending or conditional classification.

**Archive 297 result:** capability metadata and worker-admission preflight are implemented, but there is still no worker pool. The preflight returns the effective policy; it does not yet serialize handler execution. The next milestone should implement the platform synchronization abstraction and module gates together with the worker dispatcher, rather than adding a spinlock around potentially blocking native handlers.

## Native synchronization and invocation gates — archive 298

- [x] Add `FlatMutex` platform abstraction: POSIX pthread mutex, Windows SRWLOCK, single-thread Emscripten no-op.
- [x] Add independent process-wide invocation gates per canonical native module.
- [x] Integrate effective `SERIALIZED`/`PENDING` policy at the common `flat_native_invoke()` boundary; keep `THREAD_SAFE` calls ungated.
- [x] Preserve cooperative compatibility: `UNSUPPORTED` modules are still callable in the current cooperative runtime and remain rejected by worker preflight.
- [x] Protect Lexbor-backed DOM destruction with the same gate as DOM native handlers.
- [x] Add `flvm[36]` for serialized exclusion, independent module gates, and DOM teardown protection.
- [ ] Add complete-VM concurrent DOM tests after scheduler/VM lifetime synchronization; keep DOM pending until then.
- [ ] Implement worker admission enforcement at the scheduler boundary, including preflight of all natives reachable by a task.
- [ ] Implement scheduler mutex/condition variables, ready queue, worker ownership and wake-pending protocol.
- [ ] Implement cancellation request/safe-point cleanup, DRAIN/CANCEL shutdown, worker join and runtime teardown.
- [ ] Validate Windows and Emscripten pthread builds and run sanitizer stress on complete VMs.

**Archive 298 result:** `SERIALIZED` is now enforced by per-module mutex gates at native invocation, and DOM teardown shares the DOM gate. This is not a worker pool and does not certify all `THREAD_SAFE` declarations. `UNSUPPORTED` remains a worker admission restriction, not a restriction on the existing cooperative runtime.

**Next:** implement the worker admission boundary and scheduler synchronization protocol. Do not create workers until task/VM ownership, cancellation and shutdown are implemented. The native invocation gates are now active, but the worker scheduler still has to perform worker-policy preflight before dispatch.

## Scheduler synchronization foundation checkpoint — archive 299

- [x] Extend `flat_sync.h` with mutex init/destroy, condition variable wait/signal/broadcast, and thread create/join abstractions for POSIX and Windows; provide explicit unsupported blocking/thread behavior for single-thread Emscripten.
- [x] Add a dynamically growing MPMC ready queue of task IDs with predicate-loop pop, close/broadcast, and drain-after-close behavior.
- [x] Add a dispatch ownership state machine with `queued`, `worker_owned`, `wake_pending`, and monotonically advancing dispatch tokens.
- [x] Verify wakeup while a worker owns the VM is deferred and materialized as exactly one requeue on release.
- [x] Verify stale worker tokens cannot release a later ownership claim.
- [x] Add `flvm[37]` to the existing `bin/run_tests` framework; no Python test runner.
- [ ] Integrate a real scheduler mutex into all task registry/state/wait-graph operations.
- [ ] Add dispatch ownership to runtime task records and connect queue publication/pop to task transitions.
- [ ] Implement worker-owned cancellation request, DRAIN/CANCEL, join, and runtime teardown.
- [ ] Convert Channel registry/Channel internal synchronization to the documented lock protocol.
- [ ] Add complete-VM multi-worker stress and sanitizer coverage.

**Conclusion:** archive 299 is a synchronization foundation, not a worker-pool implementation. The MPMC queue and dispatch state machine are independently tested, but they are not connected to `FlatRuntime`. The existing atomic runtime gate and cooperative task API remain unchanged; no general runtime thread safety is claimed.

**Next:** integrate the scheduler mutex and dispatch state into `FlatRuntime` in a separate, carefully audited change. `flat_vm_step()` and native handlers must remain outside the scheduler critical section. Do not start worker threads until task registry lifetime, wait graph, Channel references, cancellation, and shutdown are protected by one consistent protocol.


## FlatRuntime scheduler mutex integration checkpoint — archive 300

- [x] Replace the runtime's C11 atomic spin gate with `FlatMutex scheduler_mutex`.
- [x] Protect task ID reservation/publication, task registry/state/result operations, wait-graph transitions, runtime counters, and Channel registry/reference operations with the scheduler mutex.
- [x] Embed `FlatTaskDispatchState` in each runtime task record and claim/release one dispatch token per cooperative VM quantum.
- [x] Preserve the no-lock-across-VM rule: `flat_vm_step()` and native handlers execute outside the scheduler mutex.
- [x] Reject overlapping `flat_runtime_schedule()` calls; preserve one scheduler-driving host thread.
- [x] Reject synchronous cancellation/destruction while a task remains dispatch-owned, including the transient WAITING-before-step-return window.
- [x] Add `flvm[38]` for concurrent state queries, task starts during scheduling, overlapping scheduler rejection, and RUNNING-task cancellation rejection.
- [ ] Connect the MPMC ready queue to runtime enqueue/pop. Current selection remains a registry scan with dispatch queued-state tracking.
- [ ] Convert Channel's internal gate to the platform synchronization abstraction and complete lock-order audit.
- [ ] Implement request-only cancellation, DRAIN/CANCEL, worker condition wait, worker creation/join and worker shutdown.
- [ ] Integrate native worker preflight at dispatch admission and validate complete-VM multi-worker execution.

**Archive 300 result:** runtime task registry/state operations now use a real scheduler mutex, and dispatch ownership is integrated into the cooperative scheduler. The VM quantum remains outside the critical section. `flvm[38]` demonstrates concurrent task queries and starts while one scheduler runs, and confirms that overlapping scheduler calls and cancellation of a running task are rejected. No worker threads are started; the MPMC ready queue remains a standalone primitive. Channel still uses its existing per-Channel atomic gate.

**Archive 302:** Channel lock conversion and ready-queue integration are implemented; see `14_READY_QUEUE_CHANNEL_MUTEX_INTEGRATION.md`. Archive 303 subsequently implements request-only cancellation and scheduler-owned safe-point cleanup; see `15_CANCELLATION_REQUEST_RUNTIME.md`.

**Next:** implement DRAIN/CANCEL lifecycle and shutdown signaling, blocked-DRAIN reporting, escalation and join semantics. Only after those lifecycle contracts are implemented and tested should the pthread worker loop be added.


## Build target parity checkpoint — archive 301

- [x] Make `flvm[32]` tolerate missing/non-executable `pkg-config` by preferring valid libcurl pkg-config flags and falling back to `-lcurl`.
- [x] Reconcile `Makefile.wasm` with the current runtime/native source graph: locale helpers, runtime logger, Channel implementation, scheduler dispatch helpers, VM handles, native capability metadata, task/channel native handlers and shared HTTP boundary implementation.
- [x] Guard dynamic-plugin staging helpers with `FLAT_HAVE_DLOPEN`, avoiding unused-function warnings in static-plugin WASM builds.
- [x] Verify the HTTP test both with normal pkg-config and with a deliberately non-executable pkg-config shim.
- [x] Run the affected FLVM regressions and check the generated Emscripten source command.
- [ ] Run the actual `make fleditor-wasm V=1` link with the supported Emscripten SDK; `emcc` was unavailable in the archive validation environment.

**Conclusion:** archive 301 is a build integration/portability fix only. It does not alter runtime scheduling, Channel locking or worker-pool behavior. The native HTTP initialization test now has a reliable dynamic-libcurl fallback. The WASM source list now contains the implementations missing from the current runtime graph, but a real Emscripten link remains to be confirmed on a machine with `emcc`.

**Archive 302 follow-up:** the Channel mutex conversion, lock-order audit and ready-queue integration were completed independently of the pending Emscripten verification. The WASM build remains a separate portability check; it is not a prerequisite for documenting or validating this POSIX runtime work. See `14_READY_QUEUE_CHANNEL_MUTEX_INTEGRATION.md`.


## Request-only cancellation checkpoint — archive 303

- [x] Add `flat_runtime_task_cancel_request()` with explicit idempotent/terminal/invalid return semantics.
- [x] Keep the existing synchronous `flat_runtime_task_cancel()` API and behavior separate.
- [x] Make the request caller publish intent only under `scheduler_mutex`; it never calls `flat_vm_cancel()` or performs VM/Channel cleanup.
- [x] Claim pending requests for CREATED/RUNNABLE/WAITING tasks in the scheduler before normal dispatch.
- [x] Have the current dispatch owner observe RUNNING-task cancellation only after `flat_vm_step()` returns.
- [x] Preserve completion/failure if the VM reaches a terminal result before cancellation is observed.
- [x] Add `flvm[40]` for all four task states, idempotency, unknown/terminal IDs, and a blocked DOM native call proving safe-point ownership.
- [ ] Replace the cooperative registry scan with a dedicated worker cleanup queue when the worker loop is introduced.
- [ ] Implement DRAIN/CANCEL lifecycle, shutdown request, worker join and runtime teardown.

**Conclusion:** request-only cancellation is now implemented and tested without introducing worker threads. The current single scheduler is the cleanup executor. This provides the ownership/safe-point contract needed by worker mode, but it is not yet a worker pool.

**Next:** implement pool admission/lifecycle and shutdown signaling (`RUNNING`, `DRAINING`, `CANCELLING`, `STOPPED`), including blocked-DRAIN reporting and DRAIN-to-CANCEL escalation. Keep actual pthread worker creation gated on the lifecycle and join tests.


## Runtime shutdown lifecycle checkpoint — archive 304

- [x] Add runtime lifecycle states `RUNNING`, `DRAINING`, `CANCELLING`, `STOPPED`.
- [x] Add `flat_runtime_shutdown_request()` with idempotent DRAIN/CANCEL requests and DRAIN-to-CANCEL escalation; reject downgrade.
- [x] Close new task creation/start, native `task.spawn`, and direct runtime runs after shutdown begins.
- [x] Preserve CREATED tasks during DRAIN and allow explicit cleanup; include CREATED in CANCEL.
- [x] Report quiescent unresolved WAITING tasks as blocked DRAIN.
- [x] Add lifecycle/status query APIs and guard runtime destruction until requested shutdown reaches STOPPED.
- [x] Add `flvm[41]` covering DRAIN, blocked wait, escalation, no downgrade, CREATED retention and CANCEL cleanup.
- [ ] Implement real worker creation, worker condition-variable wait loop, wake/broadcast, partial-start rollback, worker exit and join.
- [ ] Add timed/interruptible join policy for a blocked DRAIN and prove no worker outlives runtime destruction.
- [ ] Run complete-VM concurrency and sanitizer stress under multiple workers before enabling worker mode.

**Archive 304 result:** cooperative shutdown state machine implemented; no pthread worker or join. The host drives `flat_runtime_schedule()` and inspects status. See `16_RUNTIME_SHUTDOWN_STATE_MACHINE.md`.

**Next:** implement the worker loop and join against the lifecycle contract, not before.

## Runtime worker-pool checkpoint — archive 305

- [x] Add runtime-owned worker creation and a fixed worker count (1–256).
- [x] Add an all-workers startup barrier and partial-start rollback with join of every created thread.
- [x] Run multiple worker scheduler turns concurrently while preserving single-task dispatch ownership and VM execution outside `scheduler_mutex`.
- [x] Add condition-variable idle wait and wake-epoch handling for queue publication, cancellation and shutdown.
- [x] Keep host-driven `flat_runtime_schedule()` exclusive and reject it while worker mode is active.
- [x] Require lifecycle STOPPED and zero active scheduler turns before worker join; require join before runtime destruction.
- [x] Integrate DRAIN/CANCEL exit and request-only cancellation wakeups.
- [x] Enforce native module worker capability at dispatch: reject UNSUPPORTED/UNKNOWN while any worker pool is active; retain SERIALIZED gates.
- [x] Promote built-in `task` and `channel` policies to SERIALIZED based on scheduler/Channel mutex protection.
- [x] Add `flvm[42]` for four-worker dispatch, 96 tasks, DRAIN/join, CANCEL/join and unsupported-native rejection.
- [x] Add multi-worker task.wait/Channel contention tests and verify transaction retry/wakeup ordering (`flvm[43]`, archive 306).
- [x] Add concurrent HTTP/DOM lifecycle tests in worker mode and validate all dependency initialization constraints (`flvm[45-46]`).
- [x] Add worker startup failure injection and test each partial thread-creation rollback point, including retry after a transient join failure (`flvm[42]`, archive 317).
- [ ] Validate Windows worker implementation and run supported Emscripten build (single-thread worker creation must fail cleanly).
- [ ] Add timed shutdown/join policy only if a real caller requirement emerges; do not detach workers or destroy runtime while any worker can access it.

**Archive 305 result:** a fixed pthread-backed worker pool is now implemented on the POSIX build and shares the runtime's ready queue, scheduler mutex, dispatch ownership and DRAIN/CANCEL lifecycle. `fl_vm_step()` remains outside the scheduler lock. Worker mode freezes native capability metadata and rejects unsupported native calls at invocation time. See `17_RUNTIME_WORKER_POOL.md`. This is the first real worker-pool implementation, not yet a complete-VM concurrency certification.


## Worker concurrency audit checkpoint — archive 306

- [x] Run the existing nested `task.spawn()` / `task.wait()` Channel-native program under the real four-worker pool.
- [x] Exercise two child tasks contending for the same Channel transaction while the parent waits for both.
- [x] Verify the transaction-owner priority/retry path completes without duplicate ownership or deadlock in this scenario.
- [x] Verify a task cannot suspend via `task.wait()` while it owns a Channel transaction.
- [x] Repeat worker startup, nested task execution, DRAIN, join and runtime teardown 20 times in one process.
- [x] Add wait-graph chain/cycle and cancellation regression, including a cancelled Channel waiter (`flvm[44]`, archive 307).
- [x] Add worker-mode HTTP/DOM lifecycle tests and plugin-load race tests (archives 309, 316).
- [x] Add deterministic worker-creation failure injection and validate every partial-start rollback point (archive 317).
- [ ] Validate Windows worker execution and the actual Emscripten build on supported toolchains.

**Archive 306 result:** no runtime synchronization semantics changed. `flvm[43]` reuses `027_channel_native/program.fl` and executes it with four runtime workers; two children contend on one Channel, the parent waits for both, and the transaction-held wait attempt fails as designed. Twenty independent runtime lifecycles pass in one process. This validates this concrete wait/Channel interaction only; it does not certify all wait-graph or native-module concurrency.

**Next:** extend stress coverage to multiple wait-graph chains and cancellation races before changing worker scheduling or lock behavior.


## Worker wait-graph/cancellation checkpoint — archive 307

- [x] Exercise a four-task wait chain under the real worker pool and reject a reverse edge that would create a cycle.
- [x] Cancel a middle waiter and verify its dependent wakes while the remaining chain completes.
- [x] Cancel a task parked on Channel contention while cancelling its transaction owner; verify task/Channel cleanup and post-join destruction.
- [x] Repeat the dedicated regression 100 times without TSAN and six times under GCC ThreadSanitizer.
- [ ] Continue with worker-mode HTTP/DOM lifecycle, plugin preparation/load races and deterministic partial-start failure injection.
- [ ] Validate Windows worker execution and actual Emscripten linking.

**Archive 307 result:** adds `flvm[44]` and `plans/19_WORKER_WAIT_GRAPH_CANCELLATION_AUDIT.md`; no runtime synchronization behavior changed. `flvm[40-44]` passed individually, `make all -j2` and `make docs` passed. The full 1179-case suite and ASan/UBSan were not run.


## Termux test-portability checkpoint — archive 308

- [x] Link `flat_locale.c` in the standalone AM-NUM regression test so `flat_strtod` and `flat_snprintf` resolve.
- [x] Change the SCHM trailing-garbage regression to insert a byte at the SCHM/JBMX boundary and adjust `jbmx_off`, instead of appending a byte to BPAR.
- [x] Make `flvm[38]` hold a known task in a DOM native call while testing RUNNING-state API rejection, avoiding dependence on observing a short VM instruction.
- [x] Increase `flvm[40]`'s blocked-native wait deadline for slower mobile devices.
- [ ] Re-run all four focused cases on Termux with verbose output; inspect any remaining `flvm[38]` / `[40]` failure diagnostics.
- [ ] Resume worker-mode HTTP/DOM lifecycle, plugin-load race, and partial worker-start failure testing.

**Archive 308 result:** all four focused cases pass on the available POSIX host; both FLVM test binaries pass five consecutive executions. `make all -j2` and `make docs` pass. No runtime implementation behavior changed. The supplied Termux run is not reproducible in this environment, so device confirmation remains required. See `20_TERMUX_TEST_PORTABILITY.md`.


## Worker native dependency audit — archive 309

- [x] Add real libcurl worker-mode integration with 32 requests and four runtime workers (`flvm[45]`).
- [x] Verify worker startup preflight initializes curl before task execution and each request uses an independent easy handle.
- [x] Add DOM worker-mode document isolation and cancellation/teardown test (`flvm[46]`).
- [x] Retain DOM's PENDING declaration and SERIALIZED effective policy.
- [x] Audit optional native plugin load/preflight races and runtime-wide worker-mode guard transitions (archive 316).
- [x] Add deterministic failure injection for worker creation and verify partial startup rollback (archive 317).
- [ ] Complete platform/sanitizer matrix: Windows, actual Emscripten, TSAN final test shape, ASan/UBSan.

**Archive 309:** HTTP and DOM lifecycle tests pass on the available POSIX host; see `21_WORKER_HTTP_DOM_LIFECYCLE_AUDIT.md`.


## Shell-capture diagnostics checkpoint — archive 311

- [x] Redirect stderr for the complete POSIX compound command, including earlier failing stages of `&&` chains.
- [x] Drain the full command output and preserve the last 4095 bytes instead of retaining only the prefix.
- [x] Apply equivalent rolling-tail retention to the Windows process capture.
- [x] Add `port[2]` for compound-command stderr and `port[3]` for output larger than the capture buffer.
- [ ] Re-run the grouped worker test selection on Termux and use the now-complete tail to identify the seven reported failures.

**Archive 311 result:** `port[2-3]` pass; each `flvm[34-46]` case passed individually on the available POSIX host. A grouped `flvm[34-46]` invocation did not finish within the command limit, so grouped completion is not claimed. No runtime scheduling or worker semantics changed.


## Termux worker-test diagnosis — archive 312

- [x] Add stage markers to `flvm[38]`, `[40]`, `[42]`, `[43]`, `[44]`, `[45]`, and `[46]` so empty-output failures reveal the last completed command stage.
- [ ] Re-run the focused tests on Termux and capture the last `[stage:...]` marker for every failure.
- [ ] Fix only the identified failing compile/harness/runtime stage; do not change scheduler synchronization or timeouts without evidence.


## Signal-aware shell status checkpoint — archive 313

The Termux rerun of archive 312 reached `[stage:run-harness]` in all seven failing tests. The POSIX capture layer previously flattened `pclose()` signal termination into exit code 1, obscuring whether a harness returned normally or died from a signal. Archive 313 preserves signal termination as a negative signal number and formats it explicitly in `run_tests`. This is diagnostic-only; no runtime or worker semantics changed. The next Termux run must establish whether the harnesses exit normally or are terminated by a signal.


## VM stack and worker cleanup ownership checkpoint — archives 314–315

- [x] Confirm the Termux worker-thread crash with ASan: `vm_state_execute()` overflowed the secondary thread stack due to fixed-size `OP_GUARD` scratch arrays.
- [x] Move `OP_GUARD` scratch arrays into heap-backed `VmState` storage sized by `var_slots_max`; release them in `vm_teardown()` (archive 314).
- [x] User validated `flvm[38-46]` and `port[2-5]` on Termux in one invocation: 13/13 selected tests PASS; 1185 tests were discovered, not all executed.
- [x] Audit worker-mode VM destruction and cleanup ownership; keep VM teardown outside `scheduler_mutex` and retain the task record until teardown completes.
- [x] Reject a cancellation request for a nonterminal task whose cleanup is already owned by synchronous destruction/cancellation, while preserving idempotent scheduler-owned cancellation (archive 315).
- [x] Extend `flvm[46]` with a worker-mode destroy-vs-cancel-request race blocked on the serialized DOM gate.
- [ ] Re-run `flvm[46]` on Termux and rerun the `flvm[38-46]` / `port[2-5]` selection after archive 315.
- [x] Complete the plugin preflight/load race audit (archive 316) and deterministic partial worker-start failure injection (archive 317).
- [ ] Validate Windows worker execution and actual Emscripten linking.

**Archive 315 result:** `make all -j2`, `make docs`, `flvm[46]`, and 10 consecutive direct executions of the final worker DOM harness passed on the available Linux host. A combined 13-test validation invocation exceeded the command time limit after `flvm[40]`; it is not recorded as a complete pass. Termux validation of archive 315 remains pending.


## Deterministic worker startup failure injection — archive 317

- [x] Add test-only wrappers around runtime worker `flat_thread_create()` and `flat_thread_join()`; injection hooks are compiled only into the `flvm[42]` harness with `FLAT_RUNTIME_TESTING` and are not part of the public API or normal build.
- [x] Fail worker creation at every index in a four-worker startup (first, intermediate positions, and final position). Verify startup returns failure and runtime destruction succeeds after rollback.
- [x] Inject a transient join failure during partial-start rollback. Verify the runtime retains worker state/handles, rejects destruction, and completes cleanup through a subsequent `flat_runtime_workers_join()` retry.
- [x] Inject a transient join failure after successful startup and shutdown. Verify already-joined workers are not joined twice, the failed handle is retained, and a retry completes cleanup.
- [x] Keep production worker synchronization and lifecycle behavior unchanged; the change is a narrow test seam and regression coverage.

**Archive 317 validation (local POSIX host):** `make all -j2` and `make docs` passed (50 sections). `flvm[13]`, `flvm[34-36]`, and `flvm[38-46]` passed in completed individual runs; `flvm[42]` passed three consecutive additional runs with the injected failure matrix. One grouped command exceeded the execution limit after `flvm[38]`, and a later loop command timed out after `flvm[41]` before reaching `flvm[42]`; these incomplete grouped commands are not counted as suite passes. `flvm[43-46]` subsequently passed individually. The full 1185-test discovery set, Windows worker execution, and actual Emscripten linking remain unverified.


## Multi-runtime worker-mode ownership — archive 318

- [x] Audit the process-wide `g_worker_mode_users` atomic reference count against independently owned runtime worker pools.
- [x] Verify partial startup rollback in a second runtime releases only its own worker-mode reference while the first runtime remains active.
- [x] Verify joining one of two active runtimes does not disable process-wide worker-mode restrictions while the other pool remains active.
- [x] Verify concurrent joins on two distinct stopped runtimes return the process-wide worker-mode count to inactive.
- [x] Keep production locking and lifecycle behavior unchanged; add regression coverage for the existing atomic ownership contract.
- [x] Review `FlatThread` join-error semantics across POSIX and Windows, and explicitly document same-runtime concurrent join/destroy limitations (archive 319).

**Archive 318 validation (local POSIX host):** `make all -j2` and `flvm[42]` passed with the multi-runtime regressions. The repeat batch before the concurrent-join extension completed four repetitions and was interrupted during the fifth by the execution limit; it is not counted as a complete 10-run stress pass. The expanded final test has one completed PASS. Full 1185-test suite, sanitizers on the final expanded harness, Windows worker execution, and actual Emscripten linking remain unverified. See `30_MULTI_RUNTIME_WORKER_MODE_OWNERSHIP.md`.


## FlatThread join ownership — archive 319

- [x] Review POSIX `pthread_join()` ownership: preserve `FlatThread.valid` on failure and clear it only after success; do not treat every native error as guaranteed retryable.
- [x] Review Windows wait/close as separate operations; report `CloseHandle()` failure and retain the handle value unless close succeeds.
- [x] Add a per-runtime `workers_joining` claim under `scheduler_mutex`; reject concurrent `flat_runtime_workers_join()` callers for the same runtime.
- [x] Release the join claim after an error while retaining unjoined handles, allowing a later retry.
- [x] Prevent runtime destruction while the join operation owns the worker handles.
- [x] Add a four-caller same-runtime concurrent-join regression to `flvm[42]`; exactly one caller may complete the join.
- [x] Document that concurrent join on distinct runtimes is supported by the existing ownership model, while concurrent destroy/API entry remains the host's responsibility.
- [ ] Validate Windows worker execution and actual Emscripten linking on supported toolchains.

**Archive 319 validation (local POSIX host):** `make all -j2` passed; `flvm[42]` passed, including 20 consecutive executions of the dedicated harness. The full 1185-test suite was not run. Windows worker execution and actual Emscripten linking remain unverified. See `31_FLAT_THREAD_JOIN_OWNERSHIP.md`.

**Next:** continue the v2.0 roadmap's broader worker stress matrix (multiple independent wait graphs, simultaneous cancellation and cleanup interleavings), while keeping Windows/Emscripten toolchain validation as a separate open platform gate. Do not move to UI Runtime v2.5 until the v2.0 worker acceptance criteria and platform boundaries are explicitly reviewed.


## Multi-graph cancellation stress — archive 320

- [x] Add `flvm[47]`: eight independent four-task wait graphs in one runtime.
- [x] Release eight host-thread cancellation requests simultaneously through a test barrier.
- [x] Start a four-worker pool, DRAIN, join, verify A/B/C/D terminal states, and destroy every task/runtime.
- [x] Repeat five rounds per harness execution (40 graphs / 160 task instances per invocation).
- [ ] Continue the broader stress matrix: varied/random graph shapes, mixed DRAIN-to-CANCEL escalation under load, and multi-writer Channel transactions with cancellation.

**Archive 320 validation (local POSIX host):** `make all -j2`, `make docs`, `flvm[39]`, `flvm[40-47]` completed as PASS in individual runs; `flvm[47]` also passed five consecutive completed invocations, ASan, and UBSan. A grouped `flvm[42-47]` command was stopped by the execution limit after reporting through `flvm[45]`; tests 46 and 47 passed separately. The full 1186-test suite, Windows worker execution, and actual Emscripten linking remain unverified. See `32_WORKER_MULTI_GRAPH_CANCELLATION_STRESS.md`.

**Next:** continue the v2.0 stress matrix with mixed DRAIN/CANCEL escalation and Channel transaction contention under concurrent cancellation. Keep Windows and Emscripten toolchain validation as explicit platform gates. Do not begin UI Runtime v2.5 until v2.0 acceptance criteria and platform boundaries are reviewed.


## Worker Channel / shutdown stress checkpoint — archive 321

- [x] Exercise eight transaction writers on each of four independent Channels under four real workers; assert the final read-modify-write counter on every Channel (`flvm[48]`).
- [x] Hold four Channels with CREATED owner tasks and park one started waiter on each Channel transaction.
- [x] Verify worker-mode DRAIN reports BLOCKED while the Channel waiters remain unresolved.
- [x] Publish four request-only cancellation operations concurrently from host threads; verify DRAIN completes and leaves CREATED owners untouched.
- [x] Join the stopped worker pool, escalate to CANCEL, and complete CREATED-task cleanup through the cooperative scheduler.
- [x] Verify all task terminal states and release every Channel reference before destruction.
- [ ] Continue broader/randomized wait-graph and mixed dependency stress; validate Windows worker execution and actual Emscripten linking.

**Archive 321 result:** `flvm[48]` passes on the local POSIX host, including five consecutive direct harness executions and ASan, UBSan and TSAN runs. No production scheduler or Channel change was required. The test explicitly preserves the DRAIN contract: CREATED tasks are outside the DRAIN set; after DRAIN reaches STOPPED, join workers before post-DRAIN CANCEL cleanup is driven cooperatively. See `33_WORKER_CHANNEL_SHUTDOWN_STRESS.md`. The full 1187-test suite, Windows and Emscripten remain unverified.

## Converging DAG cancellation stress — archive 322

- [x] Add `flvm[49]` with converging wait graphs (multiple waiters sharing one target), deterministic topology variants, concurrent cancellation, DRAIN, join and cleanup.
- [ ] Expand deterministic graph families further, including deeper fan-in/fan-out and varied cancellation timing during execution.
- [ ] Validate Windows worker execution and actual Emscripten linking; run complete-VM sanitizer matrix on supported platforms.

**Archive 322:** `flvm[49]` exercises eight six-node DAGs over five rounds, with eight simultaneous cancellation requests per round. A waiter has only one outgoing wait edge under the existing API. See `34_WORKER_DAG_CANCELLATION_STRESS.md`.


## Staged wait-graph cancellation — archive 323

- [x] Add `flvm[50]`: four independent 10-task DAGs with seven leaves split across two intermediate nodes converging on a sink; fan-out varies deterministically by round and graph.
- [x] Start eight workers and wait until each sink is observably RUNNING before cancellation begins.
- [x] Exercise cancellation of RUNNING sinks, RUNNING intermediate nodes, a RUNNING leaf, and a WAITING intermediate node; leave one graph untouched as a normal DRAIN control.
- [x] Assert all 40 terminal task states, join workers, destroy all tasks and destroy the runtime; repeat three rounds per invocation.
- [ ] Continue longer-duration randomized/seeded stress and mixed shutdown escalation; validate Windows worker execution and actual Emscripten linking.

**Archive 323 validation (local POSIX host):** `make all -j2` and `make docs` passed (50 sections). `flvm[47–50]` passed individually. The `flvm[50]` harness passed six consecutive direct executions and passed ASan, UBSan and TSAN. No production scheduler change was required. The full 1189-test suite, Windows workers and actual Emscripten linking remain unverified. See `35_WORKER_DAG_STAGED_CANCELLATION.md`.


## Seeded worker DAG stress — archive 324

- [x] Add `flvm[51]` with 16-task DAGs generated by a fixed xorshift32 seed; edges point only toward higher node indices, guaranteeing acyclicity while varying fan-in and disconnected components.
- [x] Select four distinct cancellation targets from the same deterministic PRNG stream and publish their request-only cancellation concurrently from host threads.
- [x] Run six seeds twice each and compare topology/cancellation signatures to verify reproducibility.
- [x] Start six real workers, DRAIN, assert exact terminal states for all 16 tasks, join workers and destroy all task/runtime resources.
- [ ] Add broader mixed DRAIN-to-CANCEL escalation under concurrent randomized load and longer-duration soak.
- [ ] Validate Windows worker execution and actual Emscripten linking.

**Archive 324 validation (local POSIX host):** `flvm[51]` passed via `bin/run_tests`, three additional direct harness repetitions, ASan and UBSan. The dedicated TSAN harness binary passed directly; the `bin/run_tests` TSAN invocation exceeded the command limit and is not counted. `flvm[47-49]` passed in a grouped invocation before timeout; `[50]` and `[51]` passed separately. `make all -j2` and `make docs` passed (50 sections). User-reported Termux validation for archive 320: all 47 `flvm` tests passed (1186 discovered overall, 7:40.819); this does not cover later cases 48–51. Windows, actual Emscripten linking and the full default suite remain unverified. See `36_WORKER_SEEDED_DAG_STRESS.md`.


## Worker failure isolation and lifecycle soak — archive 326

- [x] Add `flvm[53]`: 100 fresh runtime cycles per invocation, each with eight tasks and four real workers; two tasks intentionally fail while six complete normally.
- [x] Assert FAILED/COMPLETED task states and `FlatVmResult` values independently; require DRAIN completion, worker join, explicit task destruction and runtime destruction every round.
- [x] Validate `flvm[53]` under ASan, UBSan and TSAN on the local POSIX host.
- [ ] Continue broader randomized shutdown/failure interleavings and longer soak beyond 100 cycles.
- [ ] Validate Windows worker execution and actual Emscripten linking; the single-thread Emscripten worker-startup rejection remains a platform gate.

**Archive 326 validation (local POSIX host):** `make all -j2` and `make docs` passed (50 sections). `flvm[53]` passed once plus four additional completed runner invocations; a fifth repeat attempt was interrupted by the outer command time limit and is not counted. ASan, UBSan and TSAN runs of `flvm[53]` passed. `flvm[51]` and `[52]` passed separately. A grouped `[47-53]` run passed `[47-50]` before timing out; remaining tests were run individually. The full 1192-test suite, Windows worker execution, actual Emscripten linking and Termux validation of archives 321–326 remain open. See `plans/38_WORKER_FAILURE_ISOLATION_SOAK.md`.


## Emscripten single-thread worker gate — archive 327

- [x] Audit `include/flat_sync.h`'s `__EMSCRIPTEN__ && !__EMSCRIPTEN_PTHREADS__` branch: no-op mutex operations, rejected blocking condition wait, rejected thread create/join, and `flat_threads_supported() == 0`.
- [x] Confirm `flat_runtime_workers_start()` rejects unsupported thread mode before mutating runtime state or allocating worker resources.
- [x] Add `flvm[54]`, compiling the complete runtime source set with the host compiler and `-D__EMSCRIPTEN__` (without `-pthread`) to exercise the single-thread branch and verify clean runtime destruction after rejected worker startup.
- [ ] Build `Makefile.wasm` with a real Emscripten SDK and run generated WASM smoke tests.
- [ ] Validate Windows worker execution on a Windows host.

**Archive 327 validation:** `test-emscripten-no-pthreads` and `flvm[54]` passed using the host compiler to select the Emscripten single-thread preprocessor branch. This is a branch/contract simulation, not a WASM build. `emcc`/`emcmake` and a Windows toolchain are unavailable in the current environment, so the actual Emscripten and Windows gates remain open. No production runtime code changed. See `39_EMSCRIPTEN_SINGLE_THREAD_WORKER_GATE.md`.

## Windows FlatSync / FlatThread audit — archive 328

- [x] Audit the Windows `SRWLOCK` / `CONDITION_VARIABLE` wrappers and ready-queue predicate loops at source level.
- [x] Make failed `flat_thread_create()` leave a safely non-joinable wrapper on both Windows and POSIX, including a null function argument.
- [x] Remove the Windows-only trampoline write into `FlatThread`; the trampoline now owns only its `{fn,arg}` start record and discards the function result, matching POSIX join semantics.
- [x] Add `flvm[55]` for failed-create state, condition-variable wakeup, successful join and repeated-join rejection.
- [ ] Compile and execute `flvm[37]`, `[42]` and `[55]` with a real Windows SDK/toolchain; verify the configured `_WIN32_WINNT` is at least `0x0600`.
- [ ] Build and execute the real Emscripten target with `emcc`/`emcmake`.

**Archive 328 validation (local POSIX host):** `make all -j2`, `make docs` (50 sections), `flvm[37]`, `flvm[42]`, and `flvm[55]` passed individually. The dedicated `flvm[55]` harness also passed under ASan and UBSan. Windows compilation/execution was not possible because no Windows SDK, MinGW/MSVC toolchain or runtime is available. Emscripten remains unverified because `emcc`/`emcmake` are unavailable. The Windows source audit identifies the required Vista-or-newer API target but does not silently set a process-wide `_WIN32_WINNT` value. See `40_WINDOWS_FLAT_SYNC_AUDIT.md`.


## Test runner expanded-command capacity — archive 329

- [x] Increase the `case.toml` command field and line parser capacity so placeholder-expanded commands can exceed 1 KiB.
- [x] Make placeholder expansion fail explicitly on overflow instead of silently executing a truncated command.
- [x] Increase POSIX/Windows shell-capture command buffers to accommodate the expanded command and wrapper prefixes.
- [x] Use the existing `flvm[48]` case as a regression for long `{root}` / `{tmp}` placeholder expansion on Termux.
- [x] Validate `flvm[48]` through `bin/run_tests` on Termux.
- [ ] Run the broader FLVM/default suite on the current snapshot.

**Archive 329 scope:** fixes a test-runner command-buffer truncation that caused long `case.toml` `cmd` values to be silently truncated after placeholder expansion. No VM, Channel, or worker-pool behavior is changed.

**Archive 329 validation (local POSIX host):** `make all -j2`, `make docs`, `port` (5/5), and isolated `flvm[48]` runs passed. The full `flvm` suite exceeded the available command window after reporting 17/55 cases, so it is not counted as complete. One multi-repeat shell invocation also timed out while starting its third repetition; a subsequent isolated `flvm[48]` run passed.

**Archive 329 follow-up validation (archive 330):** the user confirmed `bin/run_tests 'flvm[48]' -v -e` on Termux: PASS (1/1, 18,092 ms). On the local POSIX host, the clean-source `flvm[48]` harness passed three consecutive AddressSanitizer runs with leak detection enabled and three consecutive UndefinedBehaviorSanitizer runs. `flvm[54]` also passed once under AddressSanitizer. See `41_VM_WORKER_ASAN_REGRESSION.md`. The complete `flvm` suite, Windows worker execution and actual Emscripten linking remain unverified.


## Focused FLVM regression sweep — archive 331

- [x] Run all cases `flvm[1-55]` through completed grouped or isolated invocations on the local POSIX host; each case passed at least once.
- [x] Repeat the `flvm[43]` direct harness 10 times (200 runtime lifecycle rounds); all passed.
- [x] Repeat the `flvm[43]` runner case three times in isolated invocations; all passed.
- [ ] Complete one full `flvm[1-55]` invocation, or identify and resolve why some larger grouped selections exceed the outer execution limit even though the affected cases pass in isolation.

**Archive 331 result:** all 55 focused FLVM cases have passing evidence on the archive-329 source snapshot, but not as one completed suite invocation. Several larger grouped commands exceeded the outer execution limit after partial progress; completed cases passed, and isolated reruns passed. The full-suite/grouped-run gate remains open. Detailed results are in `41_VM_WORKER_ASAN_REGRESSION.md`.


## Worker DAG test determinism and bytecode cleanup — archive 332

- [x] Make `flvm[50]`'s RUNNING-state observation robust by using a longer controlled workload and a worker quantum appropriate to this test's purpose.
- [x] Emit the per-graph task-state matrix when DRAIN does not complete.
- [x] Release the loaded `FlatBytecode` on both success and failure paths in the `flvm[50]` harness.
- [x] Verify `flvm[50]` with direct repeated runs, AddressSanitizer with leak detection, and UndefinedBehaviorSanitizer.
- [ ] Complete a full `flvm[1-55]` run and the Windows/Emscripten platform gates.

**Archive 332 result:** the previous 5,000-iteration workload could complete between 1 ms state polls, making a transient RUNNING-state assertion flaky. The test now uses 50,000 iterations and worker quantum 16; its direct harness passed eight consecutive repetitions, and the runner case passed. The first ASan pass exposed a 5,909-byte leak because the test harness did not free its loaded `FlatBytecode`; adding `flat_fb_free()` to both exit paths removed the leak, and final ASan/UBSan runs passed. No production runtime code changed. See `42_WORKER_DAG_TEST_DETERMINISM.md`.

## Worker harness bytecode ownership audit — archive 333

- [x] Audit worker DAG/shutdown harnesses for `FlatBytecode` ownership after `flat_fb_load_file()`.
- [x] Add `flat_fb_free()` on success and every post-load failure path in `flvm[47]`, `[49]`, `[51]`, and `[52]`.
- [x] Add `flvm[050]` lifecycle-stage diagnostics around worker join, task destruction, and runtime destruction.
- [x] Run the focused worker regression group `flvm[47-55]` as one invocation.
- [x] Verify the seeded DAG harness `flvm[51]` under ASan with leak detection across five consecutive repetitions.
- [ ] Complete a full `flvm[1-55]` invocation and the Windows/Emscripten platform gates.

**Archive 333 result:** the first ASan run of `flvm[51]` exposed a 5,908-byte test-harness bytecode ownership leak. The harnesses `flvm[47]`, `[49]`, `[51]`, and `[52]` now free their loaded bytecode on success and post-load failure paths. `flvm[51]` passed five consecutive ASan/leak-detection repetitions. `flvm[47-55]` passed as one grouped runner invocation (9/9, 1:14.220), followed by `flvm[42-55]` (14/14, 1:55.645). `make all -j2` and `make docs` also passed. A source scan found no FLVM C harness loading bytecode without a corresponding free call. No production runtime code changed. See `plans/43_WORKER_HARNESS_BYTECODE_OWNERSHIP.md`.


## Worker lifecycle sanitizer sweep — archive 334

- [x] Run every focused `flvm[1-55]` case on the current snapshot in completed groups: 20/20, 20/20, and 15/15.
- [x] Run `flvm[47]`, `[49]`, `[50]`, `[52]`, and `[53]` harnesses under combined ASan/UBSan with leak detection and halt-on-error.
- [x] Run the mixed DRAIN/CANCEL soak `flvm[52]` under GCC ThreadSanitizer.
- [ ] Complete one single-process `flvm[1-55]` invocation; the three completed groups establish per-case PASS, not single-invocation completion.
- [ ] Validate Windows worker execution and a real Emscripten SDK build/link/run.

**Archive 334 result:** all 55 focused FLVM cases passed in three completed groups. ASan/UBSan passed for the multi-graph, converging-DAG, staged-DAG, mixed-shutdown, and failure-isolation harnesses; the mixed-shutdown harness also passed TSAN. The first `flvm[50]` sanitizer command hit the outer execution limit during its third round, while a subsequent bounded rerun completed all three rounds and cleanup without a sanitizer report. No source/runtime changes were required; this is a validation/documentation checkpoint. See `plans/44_WORKER_LIFECYCLE_SANITIZER_SWEEP.md`.


## WASM API and filesystem/CSV lifecycle tests — archive 335

- [x] Add a Node.js headless test for the exported WASM C API: compile, run, invalid source/bytecode, logical FAIL vs API failure, entry compilation, disassembly, termination/panic accessors, and 40 repeated runs in one module instance.
- [x] Correct the CSV reader example so directory creation is explicit through FlatL `fs.mkdir()`; stage the CSV fixture at project root, copy it with `file`, then pass the nested file to `csv.reader()`. The CSV module does not create directories.
- [x] Add `fleditor-wasm-api-smoke` and aggregate `fleditor-wasm-test` Make targets; all tests are `.mjs` executed by Node.js.
- [x] Run all nine headless WASM smoke tests against the archived Emscripten module with Node.js.
- [ ] Rebuild the module and rerun `make fleditor-wasm-test` on the user's Linux/Termux Emscripten SDK, because `emcc` is not installed in this execution environment.
- [ ] Extend API lifecycle checks for run-limit/error recovery and observable memory-growth behavior without treating linear-memory high-water size as proof of a leak.

**Archive 335 result:** all nine Node.js WASM tests passed against the archived `flatl.js`/`flatl.wasm`. The CSV reader now creates its nested project path using FlatL `fs.mkdir()` before writing and reading the CSV; the Node.js harness only stages root-level fixtures in MEMFS. `make fleditor-wasm-test` was added but could not be invoked end-to-end here because the recursive Emscripten build attempted to call unavailable `emcc`. No production C/VM code changed. See `plans/45_WASM_API_LIFECYCLE_TESTING.md`.


## WASM Node.js test runner correction — archive 336

- [x] Separate the Node executable used by headless WASM tests (`WASM_NODE`, default `node`) from the FLEditor server/UI `NODE` selection policy.
- [x] Change all `fleditor-wasm-*` smoke recipes to invoke `.mjs` files through `$(WASM_NODE)` rather than attempting direct execution when `NODE` is empty.
- [x] Preserve non-executable source-file permissions; no chmod workaround is needed.
- [x] Validate all nine Node.js WASM tests, the focused API target, and the CSV target against the archived WASM module.
- [ ] User reruns `make fleditor-wasm-test` and `make fleditor-wasm-api-smoke` after their successful `make rebuild`.

**Archive 336 result:** the user's native `make test` passed 1,151/1,151 and `make rebuild` succeeded, including `fleditor-wasm`. Their two WASM test targets then failed before Node started because the shared `NODE` Make variable was empty under the Linux-Node detection policy. The WASM targets now use independent `WASM_NODE ?= node`, leaving FLEditor server behavior unchanged. All nine WASM scripts passed through Node.js v22.16.0 in the available environment; the complete Make targets also passed while reusing the archived WASM artifacts (`make -o fleditor-wasm ...`). A fresh Emscripten rebuild was not possible in this environment because `emcc` is unavailable. See `plans/46_WASM_NODE_RUNNER_FIX.md`.


## WASM run-limit, panic recovery and memory validation — archive 337

- [x] Add Node.js API tests for explicit `vm.jump_limit` and `vm.step_limit` failures, including `FLAT_TERM_PANIC` and diagnostic accessors.
- [x] Verify successful execution after both limit panics and after an unhandled native panic; ensure `last_panic` is cleared by the next successful run.
- [x] Force a bounded Emscripten linear-memory growth and verify execution continues after growth.
- [x] Run 100 repeated compile/run cycles and assert the linear-memory high-water mark remains bounded after warm-up.
- [ ] Reduce the WASM compile-time memory working set without introducing platform-specific FlatL/FGIR limits.
- [ ] Rebuild and run the expanded ten-test WASM suite on the user's Emscripten SDK.

**Archive 337 result:** all ten headless WASM tests pass in Node.js against the archived Emscripten artifacts. Run-limit, native panic, recovery and explicit memory-growth assertions pass. The first compile expands WASM linear memory from 25,559,040 to 845,021,184 bytes; the high-water mark remains stable over 100 subsequent runs. Source inspection points to the fixed-size `FgirProgram` layout (native `sizeof(FgirProgram)=418,121,328`) as the dominant working-set contributor. This is not classified as a per-run leak, but it is a significant browser/mobile memory issue and becomes the next optimization target. No production C/VM code changed. See `47_WASM_LIMITS_RECOVERY_MEMORY.md`.


## FGIR linker peak-memory reduction — archive 338

- [x] Reconcile the user's rebuilt Termux WASM measurement: 1,263,337,472-byte compile high-water, unchanged after 100 later runs.
- [x] Trace the no-import linker peak to the output `FgirProgram`, an unconditional module scratch `FgirProgram`, and a separate entry `FgirProgram`.
- [x] Parse no-import entries directly into the output program; reuse one scratch program as the entry program when imports exist.
- [x] Add a Node.js WASM regression ceiling of 600 MiB for a simple no-import compile, without changing language limits.
- [x] Build native targets and run focused link/import suites.
- [ ] Rebuild WASM with Emscripten and confirm the new no-import high-water ceiling on Linux/Termux.
- [ ] Run the complete default test suite after the linker allocation change.
- [ ] Design a capacity-managed FGIR block/instruction representation; one `FgirProgram` still has a large fixed-capacity footprint.

**Archive 338 scope:** reduces the no-import link path from three simultaneously live fixed-size `FgirProgram` objects to one, and the import path from three to two by reusing the module scratch object for the entry. Native build passed and the focused `fmod`, `native`, and `native_use` suites passed 46/46. Fresh WASM validation remains pending because `emcc` is unavailable in this environment. See `plans/48_FGIR_LINKER_PEAK_MEMORY.md`.


## FGIR dynamic storage checkpoint — archive 339

- [x] Replace embedded `FgirProgram.blocks[1024]` with an owned, capacity-managed block array.
- [x] Replace embedded `FgirBlock.instr[128]` with an owned, capacity-managed instruction array.
- [x] Preserve the existing 1,024-block and 128-instruction language limits on every platform.
- [x] Add explicit FGIR free/reserve/deep-clone helpers and update parser, linker merge, lowering, CLI and WASM ownership paths.
- [x] Add a native regression that forces multiple block/instruction capacity expansions.
- [x] Tighten the Node.js WASM memory ceiling to 128 MiB and add a generated dynamic-FGIR workload.
- [x] Complete the full default `make test` run (1,152 selected tests; 1,152/1,152 PASS).
- [ ] Rebuild and run the expanded WASM suite with the user's Emscripten SDK; confirm the new memory ceiling.

**Archive 339 implementation checkpoint:** `sizeof(FgirProgram)` is reduced from 418,121,328 to 2,737,792 bytes and `sizeof(FgirBlock)` from 405,648 to 672 bytes on the native ABI. The focused compiler/linker suites pass 113/113; the new 65-block/17-instruction regression passes and passed three ASan runs with leak detection. The complete default test run passes 1,152/1,152 in 4:30.190. A fresh Emscripten rebuild remains pending. See `plans/49_FGIR_DYNAMIC_STORAGE.md`.


## FGIR parser and fixed-metadata audit — archive 340

- [x] Confirm the current compiler has no separate AST: `flat_parse_unit()` parses source lines directly into FGIR; `LocalBlockFrame` is parser nesting state, not an AST.
- [x] Measure the remaining fixed FGIR metadata on the native ABI: `FgirProgram=2,737,792 B`, with `schemas[64]=1,577,216 B` and `functions[256]=1,008,640 B`.
- [x] Audit schema parser/linker/catalog consumers and schema value-copy semantics.
- [x] Audit function metadata indexed readers, parser/linker append paths, and broader copy-site surface.
- [x] Select one isolated next change: dynamic outer `FgirProgram.schemas` array while keeping each `FgirSchemaDecl` self-contained.
- [ ] Implement archive 341 schema-array reserve/free lifecycle, focused parser/linker tests, and ASan/UBSan. Do not combine with dynamic schema fields or function storage.

**Archive 340 result:** source-only audit; no C implementation or language behavior changed. The compiler has no AST layer to optimize. The schema array is the recommended first target because it is the largest remaining unconditional FGIR reservation (about 1.58 MB) and has a substantially smaller call-site/ownership surface than the function table. See `plans/50_FGIR_PARSER_STORAGE_AUDIT.md`.


## FGIR dynamic schema storage — archive 341

- [x] Replace embedded `FgirProgram.schemas[64]` with an owned, capacity-managed schema declaration array.
- [x] Keep `FgirSchemaDecl` self-contained; field keys/specifications remain inline and schema value copies remain safe.
- [x] Preserve `FGIR_SCHEMA_MAX == 64` and existing parser/linker limit diagnostics.
- [x] Add checked geometric reserve, cleanup in `flat_fgir_free()`, and allocation before parser/linker append.
- [x] Add native tests for reserve/free/repeated lifecycle, 64-schema success, 65-schema rejection, and schema preservation through entry link merge.
- [x] Run focused schema/type, linker, fmod and native-use tests; run parser/linker boundary cases under ASan/UBSan.
- [x] Run a complete `make test` to completion after the schema-storage change; the user confirmed 1,156/1,156 PASS in 11:07.401.
- [x] Rebuild WASM with the user's Emscripten SDK and rerun `make fleditor-wasm-api-smoke` and `make fleditor-wasm-test`; the user confirmed both pass and compile high-water remains 42,729,472 bytes after 100 runs.

**Archive 341 result:** `FgirProgram.schemas` is now an owned pointer with `schema_count` and `schema_capacity`. Growth is geometric and capped at 64; `flat_fgir_free()` releases the allocation. The native `sizeof(FgirProgram)` decreases from 2,737,792 bytes to 1,160,584 bytes (a reduction of 1,577,208 bytes) while `sizeof(FgirSchemaDecl)` remains 24,644 bytes. Focused tests passed: `flc[1-9]` (8 selected; IDs 1–4 and 6–9), `types` (251/251), `fmod` (18/18), and `native_use` (6/6). The new reserve/free harness passed ASan/UBSan with leak detection; sanitized `flc` builds passed the 64-schema success case, 65-schema rejection case, and schema-through-link case without sanitizer reports. `make all -j2` and `make docs` passed (50 sections). The initial local full-suite attempt stopped at 280/1,156 due to the outer execution limit; the user subsequently completed `make test` on Termux with 1,156/1,156 PASS in 11:07.401. The user also rebuilt WASM and confirmed both WASM targets pass; compile high-water remained 42,729,472 bytes after 100 runs. See `plans/51_FGIR_DYNAMIC_SCHEMA_STORAGE.md`.

## FGIR dynamic function-table audit — archive 342

- [x] Confirm the user's archive 341 validation: full native `make test` passed 1,156/1,156 in 11:07.401; WASM API/lifecycle and all WASM Node.js smoke tests passed; compile high-water remained 42,729,472 bytes after 100 runs.
- [x] Measure `FgirFunction` and the remaining fixed table on the native ABI: `sizeof(FgirFunction)=3,940 B`, `functions[256]=1,008,640 B`, `sizeof(FgirProgram)=1,160,584 B`.
- [x] Audit all parser append paths, linker merge paths, metadata readers, compiler serialization and runtime boundary.
- [x] Confirm `FgirFunction` contains only inline fields, so current value-copy operations remain safe without a deep-clone helper.
- [x] Identify the `def` sugar pointer-invalidation hazard: reserve capacity before obtaining both the prototype and destination function pointers.
- [x] Select only the outer function table for the next implementation; keep the 256-function limit and the separate `exports[256]` table unchanged.
- [ ] Implement checked dynamic function reserve/free and parser/linker append updates in the next checkpoint.
- [ ] Add lifecycle, 256/257 boundary, def-sugar-growth, module/entry link and sanitizer tests.
- [ ] Run complete native and user-side Emscripten/Node.js suites after implementation.

**Archive 342 result:** audit-only checkpoint; no C implementation or language behavior changed. The next candidate is the fixed `FgirProgram.functions[256]` table, occupying 1,008,640 bytes. `FgirFunction` has no pointer members, so its current assignment/copy semantics remain safe. The parser's sugar-clause path must reserve before taking either the prototype or destination pointer to avoid invalidation during `realloc`. The independent `exports[256]` table is explicitly out of scope. See `plans/52_FGIR_FUNCTION_STORAGE_AUDIT.md`.


## FGIR dynamic function-table implementation — archive 343

- [x] Replace the embedded `FgirProgram.functions[256]` table with an owned pointer, count and capacity.
- [x] Add checked geometric growth capped at 256, zero-initialize new capacity and free/reset it in `flat_fgir_free()`.
- [x] Reserve before both parser append paths; in particular, reserve before taking the `def` sugar prototype pointer.
- [x] Reserve in both fmod-module and entry-program linker merge paths while preserving the existing 256-limit diagnostics.
- [x] Keep `FgirFunction` self-contained and retain safe value-copy semantics. Keep `exports[256]` unchanged.
- [x] Add reserve/free lifecycle, 256/257 parser, 256/257 cross-module linker and forced `def`-sugar-growth regression tests.
- [x] Run focused function, fmod and native-use tests and the new parser/linker boundary cases under ASan/UBSan with leak detection.
- [x] Complete the full native `make test`; the user confirmed 1,160/1,160 PASS in 10:28.253.
- [x] Run `make docs` (50 sections).
- [x] Rebuild WASM with Emscripten and rerun the Node.js WASM suites; the user confirmed all WASM tests pass and compile high-water remains 42,729,472 bytes after 100 runs.

**Archive 343 implementation:** `FgirProgram.functions` is now dynamic and allocated on demand. Native `sizeof(FgirProgram)` decreases from 1,160,584 B to 151,960 B (1,008,624 B saved); `sizeof(FgirFunction)` remains 3,940 B. The 256-function language limit and independent fixed `exports[256]` table are unchanged. Focused tests passed: `flc[1-12]` (all 11 discovered cases), `func[1-9]` / `func[19-27]` and `func[38]`, `fmod` (18/18), and `native_use` (6/6). The new lifecycle harness, 256/257 parser boundary and 256/257 linker boundary passed ASan/UBSan with leak detection. The documentation build passed (50 sections). The user subsequently completed the full native `make test` on Termux with 1,160/1,160 PASS in 10:28.253. The user also rebuilt WASM and confirmed the full WASM suite passes; compile high-water remains 42,729,472 bytes after 100 runs. See `plans/53_FGIR_DYNAMIC_FUNCTION_STORAGE.md`.


## Native test harness object reuse — archive 344

- [x] Audit the slow native FLVM integration cases and their `make test-*` recipes; confirm repeated compilation of the same `FB_SRC`, `VM_SRC` and `PORT_SRC` source lists.
- [x] Add a configuration-keyed shared object cache for the 34 native C integration harness targets.
- [x] Track header dependencies with compiler-generated `.d` files and isolate different compiler/feature/sanitizer flag configurations.
- [x] Keep `FLAT_RUNTIME_TESTING` isolated in a dedicated `flat_runtime_testing.o`; retain the Emscripten no-pthreads and small standalone harnesses on their existing paths.
- [x] Preserve every test case, assertion, stress iteration and timeout; no runtime behavior changed.
- [x] Build all native tools and run the focused `flvm[13-53]` selection cold-cache and warm-cache (41/41 PASS in 28.652 s and 20.975 s respectively on the available x86-64 host).
- [x] Run `make docs` (50 sections).
- [ ] Complete the full default native test suite after the Makefile optimization; the local attempt reached 320/1,160 before the 300-second execution limit.
- [ ] Have the user validate the cold-cache and warm-cache behavior on Termux/Android.

**Archive 344 implementation:** repeated native integration harness compilation is replaced with configuration-specific reusable objects under `bin/test-obj/`. On the available host, the first harness paid a one-time 7.476 s shared-object build; the other 40 harnesses reused those objects. The cold 41-case selection passed in 28.652 s and the warm selection in 20.975 s. A later full `make test` attempt reached 320/1,160 before the 300-second outer execution limit; this is incomplete, not a pass. `make docs` passed (50 sections). The 34 affected Makefile targets continue to compile their own harness source and link the common runtime objects. The runtime-worker-pool test uses a separately compiled `flat_runtime_testing.o` because it requires `FLAT_RUNTIME_TESTING`. No runtime or test semantics changed. See `plans/54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md`.


## FGIR native-unit storage audit — archive 345

- [x] Measure the remaining native-unit, optional-native and export metadata on the native ABI.
- [x] Audit all FGIR native-unit append, initialization, reader, bytecode conversion and cleanup paths.
- [x] Confirm `FgirNativeUnit` and `FlatOptionalNativeDecl` are self-contained inline records and no whole-`FgirProgram` shallow-copy path exists.
- [x] Select only the outer `FgirProgram.native_units[32]` table for the next implementation; keep the per-unit declaration array and all bytecode structures unchanged.

**Archive 345 result:** audit-only checkpoint; no C implementation or runtime behavior changed. The fixed `native_units[32]` table occupies 131,200 bytes (`sizeof(FgirNativeUnit)=4,100 B`) out of the 151,960-byte `FgirProgram`. See `plans/55_FGIR_NATIVE_UNIT_STORAGE_AUDIT.md`.

## FGIR dynamic native-unit storage — archive 346

- [x] Replace only the outer `FgirProgram.native_units[32]` table with an owned pointer, count and capacity; keep each unit's `decls[32]` inline.
- [x] Add checked geometric reserve capped at 32, with an initial capacity of one large record, and free/reset lifecycle.
- [x] Route both `flat_native_use_add_unit()` and linker `prepare_unit_decls()` through the reserve/append path.
- [x] Preserve the 32-unit limit, existing overflow diagnostic, native aliases, FNUN serialization and bytecode representation.
- [x] Add lifecycle and linker 32/33 boundary regressions.
- [x] Run focused FGIR, fmod and native-use tests (37/37 PASS).
- [x] Run lifecycle and 32/33 linker boundary tests under ASan/UBSan with leak detection.
- [x] Run `make all -j2` and `make docs` (50 sections).
- [x] Complete the full default native test suite and user-side Emscripten/WASM validation.

**Archive 346 implementation:** `sizeof(FgirProgram)` decreases from 151,960 B to 20,776 B (131,184 B saved). `FgirNativeUnit` remains 4,100 B; its outer table starts with one record and grows geometrically to the unchanged 32-unit maximum. The focused `flc[1-14]`, `fmod` and `native_use` selections pass 37/37. The lifecycle harness and 32/33 linker boundary both pass ASan/UBSan with leak detection. The implementation environment did not complete the full suite, but the user subsequently validated the archive on Termux: `make test` passed 1,162/1,162 in 2:16.493 and the complete `make fleditor-wasm-test` suite passed. WASM linear memory remained stable at 42,729,472 bytes after 100 runs. See `plans/56_FGIR_DYNAMIC_NATIVE_UNIT_STORAGE.md`.

## FGIR export-table storage audit — archive 347

- [x] Measure the fixed export table and remaining `FgirProgram` size on the native ABI.
- [x] Audit every export-table reader/writer, `.fmod` preparation, linker merge boundary, and `FgirProgram` cleanup/reset path.
- [x] Confirm no program shallow-copy/clone path or retained export-table pointers require clone/invalidation handling.
- [x] Select only the outer export-name table for dynamic storage; keep the 256-symbol limit and 64-byte fixed-width names unchanged.
- [ ] Implement checked reserve/free lifecycle and parser duplicate/empty/256/257 boundary tests in the next archive.
- [ ] Run fmod semantics, ASan/UBSan leak checks, full native tests, and user-side WASM validation.

**Archive 347 result:** audit-only checkpoint; no C implementation or language behavior changed. On the measured native ABI, `FgirProgram` is 20,776 B and `exports[256][64]` occupies 16,384 B. A pointer plus capacity field is projected to reduce `sizeof(FgirProgram)` to 4,408 B (16,368 B saved) before allocating export records. Exports are read/written only in `flat_func.c`; `.fmod` preparation consumes the manifest before linker merge, and `flat_fgir_free()` is the common lifecycle endpoint. `optional_natives[32]` remains separate and out of scope. See `plans/57_FGIR_EXPORT_STORAGE_AUDIT.md`.


## FGIR dynamic export-table storage — archive 348

- [x] Replace only the fixed export-name table with an owned pointer and capacity; preserve fixed-width 64-byte records.
- [x] Add checked geometric reserve starting at one record and capped at 256; free/reset with the common FGIR lifecycle.
- [x] Preserve empty-symbol no-op, duplicate suppression, symbol truncation, 256-symbol maximum, and existing 257th-symbol diagnostic.
- [x] Add reserve/free lifecycle, parser 256/257/duplicate/empty, and `.fmod` 256-export/missing-definition regressions.
- [x] Run focused FGIR, fmod and native-use tests; run lifecycle and parser/fmod boundary checks under ASan/UBSan.
- [x] Run `make all -j2` and `make docs` (50 sections).
- [x] Complete the full default native suite and user-side Emscripten/WASM validation.

**Archive 348 implementation:** `sizeof(FgirProgram)` decreases from 20,776 B to 4,408 B (16,368 B saved). The export array starts with one 64-byte record and grows geometrically to the unchanged 256-symbol maximum; programs with no exports allocate no export records. Focused `flc`, `fmod` and `native_use` tests pass 39/39, and the additional maximum `.fmod` test passes independently. ASan/UBSan with leak detection passes the direct lifecycle harness; an ASan/UBSan `flc` build passes parser 256/257, max-256 `.fmod`, missing-export-definition and all 18 existing fmod cases (20/20). `make docs` passes with 50 sections. The user validated the archive on Termux: `make test` passed 1,165/1,165 in 2:36.745 and the complete `make fleditor-wasm-test` suite passed; WASM memory remained stable at 42,729,472 bytes after 100 runs. See `plans/58_FGIR_DYNAMIC_EXPORT_STORAGE.md`.


## FGIR optional-native union storage audit — archive 349

- [x] Measure `FgirProgram.optional_natives[32]`, record size, offsets, and projected pointer-plus-capacity layout on the native ABI.
- [x] Trace union construction, core-module filtering, duplicate suppression, first-seen ordering, alias handling, compiler serialization, and separate bytecode/runtime manifest ownership.
- [x] Audit `FgirProgram` initialization, reset, cleanup, linker failure paths, and shallow-copy/pointer-retention risks.
- [x] Select only the FGIR outer optional-native union for dynamic storage; keep per-unit declarations and `FlatBytecode.optional_natives[32]` unchanged.
- [x] Implement checked reserve/free lifecycle and union builder allocation-failure distinction.
- [x] Add lifecycle, dedup/order/core-filter, 32/33 boundary, FNAT serialization and decode regressions.
- [x] Run focused ASan/UBSan lifecycle and union checks, `make all -j2`, and `make docs`.
- [ ] Complete the full default native suite and user-side WASM validation.

**Archive 349 result:** audit-only checkpoint; no C implementation or runtime behavior changed. On the measured native ABI, `FgirProgram` is 4,408 B and its fixed optional-native table occupies 4,096 B (`FlatOptionalNativeDecl` is 128 B). A pointer plus capacity field projects to `sizeof(FgirProgram) == 320 B`, saving 4,088 B before allocating any manifest entries. The FGIR union is built once after linking; it excludes core modules, deduplicates by module name in first-seen order, and writes empty aliases. Source aliases remain in per-unit declarations. The separate `FlatBytecode.optional_natives[32]` table and FNAT bytecode representation remain out of scope. See `plans/59_FGIR_OPTIONAL_NATIVE_STORAGE_AUDIT.md`.

**Archive 350 implementation:** `FgirProgram.optional_natives` is now an owned dynamic array, allocated on the first unique non-core module and grown geometrically to 32. `sizeof(FgirProgram)` decreases from 4,408 B to 320 B (4,088 B saved). The union builder preserves core filtering, module-only deduplication, first-seen order, empty aliases, and commits the count only after successful completion. It distinguishes 33rd-module overflow (`-1`) from allocation failure (`-2`), and the linker emits separate diagnostics. `FlatBytecode.optional_natives[32]`, FNAT/FNUN layouts and VM behavior are unchanged. New `flc[18-19]` cover lifecycle/union boundaries and a compiler-to-bytecode decode round-trip. Focused `flc[1-19]`, `fmod`, and `native_use` pass 42/42; the direct lifecycle/union harness passes ASan/UBSan with leak detection. `make all -j2` passes. Full native and user-side WASM validation remain pending. See `plans/60_FGIR_DYNAMIC_OPTIONAL_NATIVE_STORAGE.md`.


## FLEditor WASM Task/Channel execution — archive 351

- [x] Reuse the existing `FlatRuntime` / `FlatTaskNativeBridge`; do not implement a JavaScript task emulator.
- [x] Add one-shot `flat_runtime_run_scheduled()` that creates a root task, drives the cooperative scheduler and returns the root result.
- [x] Route `flat_wasm_run()` through the scheduled runtime while preserving existing WASM C/JS API signatures and exit/termination behavior.
- [x] Ensure runnable children finish and leftover waiters are cancelled; release task VMs, task-held Channel references, open transactions and Channel records before runtime destruction.
- [x] Keep FLEditor WASM single-threaded; do not start pthreads or browser Web Workers.
- [x] Add three runnable examples in both `examples/task_channel/` and the FLEditor example library: parallel inventory, transaction rollback, and task result inspection.
- [x] Add `flvm[56]` for native one-shot runner result propagation and repeated cleanup; add a Node.js WASM smoke test for all three examples.
- [x] Update Task/Channel native docs and runtime model to distinguish direct VM execution, native FlatRuntime hosts and the FLEditor WASM adapter.
- [ ] Run the complete native suite and `make fleditor-wasm-test` on Termux after applying archive 351.

**Archive 351 implementation:** `Makefile.wasm` already contained the runtime, Channel, scheduler and native Task/Channel sources. The missing bridge was that `flat_wasm_run()` invoked `flat_vm_run_opts()` directly. It now uses `flat_runtime_run_scheduled()`, which owns a one-shot runtime/root task and performs deterministic task/Channel cleanup. The three FLEditor examples are included in `manifest.json`. `make all -j2` and `flvm[56]` pass locally; `emcc` is unavailable here, so the actual WASM rebuild and Node.js WASM smoke remain pending Termux validation. See `plans/61_FLEDITOR_WASM_TASK_CHANNEL_RUNNER.md`.


## Archive 352 — block-scoped panic `.any` and Task/Channel closeout

- Implemented `#panic.#target.any` as a general block-scoped panic handler, not a task-only feature.
- Runtime precedence: exact fault-site handler; `.any` for the faulting block; `.any` handlers for active caller blocks from nearest to outermost; global `#panic.any`.
- Explicit `PANIC` compilation now resolves the block-scoped `.any` before global fallback.
- Added regressions for a native panic in the owning block, a panic in a nested called block recovered by the caller, explicit `PANIC`, and a panic recovered inside a spawned child-task VM.
- FLEditor WASM Task/Channel integration from archive 351 is user-validated: `make fleditor-wasm-test` passed on Termux, and the user confirmed all three examples run in the browser.
- Archive 352 closes the planned v1.0 panic `.any` item. Archive 356 is the current DOM checkpoint. Event-driven task dispatch is a proposed future direction only; see plan 66. v2.0 cross-platform worker validation and v2.5 UI Runtime remain separate open work.


### Event-driven task dispatch update (archive 360)

The event broker now exposes per-subscription pending depth and wakes the runtime ready-queue wait primitive after successful event publication. This is notification plumbing only; automatic event-to-task dispatch and FlatL `task.spawnFor()` remain pending.

- Event-driven task dispatch: archive 361 adds the runtime primitive that turns one queued event into a normal runnable handler task with event-first positional binding; public `task.spawnFor()` and automatic subscription scheduling remain pending. See `66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md`.


### Event-driven Task dispatch (archive 368 checkpoint)

- [x] Unified FlatL subscription configuration in `task.spawnFor(..., options?, ...boundArgs)`.
- [x] Per-subscription `mode`, `maxActive`, `queueCapacity` and `overflow` options with documented defaults.
- [x] Implement `wait` backpressure, `dropOldest`, `dropNewest` and `error` overflow behavior in the runtime event broker.
- [x] Preserve C compatibility APIs and keep `task.spawnForMode()` / `task.spawnForLimit()` as compatibility helpers.
- [ ] Add host source adapters (sockets first), source-close/error lifecycle, and persistent FLEditor WASM sessions.


### Event-driven Task / WebSocket progress (archive 371)

- [x] Add a native WebSocket background reader and bridge lifecycle/frame events into the runtime broker using the shared `socket` source kind.
- [x] Preserve text/binary opcode in `{ opcode, data }` payloads; answer ping frames with pong; retry `wait` backpressure without entering the VM.
- [ ] Expose native FlatL `sockets.wsConnect()`, `sockets.wsSend()` and `sockets.wsClose()` over the host adapter and numeric socket ID registry.
- [ ] Validate a live handshake on a libcurl build that advertises `ws` and `wss`; the current environment's libcurl 8.10.1 does not advertise these protocols.
- [x] Add the browser WebSocket host bridge and Asyncify-driven FLEditor WASM event session (archive 381).

- [x] Runtime-owned numeric WebSocket registry and lifecycle API (archive 372).
- [ ] Expose WebSocket connect/send/close through the FlatL `sockets` native module.

- [x] Expose initial FlatL WebSocket operations through the runtime task bridge (`sockets.wsSupported`, `wsConnect`, `wsSend`, `wsClose`).
- [x] Validate a real loopback WebSocket handshake, runtime registry receive, and text/binary send round trips on a libcurl build with `ws`/`wss` enabled (archive 380; `flvm[73-74]`). The FlatL-level `task.spawnFor` flow remains a separate follow-up.


### WebSocket native API follow-up (archive 374)
- [x] Add binary WebSocket frame sending through `sockets.wsSendBinary(socketId, bytes)`.
- [x] Make connect timeout and inbound maximum frame size configurable in `sockets.wsConnect(url, connectTimeoutMs?, maxFrameBytes?)`.
- [x] Add live loopback text/binary WebSocket round-trip coverage through the runtime-owned registry; see `flvm[74]` and archive 380.


### Event-driven sockets — archive 375

- [x] Retain and replay the initial `socket/open` event when `wsConnect()` returns before `task.spawnFor()` subscribes.
- [x] Extend the loopback WebSocket integration harness to cover late open subscription plus text/binary client-server round trips.
- [ ] Execute the live loopback handshake and text/binary round trip on a libcurl build advertising `ws` and `wss`; current linked libcurl does not provide these protocols.
- [ ] Add bounded pre-subscription buffering for `receive` events if the API should guarantee delivery when peers send immediately after the handshake.
- [x] Add browser WebSocket bridge and Asyncify-driven FLEditor WASM event session (archive 381).


- [x] WebSocket event delivery before subscription: retain the one-shot `open` event and a bounded FIFO of early `receive` frames; apply explicit overflow behavior and surface hard failures as `socket/error`. See archive 376 in `66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md`.


### FLEditor WASM build correction — archive 377
- [x] Separate native libcurl/pthread WebSocket transport from browser HTTP Fetch at build time (`FLAT_WITH_WEBSOCKET`).
- [x] Keep `sockets` native handlers linkable in WASM and report WebSocket capability as unsupported rather than referencing native transport symbols.
- [x] Implement the browser JavaScript WebSocket host bridge and Asyncify-driven FLEditor WASM event session (archive 381).
- [ ] Verify `make fleditor-wasm` with the supported Emscripten SDK; `emcc` is unavailable in the current validation environment.


## WebSocket event pipeline sanitizer checkpoint — archive 378

- [x] Run repeated AddressSanitizer/leak-detection checks for the socket event adapter, WebSocket registry, transport contract and runtime event bridge.
- [x] Run repeated UndefinedBehaviorSanitizer checks for those paths and the FlatL sockets native bridge.
- [x] Re-run the focused `flvm[71-75]` regression group and build/docs.
- [x] Record user confirmation that the archive-377 FLEditor WASM build links successfully on Termux.
- [ ] Exercise the live WebSocket handshake, reader-thread receive and close races on a libcurl build advertising `ws`/`wss`.
- [ ] Add deterministic publish/subscribe/close/runtime-destroy race stress and run it under ThreadSanitizer where supported.

**Archive 378 result:** ASan passed three consecutive rounds for four focused C harnesses; the FlatL sockets native bridge passed once under ASan. UBSan passed three consecutive rounds for all five harnesses. No sanitizer diagnostics were emitted. `make -j2 all`, `make docs`, and `bin/run_tests 'flvm[71-75]' -v -e` passed. The linked libcurl does not advertise `ws`/`wss`, so live reader-thread network behavior remains outside this validation. See `plans/67_WEBSOCKET_EVENT_SANITIZER_VALIDATION.md`.


### WebSocket live transport round-trip — archive 380
- [x] Extend `flvm[74]` loopback server coverage through `FlatRuntime`'s socket registry: receive text and binary frames, send text and binary frames, verify client masking/opcodes/payload bytes, then observe close and clean up the runtime.
- [x] Validate on the current build with `bin/run_tests 'flvm[72-75]' -v -e`; live tests `flvm[73-74]` execute their local WebSocket server paths when libcurl advertises `ws`/`wss`, otherwise retain the explicit capability fallback.
- [ ] Add a full FlatL program-level `task.spawnFor` WebSocket round trip and a local `wss://` certificate test.


### Browser WebSocket backend and FLEditor async runtime — archive 381
- [x] Add a browser `WebSocket` adapter for FLEditor WASM, preserving the existing `FlatWsEventClient` interface and shared runtime socket registry/event broker.
- [x] Forward browser `open`, `message`, `error`, and `close` callbacks into the runtime; preserve binary payload bytes with `ArrayBuffer` and enforce `maxFrameBytes`.
- [x] Implement browser text/binary send and close without linking libcurl or requiring pthreads.
- [x] Keep the FLEditor WASM runtime alive while the root task is waiting by yielding with Asyncify and resuming the cooperative scheduler for browser events.
- [ ] Build and run the FLEditor WASM artifact with the user's Emscripten SDK; verify browser `ws://` and `wss://` handshakes, text/binary round trips, and runtime cleanup.
- [x] Add a browser-level integration test for event-driven FlatL `task.spawnFor` WebSocket handling (archive 385 harness; execution with Emscripten remains pending).

- [x] Add a headless Node.js 22+ WebSocket smoke for the FLEditor WASM build (browser WebSocket capability, local text/binary echo, clean close, and event-loop responsiveness).
- [x] Add the FlatL-level WASM event-session completion lifecycle: the one-shot runner remains alive while subscriptions/sockets/handlers are active, then drains after peer close (archives 383–385).


### WASM WebSocket E2E prerequisite — archive 383

The FLEditor one-shot WASM runner now keeps a completed root run alive while event subscriptions, WebSocket connections, or handler tasks remain. This is required for event-driven FlatL programs whose root registers `task.spawnFor()` handlers and then completes. Programs must stop subscriptions and close sockets to release the run. Next: add and execute the distinct `wasm_websocket_e2e.mjs` harness that drives FlatL handlers against a local Node WebSocket server; do not treat the existing JS-only smoke as an end-to-end FlatL transport test.

### WASM WebSocket E2E lifecycle follow-up — archive 384
- [x] Mark socket subscriptions closed when the socket emits its terminal `close` event.
- [x] Keep queued close notifications and already-dispatched handlers alive until they drain.
- [x] Prune closed-source subscriptions in the one-shot WASM runner after dispatch completion.
- [ ] Add the distinct Node.js `wasm_websocket_e2e.mjs` that executes FlatL `task.spawnFor()` handlers against a local WebSocket server.
- [ ] Run E2E with Emscripten and verify root completion, runtime teardown and no remaining callbacks.

### FlatL WebSocket client E2E — archive 385
- [x] Add a distinct Node.js WASM E2E that runs actual FlatL `task.spawnFor()` handlers for socket `open`, `receive`, and `close`.
- [x] Exercise text and binary traffic in both directions against a local dependency-free RFC6455 server.
- [x] Cover peer-initiated close and release of both event subscriptions and the runtime-owned socket registry entry.
- [x] Keep the JS-only WebSocket capability/echo smoke as a separate target.
- [ ] Run `make fleditor-wasm-websocket-e2e` with the Emscripten build and confirm successful root completion/runtime teardown on the user's Termux setup.
- [ ] Once the FlatL-level client E2E passes, proceed to the native WebSocket server/listener design and implementation. The server/listener is native-only; it is not expected to work in browser WASM.


### FlatL WebSocket client E2E close-handshake follow-up — archive 387
- [x] Make the local RFC6455 test server's close handling idempotent.
- [x] Ignore a late client close response after the server has already sent close and ended its TCP writable side.
- [ ] Rerun `make fleditor-wasm-websocket-e2e` on Termux and confirm the complete FlatL open/receive/close lifecycle.


## Native WebSocket server listener — archive 388

- [x] Add a native TCP listening-endpoint primitive with bind/listen, ephemeral-port discovery, timed accept, and explicit cleanup.
- [x] Add a `bin/run_tests` loopback listener test (`flvm[76]`).
- [x] Implement bounded HTTP Upgrade validation and RFC 6455 `Sec-WebSocket-Accept` generation.
- [ ] Implement masked client-frame parsing and server text/binary/control frame writing with bounded payloads.
- [ ] Add runtime-owned listener and accepted-client registries with race-safe stop/close lifecycle.
- [ ] Publish listener `connection` events and per-client `open`/`receive`/`close`/`error` through the shared `socket` source kind.
- [ ] Expose FlatL `sockets.wsListen()` / `sockets.wsStop()` and add FlatL-level multi-client loopback E2E coverage.
- [ ] Add TLS/WSS after the plain `ws://` listener is stable. Server listening remains native-only; browser WASM is not expected to bind TCP ports.

**Archive 388 boundary:** only the TCP listener primitive is implemented. Do not treat this milestone as WebSocket protocol or FlatL server support yet.

### Archive 389 — native WebSocket HTTP Upgrade
- [x] Validate GET/HTTP 1.1, Upgrade/Connection headers, WebSocket version 13 and the canonical 16-byte Base64 client key.
- [x] Compute `Sec-WebSocket-Accept` with the existing SHA-1 implementation and send the 101 response.
- [x] Keep the accepted peer descriptor intact across Windows 64-bit `SOCKET` and POSIX descriptors.
- [x] Add an RFC 6455 sample-key loopback test (`flvm[77]`).
- [x] Add masked client-frame parsing and server frame writing (`flvm[78]`); the handshake still does not establish a runtime-managed WebSocket client.

### Archive 390 — native WebSocket RFC 6455 frame layer
- [x] Add server frame writer with unmasked text, binary, close, ping and pong frames and 7/16/64-bit lengths.
- [x] Add masked client frame parser with RSV/opcode/control validation and canonical extended lengths.
- [x] Reassemble fragmented text/binary messages while handling interleaved ping/pong/close control frames.
- [x] Validate UTF-8 text and close reasons; enforce caller-provided maximum message size.
- [x] Add `flvm[78]` coverage for fragmentation, ping/pong, 16-bit payload and server frame output.
- [ ] Add absolute operation deadlines, runtime-owned client lifecycle/event publication, and FlatL `sockets.wsListen()` / `sockets.wsStop()`.

**Archive 390 boundary:** native TCP + HTTP Upgrade + caller-owned RFC 6455 frame I/O are implemented. Runtime registry, event broker integration, FlatL APIs, TLS/WSS, and a multi-client FlatL E2E remain pending.


### Archive 391 — native WebSocket server registry lifecycle
- [x] Add an owning registry for listener and accepted-peer handles with monotonic numeric IDs.
- [x] Add registry operations for listen, accept, HTTP Upgrade, send, receive, peer close and listener close.
- [x] Serialize receive operations and peer writes; automatic PONG/CLOSE responses use the same send lock as explicit sends.
- [x] Interrupt blocking accept/receive operations during close and wait for active operations before releasing descriptors.
- [x] Add `flvm[79]` for closing a listener during an in-flight blocking accept.
- [ ] Connect the transport registry to FlatRuntime's generic `socket` event-source adapter and scheduler wakeup mechanism.
- [ ] Add a host I/O reactor; do not introduce one thread per connection or execute FlatL blocks on I/O threads.
- [ ] Expose FlatL `sockets.wsListen()` / `sockets.wsStop()` and add multi-client FlatL E2E coverage.

**Archive 391 boundary:** transport ownership and teardown are implemented, but this registry is not yet FlatRuntime-owned and does not publish Task events. Accept and receive are host-driven; there is no background I/O reactor. See `plans/70_WEBSOCKET_SERVER_REGISTRY_LIFECYCLE.md`.

## Native WebSocket server / generic I/O checkpoint — archive 392

Archive 392 adds the reusable `FlatIoReactor` readiness API with POSIX `poll`
and Windows `WSAPoll` backends, plus cross-thread wake channels. It also fixes
a scheduler wakeup gap: successful runtime event publication and handler
subscription replay now wake worker-mode schedulers after releasing the runtime
lock. `flvm[80]` covers reactor readiness/modify/remove/wake and `flvm[81]`
proves an idle worker dispatches an externally published event. This is not yet
a FlatRuntime-owned WebSocket server or a background accept/read/write loop.
The next step is to define the server-side event payloads and bridge reactor
readiness to the transport registry while preserving registry ownership,
backpressure, and scheduler-only VM execution. Optimized epoll/kqueue/IOCP
backends remain future work.

### Archive 393 — FlatRuntime-owned WebSocket server resources
- [x] Make native FlatRuntime own one WebSocket registry and one generic I/O reactor.
- [x] Add runtime-scoped C wrappers for listen, accept, upgrade, send, receive and close operations.
- [x] Reject new listener/peer I/O operations after runtime shutdown begins while retaining explicit close operations.
- [x] Destroy the server registry before the reactor during runtime teardown; verify implicit listener cleanup.
- [ ] Register listener descriptors with the reactor and add a single runtime-owned I/O service thread.
- [ ] Implement nonblocking accept and incremental HTTP Upgrade/frame state machines.
- [x] Add a bounded per-peer nonblocking outbound queue with partial writes and WRITE readiness.
- [ ] Route automatic PONG/CLOSE responses through the outbound queue and publish peer lifecycle/data events to the socket event broker.

**Archive 393 boundary:** FlatRuntime now owns the registry and reactor resources, but the wrappers still delegate to the synchronous registry. No server descriptor is registered with the reactor yet, and no background I/O loop or FlatL `sockets.wsListen()` exists. See `plans/72_RUNTIME_OWNED_WEBSOCKET_SERVER.md`.

### Archive 394 — single-thread I/O service foundation
- [x] Add reusable `FlatIoService` above `FlatIoReactor`, with one optional owner thread.
- [x] Dispatch readiness callbacks outside service locks; callbacks must never execute VM code.
- [x] Add thread-safe registration mutation, wake, idempotent stop and join.
- [x] Add `flvm[83]` for readiness dispatch, token delivery, removal and shutdown.
- [ ] Integrate the service into `FlatRuntime` and register listener descriptors.
- [ ] Implement nonblocking accept and incremental HTTP/WebSocket parsing.


## WebSocket server build correction — archive 395 (2026-11-28)

The native WebSocket server is now gated independently from WebSocket client
support. `FLAT_WITH_WS_SERVER` defaults on for native builds and off for
`FLAT_WASM_BUILD`, allowing browser WASM to retain its JavaScript WebSocket
client without linking native listener/registry/reactor symbols. The runtime
server C API returns unsupported (`-1`) when the native server capability is
disabled. Regression coverage is `flvm[84]`; the isolated runtime lifecycle
harness `flvm[15]` explicitly disables the server capability because it links
only the runtime lifecycle sources.


## Archive 396 — FlatRuntime I/O service and nonblocking accept

- [x] Replace FlatRuntime's direct `FlatIoReactor` ownership with `FlatIoService`.
- [x] Lazily start one runtime-owned I/O thread when the first WebSocket listener is created.
- [x] Make listener sockets nonblocking and register READ readiness using monotonic listener IDs as tokens.
- [x] Accept connections from the I/O callback in bounded batches (32 per callback).
- [x] Queue accepted `(listener_id, peer_id)` pairs in a bounded runtime queue (1024).
- [x] Add nonblocking `flat_runtime_ws_server_next_peer()` and preserve `accept()` as a queue-backed waiting wrapper.
- [x] Remove listener readiness registration before closing its registry entry; join the service before registry teardown.
- [ ] Add incremental nonblocking HTTP Upgrade and per-peer WebSocket frame state machines.
- [x] Add a bounded per-peer nonblocking outbound queue with partial writes and WRITE readiness.
- [ ] Route automatic PONG/CLOSE responses through the outbound queue and publish peer lifecycle/data events to the socket event broker.

**Archive 396 boundary:** listener acceptance is now readiness-driven and nonblocking. Accepted peers are still handled by the synchronous HTTP Upgrade and frame APIs. There is no per-peer reactor registration, incremental parser, outgoing queue, or FlatL `sockets.wsListen()` yet. See `plans/73_RUNTIME_IO_SERVICE_THREAD.md` and `doc_src/WEBSOCKET_SERVER.md`.


## Archive 397 — WebSocket peer mutex lifetime fix

- [x] Keep per-peer send/receive mutexes initialized after `close_peer()` because the closed peer record remains in the registry.
- [x] Make `registry_destroy()` the sole final owner of per-peer mutex destruction.
- [x] Preserve `flvm[85]` coverage for explicitly closed peers followed by runtime destruction, including one peer left open for teardown.
- [ ] Continue with incremental nonblocking HTTP Upgrade and per-peer WebSocket frame state machines.


### Archive 399 — incremental nonblocking HTTP Upgrade transport
- [x] Add an opaque per-handshake state object with begin/step/destroy lifecycle.
- [x] Parse bounded HTTP Upgrade requests incrementally without waiting in `step()`.
- [x] Handle partial 101 response writes and preserve pipelined WebSocket frame bytes.
- [x] Restore the peer socket's original blocking mode when the state is destroyed.
- [x] Add `flvm[86]` coverage for no-data readiness, split headers, accept-key output and pipelined bytes.
- [ ] Store upgrade state in registry/runtime peer records and drive it from `FlatIoService` READ/WRITE readiness.
- [ ] Add handshake deadlines, nonblocking frame parsing/writing, outgoing queues/backpressure, event publication and FlatL server APIs.

**Archive 399 boundary:** the incremental HTTP Upgrade engine is implemented and tested at the transport layer, but is not yet integrated with the runtime I/O service. The existing runtime upgrade wrapper remains synchronous. See `plans/75_RUNTIME_WS_INCREMENTAL_UPGRADE.md`.


## Archive 400 — runtime-driven nonblocking WebSocket HTTP Upgrade

- [x] Attach an incremental `FlatWsServerUpgrade` state to registry-owned peers.
- [x] Drive request reads and partial 101 response writes from `FlatIoService`
  READ/WRITE readiness, without blocking the service thread.
- [x] Separate listener and peer registration tokens with a high-bit namespace.
- [x] Publish peer IDs only after the HTTP Upgrade response is fully written;
  keep the explicit upgrade wrapper idempotent for compatibility.
- [x] Serialize peer close with readiness-interest changes and destroy pending
  upgrade state only after the service thread has joined.
- [x] Add `flvm[87]` for independent progress of multiple handshakes and
  mid-handshake runtime teardown.
- [ ] Add handshake deadlines and incremental per-peer WebSocket frame parsing
  and writing.
- [ ] Add bounded outgoing queues/backpressure and publish peer lifecycle/data
  events through the runtime socket event source.
- [ ] Expose FlatL `sockets.wsListen()` / `sockets.wsStop()` APIs.

**Archive 400 boundary:** HTTP Upgrade is now driven by the runtime I/O service;
peer frame I/O remains synchronous and no server events or FlatL listener APIs
are exposed yet. See `plans/75_RUNTIME_WS_INCREMENTAL_UPGRADE.md` and
`doc_src/WEBSOCKET_SERVER.md`.


### Archive 401 — incremental WebSocket frame decoder
- [x] Add a socket-independent incremental RFC 6455 frame reader with exact
  consumed-byte reporting and one-event-per-feed semantics.
- [x] Validate masking, opcodes, RSV bits, canonical payload lengths, control
  frames, close payloads, UTF-8 text, and configured message limits.
- [x] Reassemble fragmented data messages while permitting interleaved control
  frames; expose PING/PONG/CLOSE events to the caller.
- [x] Add `flvm[88]` for split input, fragmentation, control interleaving,
  extended lengths, and protocol-error cases.
- [ ] Integrate frame readers into registry-owned peers and drive them from
  `FlatIoService` READ readiness.
- [ ] Add bounded receive queues and nonblocking outgoing frame queues with
  partial-write handling and backpressure.
- [ ] Publish server peer/message events through the runtime socket event source
  and expose FlatL `sockets.wsListen()` / `sockets.wsStop()`.

**Archive 401 boundary:** incremental frame decoding is implemented and tested
as a transport primitive, but the runtime still uses synchronous peer send and
receive APIs. The decoder intentionally reports control events rather than
writing PONG/CLOSE responses; runtime-owned queues and READ/WRITE integration
are the next step. See `plans/76_RUNTIME_WS_INCREMENTAL_FRAMES.md`.

### Archive 402 — runtime-driven WebSocket frame input
- [x] Attach per-peer incremental frame readers after HTTP Upgrade.
- [x] Drive nonblocking frame reads from `FlatIoService` READ readiness.
- [x] Preserve unconsumed input and queue complete data/control events with a
  1024-event runtime bound.
- [x] Add host polling API `flat_runtime_ws_server_next_event()` and retain
  compatibility receive semantics through the runtime event queue.
- [ ] Add nonblocking outbound queues, partial writes and backpressure.
- [ ] Bridge peer/message lifecycle into the runtime socket event broker and
  expose FlatL `sockets.wsListen()` / `sockets.wsStop()`.

**Archive 402 boundary:** incoming frame decoding is runtime-driven; outbound
writes remain synchronous, and FlatL event publication/listener APIs are not
yet implemented. See `plans/76_RUNTIME_WS_INCREMENTAL_FRAMES.md`.

### Archive 403 — complete native FLVM harness object-cache coverage
- [x] Route `flvm[81]`, `flvm[82]`, `flvm[85]`, `flvm[87]` and `flvm[89]` through the existing `FLVM_TEST_COMMON_OBJ` cache.
- [x] Keep each harness source compiled and linked independently; preserve all test assertions and runtime behavior.
- [x] Preserve configuration-keyed object directories and generated header dependency files.
- [x] Confirm cold-cache and warm-cache full-suite timings on Termux (3:52.253 first run; 2:52.667 warm run, 1208/1208 passing).

**Archive 403 boundary:** this is a Makefile/test-infrastructure optimization only. The first invocation builds the shared object cache; subsequent runtime integration harnesses should only compile their own test source and link cached common objects. See `plans/54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md`.


### Archive 404 — runtime WebSocket outbound queue
- [x] Add per-peer encoded-frame FIFO queues bounded to 4 MiB and 256 frames.
- [x] Add nonblocking partial writes with a 64 KiB per-callback budget and exact offsets.
- [x] Toggle reactor WRITE interest only while queued frames remain.
- [x] Expose `flat_runtime_ws_server_send_queued()` with explicit backpressure.
- [x] Preserve synchronous `flat_runtime_ws_server_send()` for compatibility.
- [x] Add `flvm#90` for oversized-frame rejection and multi-megabyte delivery to a delayed reader.
- [ ] Queue automatic control responses and implement close-after-flush behavior.
- [ ] Publish WebSocket lifecycle/data events through the runtime event broker and expose FlatL server natives.

**Archive 404 boundary:** explicit queued server sends are readiness-driven and bounded. Existing synchronous send and legacy automatic PONG/CLOSE behavior remain for compatibility; automatic control responses are not yet routed through the queue. No FlatL server listener API is exposed yet. See `plans/77_RUNTIME_WS_OUTBOUND_QUEUE.md`.


### Archive 405 — automatic WebSocket control replies and close-after-flush

- [x] Route automatic PONG and CLOSE responses through the bounded nonblocking
  outbound queue.
- [x] Preserve FIFO ordering and reject new sends once CLOSE is queued.
- [x] Close peer descriptors only after queued data and the CLOSE response
  have flushed; continue publishing control events to the host.
- [x] Update the compatibility receive wrapper to avoid duplicate replies.
- [x] Add `flvm#91` for control reply and close lifecycle behavior.
- [ ] Add global runtime outbound-memory accounting and publish WebSocket
  lifecycle/data events through the runtime socket event broker.
- [ ] Expose FlatL `sockets.wsListen()` / `sockets.wsStop()` server natives.

**Archive 405 boundary:** control replies and the close handshake are fully
reactor-driven, but outbound memory is still bounded per peer rather than
across the whole runtime. FlatL server listener natives and event-broker
publication remain future work.

### Archive 406 — runtime-wide WebSocket outbound memory budget
- [x] Add a per-runtime aggregate limit of 16 MiB / 1024 outbound frame
  reservations, in addition to the existing per-peer 4 MiB / 256 frame limits.
- [x] Reserve memory accounting before frame allocation and release it only
  after full flush or peer queue cleanup.
- [x] Preserve bounded partial writes and close-after-flush behavior.
- [x] Add `flvm#92` for cross-peer aggregate backpressure and budget recovery.
- [ ] Publish peer lifecycle and data events through the runtime socket event
  broker and expose FlatL `sockets.wsListen()` / `sockets.wsStop()`.

**Archive 406 boundary:** outbound queue memory is bounded per peer and per
runtime. Runtime event-broker publication and FlatL server listener natives
remain the next major integration layer. See `plans/77_RUNTIME_WS_OUTBOUND_QUEUE.md`.


### Archive 407 — native WebSocket server event-broker integration
- [x] Publish peer OPEN, TEXT/BINARY RECEIVE, ERROR and CLOSE events through
  the common runtime `socket` event broker without running VM code in the I/O
  callback.
- [x] Keep a bounded scheduler-side native event queue with WAIT backpressure
  retry and wake-up when subscriber capacity is freed.
- [x] Allocate client and server event source IDs from one runtime-wide
  namespace and expose the server peer-to-source mapping.
- [x] Add `flvm#93` for lifecycle/data/error publication and source ID mapping.
- [ ] Expose FlatL `sockets.wsListen()` / `sockets.wsStop()` and define
  listener/peer handle and accept semantics.

**Archive 407 boundary:** the server now publishes lifecycle/data events through
the generic socket broker, and the reactor remains native-only. FlatL server
listener natives and their end-to-end examples remain the next layer.


### Archive 408 — FlatL WebSocket listener natives
- [x] Add `sockets.wsListen(host, port, backlog?)` and `sockets.wsStop(listenerId)`
  through the runtime-owned native task bridge.
- [x] Extend `flvm#75` to run a real loopback listener start/stop task.
- [ ] Expose accepted peer handles and event source IDs to FlatL tasks.
- [ ] Add language-level peer send/close and server end-to-end examples.


### Archive 409 — FlatL WebSocket listener connection event source
- [x] Add `sockets.wsSource(listenerId)` to expose a stable listener event source.
- [x] Publish `socket/connection` with `{listenerId, peerId, sourceId}` after the
  HTTP Upgrade response is fully flushed.
- [x] Allocate listener and peer event source IDs from the same runtime-wide
  socket source allocator.
- [x] Retain pre-subscription listener connection events using the bounded
  socket replay queue, including the 256-per-source / 4096-total limits.
- [x] Add `flvm#94` for a real FlatL listener + loopback HTTP Upgrade +
  `task.spawnFor()` connection event round trip.
- [x] Expose FlatL peer TEXT/BINARY send and graceful close operations backed
  by the nonblocking outgoing queue.
- [x] Add a real FlatL listener/connection handler test that verifies TEXT,
  BINARY and CLOSE frame order over loopback.
- [x] Add a native WebSocket TEXT echo example and document queue/backpressure
  semantics for all server peer operations.

**Archive 409 boundary:** FlatL could discover each accepted peer through the
listener's `connection` event and subscribe to its peer event source. Archive 411
completes the server peer send/close native layer.


### Archive 410 — Native sockets API reference completeness

- [x] Audit the registered `sockets` native functions against `src/lib/mod_sockets.c` and `src/lib/native_registry.c`.
- [x] Organize the reference by WebSocket client API, native server listener API, and event delivery.
- [x] Document every currently registered function with signature, arguments, return value, behavior, errors and examples.
- [x] Clarify client/server handle separation and that server peer send/close are not yet exposed as FlatL natives.
- [x] Correct stale archive 408/409 boundary notes and distinguish client capability (`wsSupported`) from server build support.
- [ ] Expose FlatL server peer send/close operations and add a complete multi-client echo example.

**Archive 410 boundary:** this is a documentation-completeness update only; it does not add native functions or change runtime behavior. The reference now documents the exact eight functions registered by the `sockets` module.


### Archive 411 — FlatL WebSocket server peer send and close
- [x] Add `sockets.wsServerSend(peerId, message)` for nonblocking TEXT frames.
- [x] Add `sockets.wsServerSendBinary(peerId, bytes)` for binary-safe BINARY frames.
- [x] Add `sockets.wsServerClose(peerId)` with CLOSE-after-flush semantics.
- [x] Return `false` on bounded-queue backpressure without blocking the VM;
  preserve native errors for invalid/closed peers.
- [x] Validate UTF-8 before queueing TEXT payloads.
- [x] Add `flvm#95` for a real FlatL connection handler that queues TEXT, BINARY
  and CLOSE and verifies wire order from a loopback client.
- [x] Add `examples/websocket_server_echo.fl` and update the Native Sockets
  reference with all eleven registered functions.

**Archive 411 boundary:** FlatL can now accept WebSocket peers, subscribe to their
lifecycle/data events, queue TEXT/BINARY replies without blocking, and request a
graceful CLOSE. A complete multi-client echo example is included; the example
uses the standard runtime event model and does not execute VM code on the I/O
thread.

### Archive 412 — FlatL multi-client WebSocket peer sessions
- [x] Add a complete native FlatL multi-client example with one independent set of event subscriptions per accepted peer.
- [x] Demonstrate binding each `peerId` to its peer event handlers and routing each TEXT reply back to the originating peer.
- [x] Add `flvm#96` with three simultaneous loopback clients, independent TEXT echo verification, and graceful client CLOSE handshakes.
- [x] Update the sockets reference to distinguish the multi-client session pattern from the single-peer API examples.

**Archive 412 boundary:** FlatL can now demonstrate and test several simultaneous WebSocket peers with independent subscriptions and isolated replies. Listener/peer state introspection remains a separate API design item; no new state-query native is introduced in this archive.


### Archive 413 — FlatL WebSocket lifecycle state introspection
- [x] Add `sockets.wsListenerState(listenerId)` with `listening`, `closing`, `closed`, and `unknown` states.
- [x] Add `sockets.wsPeerState(peerId)` with `handshaking`, `open`, `closing`, `closed`, `failed`, and `unknown` states.
- [x] Keep closed registry records queryable until runtime destruction so closed and unknown IDs remain distinguishable.
- [x] Add `flvm#97` for FlatL-visible state strings and real loopback lifecycle transitions.
- [x] Add `examples/websocket_server_state.fl` showing listener and peer state queries.
- [x] Document snapshot semantics and the distinction between peer/listener IDs and event source IDs.

**Archive 413 boundary:** this increment adds read-only lifecycle introspection. It does not add peer enumeration, listener enumeration, or resource ownership changes.


### Archive 414 — WebSocket listener peer enumeration
- [x] Add `sockets.wsListenerPeers(listenerId)` returning a snapshot LIST of live peer IDs for a known listener.
- [x] Synchronize registry enumeration, exclude closed/shutting-down peers, and handle concurrent growth with bounded retries.
- [x] Add FlatL integration test `flvm#98` and update native sockets documentation.
- [x] Validate with `make -j2 all`, `make docs`, and `flvm[75,85-98]` (15/15).


### Archive 415 — alternating test-runner suite colors
- [x] Alternate successful progress dots between green and cyan whenever the selected suite changes, starting with green.
- [x] Apply suite-based color alternation in both compact and `--each` output modes.
- [x] Keep failure markers red and skip markers yellow.
- [x] Detect terminal output and disable ANSI color when stdout is redirected, `NO_COLOR` is present, or `TERM=dumb`.
- [x] Document the progress-color behavior in `doc_src/TOOLCHAIN.md`.

**Archive 415 boundary:** this is a test-runner presentation change only. Test discovery, ordering, filtering, execution, exit status, and summary counts are unchanged.


### Archive 416 — Listener-wide graceful WebSocket shutdown
- [x] Add `sockets.wsServerCloseAll(listenerId)` to stop accepting new peers and queue CLOSE for every live upgraded peer.
- [x] Make partial backpressure explicit (`false`) and the operation retryable without disturbing peers already closing.
- [x] Close peers that are still handshaking/failed at the transport layer because they cannot receive a WebSocket CLOSE frame.
- [x] Add `flvm#99` with three simultaneous clients and verify all receive CLOSE plus all peer close events.
- [x] Add `examples/websocket_server_shutdown.fl` and document shutdown boundary, retry behavior, and listener state.

**Archive 416 boundary:** `wsServerCloseAll()` is a listener-wide shutdown operation: it closes the listener immediately, then gracefully drains all currently upgraded peers. Individual `wsServerClose(peerId)` continues to leave the listener active.


### Archive 417 — test-runner suite boundary marker
- [x] Print `;` for the first successful test in each suite and `.` for subsequent successes.
- [x] Keep marker state independent per suite and ignore skips/failures when deciding the first success.
- [x] Preserve green/cyan suite alternation in compact and `--each` modes; document progress markers.


### Archive 418 — WebSocket listener shutdown concurrency stress
- [x] Add `flvm#100` with twelve simultaneous loopback peers and one remote TCP disconnect immediately before shutdown.
- [x] Invoke `wsServerCloseAll()` from every peer-open callback to verify repeated/idempotent shutdown calls.
- [x] Verify the remaining eleven clients receive CLOSE, all twelve peers publish close events, and the listener remains `closed`.
- [x] Document disconnect-vs-shutdown behavior and the stress-test boundary.

**Archive 418 boundary:** this increment adds regression coverage for concurrent peer teardown and repeated listener shutdown. It does not change the sockets API or claim deterministic outbound-queue backpressure coverage.


### Archive 419 — scheduler-managed task.sleep timers
- [x] Add `task.sleep(milliseconds)` with integer range 0–604800000 ms and monotonic deadlines.
- [x] Suspend only the current task; keep other runnable tasks schedulable and avoid per-task threads/busy-wait.
- [x] Wake due tasks in both cooperative and native worker-pool scheduling.
- [x] Reject sleep while the task owns a Channel transaction.
- [x] Add `flvm#101` for timer interleaving, zero-duration yield, invalid ranges, Channel-transaction rejection, and worker-pool wakeup.
- [x] Add the timer example to the FLEditor Task/Channel manifest and extend the cooperative WASM smoke coverage and native scheduled-runner test `flvm#56`.
- [x] Add the browser-capable request/ACK client to the FLEditor example manifest.
- [x] Add FlatL WebSocket request/ACK server/client examples with message IDs, serial per-peer processing, duplicate suppression, timeout, bounded retry, and server close-time Channel cleanup.
- [x] Add `flvm#102` with two real loopback requests sharing one message ID; verify two ACK frames, one application processing pass, and peer Channel cleanup.

**Archive 419 boundary:** this increment adds a general-purpose scheduler timer primitive and uses it to demonstrate an application-level WebSocket ACK protocol. It does not add transport-level delivery guarantees: an ACK is an application message, and successful `wsSend`/`wsServerSend` only reports queue/transport acceptance according to each API's documented behavior.


### Archive 420 — deterministic WebSocket close-all backpressure recovery
- [x] Add a test-only runtime hook to pause WRITE readiness for one peer; keep the hook absent from production builds and public APIs.
- [x] Add `flvm#103` to fill one peer's bounded queue deterministically while a second peer remains writable.
- [x] Verify the first `wsServerCloseAll()` attempt returns partial backpressure after queuing CLOSE for the unblocked peer.
- [x] Resume the blocked peer, drain its accepted frames, retry shutdown, and verify it receives exactly one CLOSE.
- [x] Verify repeated close-all calls do not emit duplicate CLOSE frames and all peer records reach `closed`.
- [x] Document a `task.sleep()`-based retry pattern that yields instead of busy-waiting.

**Archive 420 boundary:** this increment adds deterministic regression coverage for the existing retryable close-all contract. No production WebSocket API or queue limit is changed; the WRITE pause/resume seam exists only in `FLAT_RUNTIME_TESTING` builds.

### Archive 421 — runtime-wide WebSocket backpressure during multi-peer shutdown
- [x] Extend the test-only WRITE-readiness pause seam to hold multiple peers simultaneously; keep it absent from production builds and public APIs.
- [x] Add `flvm#104` with six simultaneous peers and deterministically fill four per-peer queues to the exact 16 MiB runtime aggregate limit.
- [x] Verify another peer's send and the first `wsServerCloseAll()` both report aggregate backpressure.
- [x] Close two full peers and verify their queued allocations are released so a retry can queue CLOSE for two previously empty peers while still reporting partial backpressure for the remaining full peers.
- [x] Close the remaining full peers, retry shutdown, and verify already-closing peers do not receive duplicate CLOSE frames.
- [x] Verify two graceful CLOSE frames, four transport EOFs, final peer states, and runtime/task cleanup.
- [x] Update WebSocket server and native sockets documentation.

**Archive 421 boundary:** no production queue limits or public socket APIs change. The change expands only the test-build pause/resume seam and adds deterministic coverage for the existing runtime-wide 16 MiB / 1024-frame budget, release-on-peer-close behavior, and retryable listener shutdown.


### Archive 422 — WebSocket runtime destruction and I/O callback quiescence
- [x] Add a `FLAT_RUNTIME_TESTING`-only hook that can pause one peer's I/O callback at entry; do not expose it in production APIs.
- [x] Add `flvm#105` to prove `flat_runtime_destroy()` waits for an already-entered I/O callback before destroying runtime-owned registry state.
- [x] Add repeated teardown cycles with queued outbound frames, a partially completed `wsServerCloseAll()`, one peer already `closing`, and another still `open`.
- [x] Verify runtime destruction closes listener/peer descriptors and releases pending outbound queues without requiring individual peer/listener close calls.
- [x] Document the distinction between graceful close-all draining and forceful runtime teardown.

**Archive 422 boundary:** no production WebSocket API, queue limit, or teardown ordering is changed. The new synchronization seam exists only in `FLAT_RUNTIME_TESTING` builds. The tests validate the existing order: stop/join the I/O service first, then destroy registry-owned peers, listeners, and queued frames. Runtime destruction is not a substitute for graceful CLOSE delivery; applications that require a WebSocket CLOSE frame must complete `wsServerCloseAll()` retries before destroying the runtime.


### Archive 423 — WebSocket outbound allocation-failure recovery
- [x] Add one-shot fault injection for encoded-frame allocation after aggregate budget reservation.
- [x] Add one-shot fault injection for outbound queue-node allocation after frame encoding.
- [x] Verify both failures release the aggregate reservation and peer operation reference.
- [x] Verify a retry on the affected peer succeeds and a second peer remains usable.
- [x] Keep the fault seam out of the FlatL native API and expose its declaration only to testing builds.
- [x] Add `flvm#106` and document the failure/rollback contract.

**Archive 423 boundary:** this increment validates allocation rollback in the queued WebSocket send path. It does not change the production transport, queue limits, public API, or I/O reactor error policy. Frame-write errors and reactor registration/modify failures remain separate fault-injection targets for a later audit.

### Next networking direction — general sockets beyond WebSocket
The current FlatL `sockets` native surface in `src/lib/mod_sockets.c` and
`include/flat_sockets_native.h` is WebSocket-specific (`wsConnect`, `wsSend`,
`wsListen`, `wsServerSend`, peer/listener state and related operations). The
portable `FlatIoReactor`, runtime event broker, and I/O service provide reusable
infrastructure, but they are not yet a general TCP/UDP socket API.

The next networking track is [80 — Raw TCP/UDP socket transports](80_RAW_SOCKET_TRANSPORTS.md).
Start with an inventory and contract design, then implement the raw transport
primitives independently of WebSocket framing:
- TCP client connect, stream receive/send, half-close and full close;
- TCP server listen/accept using runtime-owned numeric handles;
- UDP bind/send-to/receive-from datagrams;
- bounded inbound/outbound queues and explicit backpressure;
- readiness events through the existing `sourceKind='socket'` event model;
- deterministic ownership, cancellation and runtime teardown;
- POSIX, Windows and WASM capability boundaries.

Do not force TCP streams or UDP datagrams through WebSocket message semantics.
Reuse the reactor/event infrastructure where appropriate, while keeping
transport-specific framing, buffering, and lifecycle contracts separate.


### Archive 424 — raw TCP/UDP contract and deferred sync design
- [x] Define the raw TCP client/server API and asynchronous lifecycle.
- [x] Specify TCP byte-stream semantics, arbitrary receive chunks, partial OS writes, EOF and write-half shutdown.
- [x] Define UDP bind/send-to/receive-from semantics with preserved datagram boundaries and sender metadata.
- [x] Define numeric runtime-owned handles, bounded queues, backpressure, DNS/timeout behavior, cancellation and teardown.
- [x] Decide to keep raw TCP/UDP registries separate from the WebSocket registry initially.
- [x] Record the proposed scheduler-aware Mutex, WaitGroup, Once, Atomic and RWLock design in `plans/81_SYNC_PRIMITIVES.md`, explicitly deferred behind TCP/UDP.

**Archive 424 boundary:** design and roadmap only. No raw TCP/UDP transport, FlatL native API, synchronization primitive, or runtime behavior is implemented in this increment. The next implementation step is 80.2: native nonblocking TCP transport foundation and focused loopback tests.


### Archive 425 — raw TCP native foundation (80.2, partial)
- [x] Add a portable C transport layer for nonblocking IPv4/IPv6 TCP sockets.
- [x] Add numeric address parsing, connect/listen/accept, byte reads/writes, write-half shutdown, socket error/address inspection, and close.
- [x] Add a bounded all-or-nothing stream ring buffer with peek/read and wraparound.
- [x] Add `flvm#107` for real IPv4 loopback client/server transfer, binary-safe payloads, half-close and bounded-buffer behavior.
- [x] Document the distinction between the C foundation and the not-yet-implemented FlatL/runtime API.
- [ ] Complete refused-connect and additional error-path coverage.
- [ ] Validate Winsock on Windows; integrate runtime-owned socket records, event sources, resolver workers and cancellation in 80.3.

**Archive 425 boundary:** TCP C primitives and a bounded ring buffer are implemented and tested on the current POSIX host. They are not yet linked into `FlatRuntime`, exposed as FlatL natives, or integrated with `FlatIoService`. DNS remains deliberately outside this low-level layer because synchronous name resolution would block; 80.3 must provide the bounded asynchronous resolver path. UDP is not started in this archive.


### Archive 426 — raw TCP runtime server/event bridge (80.3, partial)
- [x] Add runtime-owned TCP listener and accepted-peer registry separate from WebSocket.
- [x] Reuse the runtime-wide socket event-source ID allocator.
- [x] Keep raw TCP and its I/O service in the core build, independent of optional HTTP (`http=0` build verified).
- [x] Register listeners/accepted peers with a dedicated nonblocking `FlatIoService`.
- [x] Publish listener `connection` and peer `open`/`receive`/`close`/overflow `error` events; preserve binary-safe receive chunks and explicit EOF.
- [x] Add bounded outbound queues (1 MiB per peer, 16 MiB aggregate), partial-write flushing and write-half shutdown.
- [x] Join the TCP I/O service and release descriptors/queues on runtime teardown.
- [x] Add `flvm#108` for runtime listener/event/address/data/EOF behavior, per-peer outbound backpressure, and teardown of an intentionally still-open accepted peer.
- [ ] Add client connect, bounded asynchronous DNS, timeout/cancellation and FlatL native bridge.
- [ ] Add inbound publication pause/retry, multi-client stress, fault injection and Windows validation.

**Archive 426 boundary:** the raw TCP server path is now runtime-owned and event-driven through the C API, but it is not yet exposed to FlatL programs. The peer `open` event preserves the existing socket adapter's one-shot null-notification contract; the listener `connection` event carries peer metadata. The current inbound overflow policy is explicit peer closure if the event broker refuses publication. TCP client connect and UDP are not implemented.


### Archive 427 — raw TCP FlatL server natives (80.3, server API increment)
- [x] Add runtime task-bridge callbacks for TCP listener/source/port/stop, peer send/shutdown/close and state inspection.
- [x] Expose `sockets.tcpListen`, `tcpSource`, `tcpBoundPort`, `tcpStop`, `tcpSend`, `tcpShutdownWrite`, `tcpClose`, `tcpPeerState` and `tcpListenerState`, with the native module available even when optional HTTP/WebSocket support is disabled.
- [x] Preserve byte-exact TCP payloads, including embedded NUL and non-UTF-8 bytes; `tcpSend` reports bounded backpressure as `false`.
- [x] Add `flvm#109` for listener/source/ephemeral-port/state lifecycle through the FlatL VM.
- [x] Add `flvm#110` for a real binary-safe loopback echo driven by `task.spawnFor` connection and receive subscriptions.
- [x] Add `examples/raw_tcp_server_echo.fl` and document the initial FlatL server API.
- [ ] Add inbound event pause/retry, multi-client stress and fault-injection coverage; validate Windows runtime.
- [ ] Implement TCP client connect with asynchronous DNS, timeout and cancellation.

**Archive 427 boundary:** FlatL programs can now create native TCP listeners, discover their bound port, subscribe to accepted peers and queue binary-safe responses. The initial API is server-only and native-host-only; no TCP client connect, async DNS, UDP or browser-WASM raw sockets are provided.


### Archive 428 — WASM TCP link guard and lifecycle-test regression
- [x] Compile out native TCP task-bridge references and runtime teardown references for browser WASM, keeping arbitrary raw TCP unavailable in the browser target.
- [x] Remove the unused TCP local warning from the WASM branch of `flat_runtime_tcp_get()`.
- [x] Fix the focused runtime lifecycle test build so it explicitly disables the optional TCP registry teardown reference when compiling `flat_runtime.c` without the TCP transport source (`FLAT_RUNTIME_DISABLE_TCP`).
- [x] Preserve executable mode on directly invoked test shell scripts in generated archives.

**Archive 428 boundary:** this increment fixes build/link boundaries only. It does not change native TCP behavior. Full `emcc` link was not available in the implementation environment.

### Archive 429 — TCP inbound WAIT backpressure
- [x] Retain one exact receive chunk (up to 16 KiB) per TCP peer when a `WAIT` subscriber queue is full.
- [x] Pause READ readiness while the retained chunk is pending; preserve WRITE readiness when outbound bytes still need flushing.
- [x] Retry publication when `flat_runtime_event_next()` consumes a receive event, and resume READ readiness only after successful publication.
- [x] Keep `ERROR` overflow and internal allocation/reactor failures explicit; close the peer with an error rather than silently losing bytes.
- [x] Extend `flvm#108` with a full-queue loopback test proving byte-exact delivery after backpressure clears.
- [ ] Add multi-client stress, transport fault injection and Windows runtime validation.

**Archive 429 boundary:** the server-side TCP receive path now applies event-broker `WAIT` backpressure without closing the peer or losing the retained chunk. The next TCP milestone is client connect with asynchronous DNS, timeout and cancellation; UDP remains after TCP client support.


### Archive 430 — runtime TCP client connect foundation
- [x] Add nonblocking runtime-owned TCP client connect for numeric IPv4/IPv6 addresses.
- [x] Publish client `open` or `error` then `close` lifecycle events on a dedicated peer source.
- [x] Add `sockets.tcpConnect(host, port)` and `sockets.tcpPeerSource(socketId)`; close can cancel an in-progress handshake.
- [x] Add `flvm#111` for loopback client/server connection and bidirectional binary event delivery.
- [ ] Add bounded asynchronous DNS resolution, timeout/deadline and hostname support.


## Archive 431 – bounded asynchronous TCP hostname resolution

- [x] Preserve the direct nonblocking path for numeric IPv4/IPv6 addresses.
- [x] Add two runtime-owned resolver workers and a 32-job bounded hostname queue.
- [x] Resolve with `getaddrinfo()` outside the VM and I/O callback threads.
- [x] Re-check runtime peer IDs before attaching late DNS results; `tcpClose()` logically cancels the peer and late results are discarded (the OS resolver call itself is not interruptible).
- [x] Stop and join resolver workers before TCP I/O service and registry teardown.
- [x] Add `flvm#112` for `localhost` resolution and loopback binary exchange.
- [ ] Add connect deadlines/timeouts and fallback across multiple resolved addresses.


### Archive 432 — TCP connect deadline

- [x] Extend `sockets.tcpConnect(host, port, timeoutMs?)`; default timeout is 10 seconds and the maximum accepted timeout is 300 seconds.
- [x] Apply a single monotonic deadline across asynchronous DNS resolution and the nonblocking TCP handshake.
- [x] Add a runtime-owned timeout worker. Expiry removes the pending peer, closes any registered descriptor, and publishes exactly one `error` (`operation='connect'`, `category='timeout'`) followed by `close`.
- [x] Preserve logical cancellation: `tcpClose()` removes the peer ID so resolver completions and timer scans cannot resurrect it.
- [x] Add a deterministic `FLAT_RUNTIME_TESTING` timeout fixture and extend `flvm#112` to verify timeout event order without relying on external DNS/network conditions.
- [ ] Retry alternate DNS addresses after an asynchronous connect failure.
- [ ] Multi-client stress/fault injection and Windows runtime validation remain open.

**Archive 432 boundary:** TCP hostname resolution and connection establishment now share one bounded, monotonic deadline. The operating-system `getaddrinfo()` call itself remains non-interruptible; the runtime can expire and remove the peer while the resolver worker finishes, and runtime destruction still joins that worker before teardown.


### Archive 433 — TCP DNS address fallback

- [x] Copy at most 16 unique IPv4/IPv6 resolver results into runtime-owned peer state.
- [x] Retry the next address after immediate or asynchronous connection failure; each candidate gets a fresh nonblocking descriptor.
- [x] Keep one original monotonic deadline for DNS plus all connection attempts; no retry extends the timeout.
- [x] Publish `open` only on successful connection and emit a single terminal `error`/`close` after exhaustion.
- [x] Add deterministic loopback regression coverage to `flvm#112`.
- [ ] Multi-client stress/fault injection, Windows runtime validation, and full-suite validation remain pending.


### Archive 434 — Termux loopback portability and concurrent TCP clients

- [x] Make the `flvm#112` hostname-resolution regression bind its test listener to `127.0.0.1` while continuing to connect through `localhost`; this avoids assuming that Android/Termux provides a usable `::1` loopback path for the test.
- [x] Keep a line-number diagnostic for failed assertions in `flvm#112` and remove its unused test helper/variable warnings.
- [x] Add `flvm#113` with 16 concurrent `localhost` clients, exceeding the two resolver workers while remaining within the bounded 32-job queue.
- [x] Verify distinct client and accepted-peer IDs/source IDs, match peers by unique payload rather than DNS/accept order, and verify binary-safe bidirectional event delivery.
- [ ] Add deterministic transport fault injection, broader concurrency/load tests, and Windows runtime validation.

**Archive 434 boundary:** the TCP DNS test no longer assumes IPv6 loopback availability and the runtime is covered by a 16-client concurrent hostname-connect test. UDP remains the next transport after the remaining TCP validation work.


### Archive 435 — deterministic TCP resolver queue saturation

- [x] Add a test-only resolver-worker pause gate so queue-boundary tests do not depend on DNS timing.
- [x] Fill all 32 pending hostname-resolution queue slots while both workers are held.
- [x] Verify that the 33rd connect fails synchronously and leaves both output IDs at zero.
- [x] Release workers and verify every accepted request publishes one terminal `error` and one `close` event, with no duplicate events left pending.
- [ ] Add broader connect-cancellation/runtime-destroy race injection and Windows runtime validation.

**Archive 435 boundary:** the fixed 32-job queue limit and rejection behavior are deterministically covered. The test gate is compiled only in `FLAT_RUNTIME_TESTING`; it does not add a production API. It does not yet cover resolver cancellation races or full runtime teardown while `getaddrinfo()` is blocked.


### Archive 436 — TCP queued resolver cancellation and teardown

- Add `flvm#115` to cancel a hostname connect while its resolver job is still queued. The test verifies one immediate `close`, no `error`, and no duplicate terminal event after the resolver workers resume and drain the canceled job.
- Add a teardown scenario that pauses both resolver workers, queues hostname connects, and destroys the runtime. Teardown must wake and join the workers and free queued jobs and resolving peers.
- Keep the deterministic pause hook and test target behind `FLAT_RUNTIME_TESTING`; no production FlatL API is added.

**Archive 436 boundary:** queued cancellation and queued-work teardown are covered. This does not simulate cancellation while the OS `getaddrinfo()` call is actively blocked; that call remains non-interruptible and the worker is joined during runtime destruction. Windows runtime validation and broader transport fault injection remain open.


### Archive 437 — active TCP resolver job lifecycle and race injection

- [x] Add test-only controls to pause resolver workers after they dequeue a job and before entering `getaddrinfo()`, and to observe workers that currently own dequeued jobs.
- [x] Add `flvm#116` to close a peer while a resolver worker owns its job; after releasing the worker, verify that DNS completion cannot publish a late `error` or duplicate `close`.
- [x] Add `flvm#116` runtime teardown while a resolver worker owns a dequeued job; teardown wakes the worker, joins it, and only then destroys resolver synchronization and peer state.
- [x] Keep all deterministic worker controls behind `FLAT_RUNTIME_TESTING`; production resolver behavior and public FlatL APIs are unchanged.
- [ ] Validate Windows runtime behavior, run broader stress/fault injection, and complete the full-suite pass.

**Archive 437 boundary:** active worker ownership of a dequeued resolver job is now tested deterministically, including logical peer cancellation and runtime teardown. The test gate is immediately before `getaddrinfo()`; it does not pretend the OS resolver call can be interrupted or simulate an indefinitely blocked `getaddrinfo()`. Runtime destruction still joins a worker if the OS call is actually in progress. UDP remains pending.


### Archive 438 — parallel active TCP resolver teardown stress

- [x] Add `flvm#117` with 12 repeated runtime lifecycles, each holding both resolver workers after dequeue and before `getaddrinfo()`.
- [x] Cancel one peer while its worker owns the job; verify exactly one `close` and no `error`.
- [x] Destroy each runtime while both resolver workers still own jobs, exercising the multi-worker stop/broadcast/join path repeatedly.
- [x] Keep all controls test-only; no production TCP API changes.
- [ ] Windows runtime validation, broader cross-platform stress, and full-suite validation remain open.

**Archive 438 boundary:** simultaneous active-worker cancellation and teardown are now exercised repeatedly. The test does not interrupt an OS `getaddrinfo()` call already in progress. UDP remains the next transport milestone after remaining TCP platform validation.


### Archive 439 — native sockets TCP documentation and paired examples

- [x] Expand `doc_src/natives/sockets.md` so the API inventory includes every registered raw TCP native as well as WebSocket functions.
- [x] Document each TCP function individually: parameters, defaults/ranges, return values, state values, event source usage, failure/backpressure behavior, cancellation, half-close, and runtime/platform constraints.
- [x] Document TCP event payloads and byte-stream semantics, including why `receive` event boundaries are not application message boundaries.
- [x] Add `examples/raw_tcp_client_echo.fl` to pair with `examples/raw_tcp_server_echo.fl`; the client resolves `localhost`, waits for `open`, sends, accumulates echoed stream chunks, and cleans up.
- [x] Compile both examples with `bin/flc`, add `flvm#118` as a regression compile check, and regenerate `docs/doc_site` through `make docs`.

**Archive 439 boundary:** documentation and example increment only; no TCP transport behavior or native API signatures change. UDP remains unimplemented.

### Archive 440 — runnable TCP client/server demonstration
- [x] Add a POSIX native host supervisor that runs the FlatL TCP echo server and client as separate processes, each with a persistent `FlatRuntime` scheduler.
- [x] Add `make raw-tcp-echo-demo` and integrate the paired live loopback exchange as `flvm#119`.
- [x] Document build/run instructions and the POSIX-only scope of the demonstration host on the Native Sockets page.

**Archive 440 boundary:** this adds a focused native demonstration host and end-to-end example; it does not change TCP API or transport behavior. UDP remains the next transport milestone.


### Archive 442 — UDP nonblocking transport foundation (80.4.1)

- [x] Add `include/flat_udp_transport.h` and `src/net/flat_udp_transport.c` with portable nonblocking IPv4/IPv6 UDP bind, bound-address lookup, send-to, receive-from and close primitives.
- [x] Share the existing reference-counted Winsock startup/cleanup ownership with TCP.
- [x] Preserve one datagram per receive call, including empty datagrams; return sender address metadata.
- [x] Detect receive truncation distinctly (`FLAT_UDP_IO_TRUNCATED`) and never report partial bytes as a complete datagram.
- [x] Add `flvm#120` for multiple IPv4 senders, binary payloads, packet boundaries, empty datagrams, sender metadata, truncation and optional IPv6 loopback.
- [ ] Validate the low-level transport in Termux and on Windows.

**Archive 442 boundary:** UDP exists only as a low-level C transport foundation. It is not yet runtime-owned, integrated with `FlatIoService` or the event broker, or exposed as FlatL `sockets.udp*` natives. TCP behavior and APIs are unchanged.


### Archive 452 — build native TCP/UDP demo hosts from their test cases
- [x] Remove the POSIX `raw_tcp_echo_demo` and `raw_udp_request_reply_demo` executables from the `all` dependency list, so `make rebuild` does not build demonstration-only hosts.
- [x] Keep the explicit `make raw-tcp-echo-demo` and `make raw-udp-request-reply-demo` targets for manual standalone use.
- [x] Update `flvm#119` and `flvm#125` to compile their FlatL examples, build the matching native host on demand, and execute the real two-process demonstration on POSIX.
- [x] Keep non-POSIX behavior explicit: examples still compile and the native-host portion reports SKIPPED.

**Archive 452 boundary:** build orchestration and regression-test integration only; no TCP/UDP runtime behavior or public native API changes.

### Archive 453 — reuse the native harness object cache for socket demo hosts
- [x] Change `raw-tcp-echo-demo` and `raw-udp-request-reply-demo` to depend on and link `FLVM_TEST_COMMON_OBJ` instead of recompiling `FB_SRC + VM_SRC + PORT_SRC` for each host.
- [x] Keep each host's own C source compiled into its own executable; preserve the explicit standalone targets and the on-demand build from `flvm#119` / `flvm#125`.
- [x] Document the cache completion and its configuration-key invalidation behavior in `plans/54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md`.

**Archive 453 boundary:** Makefile build optimization only. TCP/UDP runtime behavior, host protocol, test assertions and test coverage are unchanged.


### Archive 454 — deterministic UDP queued-send allocation failures
- [x] Add test-only fault injection at the UDP queued-datagram node and payload allocation boundaries.
- [x] Add `flvm#129` to prove both failures reject the complete datagram without corrupting queue accounting, and that the same socket recovers and sends byte-exact data.
- [ ] Extend allocation-failure coverage to resolver-job copies, pending receive retention, and event-payload construction.
- [ ] Run UDP stress under ASan/UBSan and validate Winsock behavior on Windows.

**Archive 454 boundary:** deterministic coverage is added for the two allocations used to enqueue a blocked datagram. Other UDP allocation sites remain outside this fault-injection increment.


### Archive 455 — deterministic UDP resolver-job allocation failures
- [x] Route resolver-job, hostname-copy and payload-copy allocations through the existing test-only one-shot allocator hook.
- [x] Add `flvm#130` to fail each allocation independently and verify that no partial resolver job is queued and the socket remains usable.
- [ ] Extend fault injection to pending receive retention and event-payload construction.
- [ ] Run UDP stress under ASan/UBSan and validate Winsock behavior on Windows.

**Archive 455 boundary:** deterministic fault coverage now includes the three allocations performed before a hostname-based UDP send enters the resolver queue. Pending receive retention and event construction remain future coverage.


### Archive 456 — UDP pending-receive allocation fault recovery
- [x] Route the pending datagram retention allocation through the test-only allocation-failure hook (the focused test selects boundary 4 after the three event-construction boundaries were added in archive 457).
- [x] Add `flvm#131` for allocation failure under event-queue `WAIT`, subsequent datagram retention, queue drain and byte-exact resumed delivery.
- [ ] Run the focused suite on Termux and UDP stress under ASan/UBSan; validate Winsock behavior on Windows.

**Archive 456 boundary:** deterministic fault coverage for pending receive-buffer allocation only. No public API change. A datagram already consumed from the OS cannot be restored after allocation failure; the test verifies that the socket remains usable for later datagrams.


### Archive 457 — UDP receive/error event payload allocation failures
- [x] Route receive-event collection, string-pool and binary-payload-copy boundaries through the existing `FLAT_RUNTIME_TESTING` one-shot fault hook.
- [x] Route error-event collection and string-pool construction through the same test-only hook.
- [x] Add `flvm#132` to verify receive construction failures publish a receive error without leaking partial ownership, and error construction failures do not poison the socket or prevent a later send.
- [x] Run UDP stress and the focused allocation-fault harnesses under ASan/UBSan on the available POSIX host (archive 458).
- [ ] Run the focused UDP suite on Termux and validate Winsock behavior on Windows.

**Archive 457 boundary:** deterministic fault injection covers the externally-owned collection/string-pool/payload-copy boundaries in UDP receive and error event construction. Allocations internal to `flat_obj_build()` and the event broker are not individually fault-injected. A receive datagram already consumed from the OS cannot be restored after event construction failure.

### Archive 458 — TCP/UDP sanitizer sweep
- [x] Run the TCP queued/active/parallel resolver lifecycle harnesses under ASan/UBSan.
- [x] Run UDP resolver lifecycle, close-race and socket-churn stress harnesses under ASan/UBSan.
- [x] Run all four deterministic UDP allocation-fault harnesses (`flvm#129-132`) under ASan/UBSan with leak detection.
- [x] Rebuild the ordinary non-sanitized configuration and run `flvm[115-132]` plus documentation generation.
- [x] Run ThreadSanitizer on selected TCP/UDP close/resolver, concurrent-send, backpressure and allocation-fault harnesses (archive 459).
- [ ] Validate the focused matrix on Termux and Windows/Winsock.

**Archive 458 boundary:** validation and engineering documentation only; no runtime source, public API, or test behavior changed. Sanitizer evidence applies only to the ten named native harnesses in `plans/82_TCP_UDP_SANITIZER_SWEEP.md`.


### Archive 459 — focused TCP/UDP ThreadSanitizer sweep
- [x] Run TCP queued/active/parallel resolver lifecycle harnesses under GCC ThreadSanitizer.
- [x] Run UDP receive backpressure, concurrent sender, resolver lifecycle, close-race and socket-churn harnesses under ThreadSanitizer.
- [x] Run UDP allocation-fault harnesses `flvm#129-132` under ThreadSanitizer.
- [x] Record exact focused results and exclusions in `plans/83_TCP_UDP_THREAD_SANITIZER_SWEEP.md`.
- [ ] Validate the focused matrix on Termux and Windows/Winsock.

**Archive 459 boundary:** validation and engineering documentation only; no runtime source, public API, or test behavior changed. The twelve named native harnesses passed on the available POSIX host; this is not a claim that all TCP/UDP code is race-free.


### Archive 460 — TCP/UDP ownership audit and UDP resolver fallback error isolation
- [x] Audit TCP/UDP resolver-job, socket, pending-buffer, event-payload and callback ownership boundaries.
- [x] Review subsystem/service/runtime lock ordering and teardown sequencing.
- [x] Fix UDP hostname resolution so failed intermediate address candidates do not publish misleading send errors when a later candidate succeeds.
- [x] Add `flvm#133` for deterministic first-candidate failure followed by successful later-family delivery with no error event.
- [x] Run the affected `flvm[115-133]` coverage as smaller independent ranges.

**Archive 460 boundary:** UDP resolver fallback error reporting and regression coverage only, plus source-level ownership documentation. No public API or language syntax changes. Windows/Winsock and Termux validation of the new regression remain open.

### Archive 461 — deterministic UDP resolver fallback regression
- [x] Make `flvm#133` independent of resolver address-order rotation between the test's discovery lookup and the runtime worker lookup.
- [x] Add a native-test resolver-family ordering hook; leave system resolver order unchanged by default.
- [x] Keep the sender and receiver on the fallback family and force the other family to be attempted first, then verify exact payload delivery and absence of transient error events.
- [x] Re-run `flvm[115-119]`, `flvm[120-124]`, `flvm[125-128]`, and `flvm[129-133]` as separate ranges.

**Archive 461 boundary:** deterministic test infrastructure and regression-test correction only. UDP production resolver behavior is unchanged from archive 460; the new family-order hook is inactive unless explicitly set by a native test.

### Archive 462 — deterministic UDP resolver candidate-list regression
- [x] Replace the localhost IPv4/IPv6 ordering assumption in `flvm#133` with an explicit two-candidate native-test resolver result.
- [x] Exercise the normal UDP resolver candidate-attempt loop: injected first-candidate send failure, second-candidate successful delivery, exact binary payload and no transient error event.
- [x] Preserve normal `getaddrinfo()` behavior and system candidate ordering when no native-test override is configured.
- [x] Run `flvm[115-119]`, `flvm[120-124]`, `flvm[125-128]`, and `flvm[129-133]` separately; repeat `flvm#133` five additional times.
- [x] Validate `flvm[129-133]` on Termux (user-reported 5/5 PASS in archive 463 handoff).
- [ ] Validate Windows/Winsock execution.

**Archive 462 boundary:** test determinism only; production resolver ordering and FlatL socket API behavior are unchanged. The native test hook overrides the next resolver result list only for explicit harness use.


### Archive 463 — zero-length UDP datagram semantics
- [x] Add runtime-level coverage proving an inbound zero-length datagram is delivered as a receive event with an empty string, not confused with `WOULD_BLOCK`.
- [x] Verify queued zero-length sends retain FIFO ordering ahead of a non-empty datagram while byte counters remain zero for the empty payload.
- [x] Document zero-length datagram behavior alongside UDP runtime/event integration.
- [ ] Validate `flvm#134` on Termux and Windows/Winsock.

**Archive 463 boundary:** regression coverage and documentation only; no UDP runtime implementation or public API changes.

### Archive 464 — zero-length UDP queue item bounds
- [x] Verify empty datagrams consume queue item-count capacity even though they consume zero byte-budget capacity.
- [x] Fill the per-socket queue with 128 empty datagrams under forced `WOULD_BLOCK` and verify the next item is rejected.
- [x] Drain all queued empty datagrams individually and verify the socket accepts another send afterward.
- [x] Document the independent byte and item queue bounds.
- [ ] Validate `flvm#135` on Termux and Windows/Winsock.

**Archive 464 boundary:** runtime regression coverage and documentation only. No queue-limit, runtime implementation, public API, or language syntax changes.


### Archive 465 — portable UDP payload size boundary
- [x] Set the runtime UDP payload ceiling to 65,507 bytes, the maximum IPv4 UDP payload, so the same documented limit works consistently for IPv4 and IPv6 destinations.
- [x] Add `flvm#136` for exact maximum-size inbound and outbound datagrams, rejection of a 65,508-byte send, and successful follow-up send on the same socket.
- [x] Document that oversized sends are rejected before native socket I/O and are never partially queued.
- [x] Validate `flvm#136` on Termux (user-reported pass).
- [ ] Validate `flvm#136` on Windows/Winsock.

**Archive 465 boundary:** runtime payload ceiling and focused boundary regression only. No public API shape or language syntax changes.

Termux confirmation: the user reported that the archive-465 tests passed. Windows/Winsock validation remains open.


### Archive 466 — UDP receive truncation recovery
- [x] Add a native-test-only receive-capacity override so truncation is deterministic without relying on platform-specific maximum datagram sizes.
- [x] Add `flvm#137` to verify the transport consumes an oversized datagram, the runtime publishes `receive/truncated`, and no partial receive payload is exposed.
- [x] Verify a subsequent smaller datagram is delivered byte-exactly and the same socket remains active.
- [ ] Validate `flvm#137` on Termux and Windows/Winsock.

**Archive 466 boundary:** deterministic receive-truncation regression and native-test hook only. Production receive capacity, transport behavior, public sockets API and language syntax are unchanged.


### Archive 467 — UDP receive fairness and batching
- [x] Verify the UDP receive callback yields after its bounded `UDP_BATCH_MAX` receive batch.
- [x] Add `flvm#138` for concurrent ready UDP sockets, exact datagram delivery and per-socket order.
- [x] Keep the existing UDP batch limit and production callback behavior unchanged.
- [ ] Validate `flvm#138` on Termux and Windows/Winsock.

**Archive 467 boundary:** UDP receive fairness regression coverage only; no UDP runtime behavior or public API changes.


### Archive 468 — I/O reactor readiness-batch fairness
- [x] Reproduce the fixed-order scan issue when more than 64 registered descriptors remain readable.
- [x] Add a descriptor-identity round-robin scan cursor to `flat_io_reactor_wait()`.
- [x] Add `flvm#139` with 130 simultaneously readable descriptors and three 64-event batches.
- [x] Document the generic reactor fairness guarantee and callback limitations.
- [ ] Validate `flvm#139` on Termux and Windows/Winsock.

**Archive 468 boundary:** generic readiness-batch scheduling fix. Event capacity, public API signatures, readiness masks, descriptor ownership, UDP batching and FlatL language semantics are unchanged.

### Archive 469 — UDP readiness coverage across the reactor batch boundary
- [x] Add `flvm#140` with 70 runtime-owned UDP sockets made readable before event collection; verify every subscription receives exactly one byte-exact datagram.
- [x] Exercise the real `FlatIoService` 64-event batch boundary end-to-end, not only the generic reactor harness.
- [x] Repeat `flvm#140` five additional times and run `flvm[134-140]`.
- [x] Record the next networking direction as the independent FlatL TCP/UDP Browser Tunnel plan in `plans/90_FLEDITOR_TCP_UDP_BROWSER_TUNNEL.md`.
- [ ] Validate `flvm#140` and the remaining focused UDP matrix on Termux and Windows/Winsock.

**Archive 469 boundary:** UDP runtime/reactor fairness regression coverage and a design roadmap only. No UDP/TCP runtime behavior, public sockets API, FLEditor settings or tunnel implementation changes.

### Archive 470 — socket backend contract and Phase 0 audit
- [x] Audit `FlatTaskNativeBridge` and confirm the public FlatL `sockets.tcp*` / `sockets.udp*` API can remain unchanged.
- [x] Map native TCP/UDP registry ownership, runtime-wide event source IDs and existing event payloads.
- [x] Confirm browser WASM leaves raw TCP/UDP task-bridge callbacks unset; existing browser WebSocket support is a separate adapter.
- [x] Define the boundary between runtime facades/event lifecycle and native/browser transport backends.
- [x] Define handle/source/channel identity mapping, capability behavior, backpressure and teardown rules in `plans/91_SOCKET_BACKEND_CONTRACT.md`.
- [x] Record user Termux validation: `flvm[133-140]` PASS (8/8).

**Archive 470 boundary:** documentation/design audit only. No C implementation, FlatL API, native transport behavior, FLEditor UI or gateway code changed. The backend vtable is intentionally deferred until the first real tunnel transport integration.

### Networking architecture correction — WASM Virtual Sockets

The standalone-gateway-first proposal is superseded. FLEditor users with only a
browser must be able to run TCP/UDP-style programs locally without installing
or operating a server. The primary implementation is an in-memory virtual
network backend in WASM. A remote WebSocket relay is optional and comes later.

- [x] Phase 0: audit the existing socket API, native registries and runtime event contract.
- [x] Phase 1 foundation: implement a portable in-memory UDP endpoint/packet-routing core (`flvm#143`).
- [x] Phase 1 adapter: add a FlatRuntime virtual UDP adapter with runtime source IDs, standard receive events and shared-network two-runtime coverage (`flvm#144`).
- [ ] Phase 1 integration: select the adapter behind the existing `flat_runtime_udp_*` facade, attach/detach it through runtime lifecycle and automatically resume delivery after event consumption.
- [ ] Enable WASM UDP task-bridge callbacks and add an Emscripten/FLEditor runtime test.
- [ ] Phase 2: implement virtual TCP listener/accept, peer streams, partial sends, half-close and lifecycle.
- [ ] Phase 3: introduce/select the runtime backend and enable existing TCP/UDP bridge callbacks in WASM without changing FlatL source.
- [ ] Phase 4: optional WebSocket tunnel between virtual peers or to an optional relay/native adapter.
- [ ] Phase 5: FLEditor Networking Settings and simulator/tunnel examples.
- [ ] Phase 6: security, bounded-resource, sanitizer and cross-platform hardening.

The local simulator requires no gateway, server process, OS socket or internet.
Cross-tab and external-network communication are separate capabilities and
require an optional bridge. See plans 90–93.


### Archive 471 — test tooling language policy
- [x] Replace Python SCHM mutation helpers for `types#73-75` with a shared C helper.
- [x] Replace the Python HTTP transport test runner with a Node.js runner.
- [x] Remove the Python test runner and update test documentation/Makefile entry.
- [x] Keep `scripts/gen_date_tests.py` as a generator only; it is not a test case or runner.
- [x] Record user confirmation that all tests pass.

**Archive 471 boundary:** test tooling only; no FlatL runtime semantics changed. Test cases/runners use C/C++ or Node.js, integrated into `bin/run_tests` where applicable.

### Archive 472 — tunnel protocol v1 framing foundation
- [x] Add `FLT1` fixed 16-byte version-1 binary frame header and assigned initial frame type IDs.
- [x] Implement allocation-free C encoder/decoder with exact-length validation and a 1 MiB hard payload ceiling.
- [x] Add `flvm#141` malformed-frame, bounds, zero-payload and binary round-trip coverage.
- [x] Document implemented framing separately from not-yet-implemented auth/session/payload schemas.
- [ ] Implement Phase 1B authentication, payload schemas, channel state machine and standalone gateway process.

**Archive 472 boundary:** protocol framing primitive only. No WebSocket gateway listener, authentication, TCP/UDP forwarding, browser adapter or FLEditor Settings yet.


## Networking checkpoint — archive 473: tunnel session and channel lifecycle

- Added `include/flat_tunnel_session.h` and `src/tunnel/flat_tunnel_session.c`.
- Added version-1 HELLO negotiation (client min/max range) and AUTH token
  payload validation. The gateway supplies the credential verifier; the session
  never retains credentials. Three failed attempts move the session to CLOSING.
- Added a constant-time byte-string comparison helper for credential verifiers.
- Added a bounded 256-active-channel registry with strictly increasing channel
  IDs, TCP peer/listener and UDP socket kinds, TCP half-close state, close
  transitions and session-wide invalidation.
- Added `flvm#142` for handshake validation, auth success/rejection/lockout,
  token comparison, channel capacity, stale IDs, half-close and teardown.
- Added `plans/92_TUNNEL_SESSION_AND_CHANNEL_LIFECYCLE.md`; updated plan 90 and
  the plan index. No WebSocket gateway, OS socket forwarding, browser WASM or
  FLEditor UI was introduced.

Validation: `flvm[141-142]` PASS (2/2); `flvm[76-88]` WebSocket regressions PASS
(13/13); direct `flvm#142` harness PASS (20/20); UBSan session harness PASS;
`make -j2 all` PASS; `make docs` PASS (56 sections). Two-client WebSocket
integration and user Termux validation remain outstanding.


## Networking checkpoint — archive 474: virtual UDP simulator core

- Corrected the browser networking architecture: the in-memory WASM virtual
  network is the primary FLEditor experience; the standalone-gateway-first
  proposal is superseded. Remote WebSocket relay remains optional.
- Added `FlatVirtualNet`, a transport-only in-process UDP routing core with
  logical host/port endpoints, wildcard binds, ephemeral ports, monotonic IDs,
  FIFO datagram queues, zero-length datagrams, bounded queue backpressure,
  no-route errors and truncation recovery.
- Added `flvm#143` using a C harness in the existing `bin/run_tests` framework.
- Added plan 93 and updated plans 90–92, the plan index and virtual-network
  documentation. The new core is not yet wired into FlatRuntime or WASM.

**Archive 474 boundary:** standalone virtual UDP primitive and architecture
correction only. Native runtime sockets are unchanged; FlatL task bridge and
FLEditor WASM callbacks are not yet enabled.


### Archive 475 — FlatRuntime virtual UDP adapter

- Added `FlatRuntimeVirtualUdp`, an additive runtime adapter attached to an externally owned `FlatVirtualNet`; independent runtimes can share one network.
- Runtime socket source IDs are allocated by each FlatRuntime, not leaked from virtual endpoint IDs.
- Receive events use the established socket event payload, including remote/local host and port metadata.
- Added non-consuming datagram peek + explicit consume so event broker WAIT backpressure does not lose queued packets.
- Added `flvm#144`: two runtimes exchange UDP data and a zero-length datagram through one shared virtual network; the test also fills the 256-entry event queue and verifies queued-datagram recovery after consumption.

**Archive 475 boundary:** the adapter is not yet selected behind `flat_runtime_udp_*`, does not yet auto-resume from `flat_runtime_event_next`, and is not yet connected to the WASM task bridge or Emscripten build. Native UDP behavior is unchanged.


### Archive 476 — runtime virtual UDP task-bridge integration
- [x] Add explicit `FlatRuntime` attachment to an externally owned shared `FlatVirtualNet`.
- [x] Route `FlatTaskNativeBridge` UDP callbacks through the virtual adapter when attached; preserve native OS UDP as the default native path.
- [x] Resume queued virtual datagrams automatically after `flat_runtime_event_next()` consumes a socket receive event.
- [x] Extend `flvm#144` to validate runtime-owned adapter lifecycle and automatic backpressure recovery.
- [x] Attach a module-lifetime default virtual network to FLEditor's one-shot WASM runtime; per-run endpoint teardown is retained.
- [ ] Update/verify the Emscripten-specific `Makefile.wasm` source graph and run a real WASM UDP E2E test.

**Archive 476 boundary:** the runtime bridge understands virtual UDP, and FLEditor's one-shot WASM runner automatically attaches a module-lifetime local virtual network. The changed sources pass compile-only `FLAT_WASM_BUILD` checks with Emscripten API stubs. `Makefile.wasm` was not present in the supplied archive and `emcc` is unavailable here, so the actual WASM link/E2E remains open. Virtual TCP and the optional remote tunnel remain future phases.


### Archive 477 — FlatL virtual UDP request/reply end-to-end
- [x] Add `flvm#145`: compile a FlatL program that binds virtual UDP client/server endpoints, registers receive handlers with `task.spawnFor`, exchanges `ping` / `pong:ping`, and validates the reply through Channel.
- [x] Add the same runnable program to the FLEditor starter examples and manifest.
- [x] Update virtual-network docs and implementation plans to distinguish native-host E2E validation from the still-unverified Emscripten browser build.
- [ ] Reconcile the real `Makefile.wasm` source list and run the FLEditor WASM/browser UDP example.

**Archive 477 boundary:** FlatL API/task-bridge behavior is validated against an explicitly attached in-memory network in the native runtime harness. This does not claim that Emscripten links or the browser UI has been tested.

### Archive 478 — UDP-disabled runtime link guard

- [x] Guard virtual UDP adapter destruction when `FLAT_RUNTIME_DISABLE_UDP` is set, so minimal runtime builds do not acquire a link dependency on the optional adapter.
- [x] Verify `flvm#15` and the virtual UDP/tunnel cases `flvm[141-145]`.

**Archive 478 boundary:** fixes the optional-UDP link configuration without changing runtime behavior when UDP is enabled. The WASM source graph still requires the virtual UDP adapter and network sources.


### Archive 479 — Emscripten virtual UDP source integration

- [x] Use the complete branch snapshot containing the real `Makefile.wasm` as the base; preserve its existing feature options and source graph.
- [x] Add `src/common/flat_runtime_virtual_udp.c` and `src/net/flat_virtual_net.c` to `VM_SRC`, which feeds `WASM_SRC`.
- [x] Keep native POSIX/Winsock TCP/UDP transport sources excluded from the browser build.
- [x] Verify both `http=0` and `http=1` expanded source lists contain the virtual backend sources.
- [x] User ran the complete Termux rebuild including `fleditor-wasm`; build succeeded.
- [x] User confirmed the complete then-current `flvm` suite passed (145/145).

**Archive 479 boundary:** the virtual UDP adapter/network sources are included in the real Emscripten source graph. The user confirmed the full WASM rebuild succeeds. Browser-level execution of the UDP example is still a separate validation if not already covered by the user's rebuild workflow.


### Archive 480 — virtual TCP transport core

- [x] Extend `FlatVirtualNet` with protocol-specific TCP listeners and paired peer handles, sharing the same network object as UDP.
- [x] Add fixed/ephemeral listener ports, wildcard listeners, bounded pending-accept backlog and connect/accept metadata.
- [x] Add FIFO byte-stream buffering with partial reads, lazy bounded storage, all-or-nothing send backpressure and ring wraparound.
- [x] Add independent write-half shutdown, EOF after queued bytes drain, abortive close and listener-stop cleanup.
- [x] Add synchronous readiness callbacks for listener accept queues and peer receive/EOF/close state.
- [x] Add `flvm#146` for transport-core behavior and sanitizer validation.
- [ ] Add the FlatRuntime virtual TCP adapter, source-ID ownership and existing socket event publication.
- [ ] Enable the existing TCP task-bridge callbacks in WASM and add a FlatL TCP echo E2E example/test.

**Archive 480 boundary:** this is a transport-only TCP core. It does not yet replace or modify the native TCP backend and does not yet make `sockets.tcp*` available in WASM. The next step is runtime/event-broker integration.


### Archive 481 — FlatRuntime virtual TCP adapter
- [x] Add `FlatRuntimeVirtualTcp` with runtime-owned source IDs and shared-network attachment.
- [x] Publish standard TCP `connection`, `open`, `receive`, `error` and `close` events through the runtime broker.
- [x] Preserve stream bytes across WAIT event-queue backpressure with `peek/consume` and automatic resumption from `flat_runtime_event_next()`.
- [x] Route the existing TCP task bridge through the virtual adapter when attached; retain native OS TCP fallback otherwise.
- [x] Attach TCP and UDP adapters to the same module-lifetime FLEditor WASM virtual network; include the TCP adapter source in `Makefile.wasm`.
- [x] Add `flvm#147` for two-runtime TCP connection, stream, half-close, event backpressure and teardown.
- [ ] Add FlatL TCP echo E2E/FLEditor example and run a fresh Termux Emscripten rebuild plus browser validation.

**Archive 481 boundary:** workspace validation `flvm[15,141-147]` PASS (8/8) and `make -j2 all` PASS. The user-confirmed archive 479 Emscripten rebuild validates UDP only; it predates the TCP adapter. Native TCP is unchanged. See plan 97.

### Archive 483 — virtual TCP multi-client and listener lifecycle hardening

- [x] Verify 24 simultaneous clients can connect before accept and retain isolated byte streams, including embedded NULs.
- [x] Verify interleaved request/reply traffic remains confined to each peer pair.
- [x] Verify closing one client does not affect other accepted peers.
- [x] Verify stopping a listener rejects new connections but does not close already accepted peers.
- [x] Fix stopped-listener handle leak: unlink/free listener objects and reclaim handle capacity on stop.
- [x] Preserve recent stopped-state diagnostics in a fixed 64-ID history rather than unbounded listener tombstones.
- [x] Add `flvm#149`; run focused regression, ASan/UBSan/leak checks, native build, docs and FLEditor example smoke test.

**Archive 483 boundary:** virtual TCP core is hardened for multi-client isolation and repeated listener churn. Native TCP is unchanged. The next user-facing milestone is the Networking section in FLEditor Settings, with simulator/TCP/UDP toggles, configurable queue and endpoint limits, persistence and status diagnostics. Settings must affect new runs/endpoints safely and must not mutate active queues.


### FLEditor virtual network settings — archive 484

- [x] Add a dedicated Networking section to the FLEditor Settings dialog.
- [x] Persist simulator, TCP and UDP toggles independently.
- [x] Expose endpoint, UDP queue, TCP queue, TCP backlog and ephemeral-port limits.
- [x] Normalize settings and apply them through an exported WASM host function before each Run.
- [x] Recreate only the idle module-lifetime network at run boundaries; do not mutate active queues.
- [x] Keep native POSIX/Winsock transport selection unchanged.
- [ ] User validation: rebuild Emscripten and verify the Networking controls in the browser, including each toggle and custom limits.
- [ ] Add live runtime counters for active TCP listeners/connections, UDP endpoints and queue usage.
- [ ] Implement the optional remote WebSocket tunnel only after local simulator UX is validated.

**Archive 484 boundary:** persistent FLEditor Networking Settings and the WASM configuration bridge are implemented. The browser-local simulator remains offline and same-tab/module scoped. Live resource counters and remote networking are not implemented.


### Archive 485 — FLEditor virtual network live statistics

- [x] Add read-only `FlatVirtualNetStats` snapshots for UDP endpoint/queue usage, TCP listener/peer/accept usage and configured limits.
- [x] Track cumulative UDP and TCP backpressure events.
- [x] Export a compact JSON stats snapshot from the WASM host.
- [x] Display live TCP/UDP resource usage in Settings → Networking, polling while the section is visible and offering manual refresh.
- [x] Add `flvm#150` and FLEditor Networking smoke coverage.
- [ ] User-side Emscripten rebuild and browser validation of live metrics.

**Archive 485 boundary:** statistics are snapshots of the module-lifetime local simulator. TCP peer counts count both sides of each connection. Queue byte counts represent buffered payload bytes, not reserved capacity. No cross-tab networking or remote tunnel is added.


## Networking checkpoint — archive 486: remote tunnel operations contract

- Added `doc_src/REMOTE_TUNNEL_OPERATIONS.md`: operational distinction between the offline Local Simulator and optional Remote Tunnel; FLEditor Connect/Disconnect workflow; hosted/self-hosted relay responsibilities; client and relay configuration requirements; start/stop/reconnect semantics; TCP/UDP-over-WebSocket behavior; security, troubleshooting and current implementation boundary.
- Added plan 101 with acceptance criteria requiring exact tested relay install/build/config/start/stop/restart commands and a complete configuration example before the tunnel can be declared usable.
- Linked the guide from the tunnel protocol and FLEditor documentation and registered it in `doc_src/index.json`.
- Explicitly documented that archive 485 has no runnable WebSocket tunnel client, relay service, CLI, configuration schema or FLEditor Connect/Disconnect controls. No nonexistent commands are presented as usable.

**Next:** define operation payload schemas and relay authorization, then implement the WebSocket adapter and native relay service. Only after the executable and CLI exist should exact operational commands replace the provisional workflow contract.

### Archive 487 — Remote Tunnel operation payload schemas

- [x] Add typed binary-safe payload encode/decode for all currently assigned FLT1 v1 control, TCP, UDP, heartbeat, flow-control and error messages.
- [x] Enforce channel ID rules, exact payload lengths, host syntax/length, port/backlog constraints, TCP nonempty stream chunks, UDP datagram limits and zero-length UDP datagrams.
- [x] Document every payload layout and its direction/semantics in `doc_src/TUNNEL_OPERATION_MESSAGES.md`.
- [x] Add `flvm#151` round-trip and malformed-input coverage.
- [ ] Define stable numeric error-code registry and destination authorization policy.
- [ ] Implement WebSocket peer/session adapter and bounded send/receive queues.
- [ ] Implement native relay service, CLI, configuration validation and health/status commands.
- [ ] Integrate FLEditor Remote Tunnel Connect/Disconnect controls.

**Archive 487 boundary:** the FLT1 operation payload codec is implemented and tested. It is not a WebSocket client or relay and does not forward TCP/UDP traffic. No operational start/stop commands exist yet.


## Remote tunnel checkpoint — archive 488

- Added `FlatTunnelWsAdapter`, a transport-independent client adapter between
  complete binary WebSocket messages and FLT1 operation payloads.
- The client handshake is HELLO → HELLO_ACK → AUTH → AUTH_OK. Frame type 7
  carries the selected v1 protocol version in exactly two bytes.
- The adapter keeps the credential in a fixed-size temporary buffer only
  while awaiting HELLO_ACK, then clears it after AUTH send or terminal state.
- Added automatic FLT1 PONG response, one-outstanding-ping nonce matching,
  authenticated operation dispatch, transport failure/close lifecycle and
  `flvm#152`.
- Added `doc_src/TUNNEL_WEBSOCKET_ADAPTER.md` and plan 103.

**Archive 488 boundary:** protocol adapter and deterministic callback tests
only. No native/browser WebSocket binding, relay-side adapter, forwarding,
flow-credit accounting, reconnect timers, FLEditor tunnel UI or relay CLI yet.


## Remote tunnel checkpoint — archive 489: paired WebSocket session adapters

- Added `FlatTunnelWsGateway`, the server-side counterpart to the archive 488
  client adapter. It validates HELLO, returns HELLO_ACK, verifies AUTH through
  a host callback, returns AUTH_OK/AUTH_ERROR and dispatches operations only
  after authentication.
- Added automatic gateway-side FLT1 PING/PONG and terminal handling for bad
  protocol input, authentication rejection and transport send failure.
- Added `flvm#153`, which pumps complete binary messages between client and
  gateway adapters through bounded in-memory queues. It checks both handshake
  outcomes, heartbeat matching, bidirectional operations and close state.
- Added gateway API documentation and plan 104. Native and WASM source graphs
  include the gateway adapter.

**Archive 489 boundary:** the client and gateway protocol adapters now
interoperate, but the test transport is in-memory. Neither adapter is yet bound
to the native/browser WebSocket connection lifecycle; there is no real loopback
WebSocket integration, relay executable, TCP/UDP forwarding, credit accounting,
CLI/configuration or FLEditor Remote Tunnel UI.


### Archive 490 — native FLT1 WebSocket transport binding

- [105 — Native Remote Tunnel WebSocket Binding](105_REMOTE_TUNNEL_NATIVE_WEBSOCKET_BINDING.md): native client and upgraded gateway-peer wrappers over the existing WebSocket transports.
- `FlatTunnelWsNativeClient` owns the native libcurl WebSocket connection and drives `FlatTunnelWsAdapter` through a serialized poll API.
- `FlatTunnelWsNativePeer` owns one upgraded server peer descriptor and drives `FlatTunnelWsGateway` through the native server transport.
- Added `flvm#154` for a real loopback handshake, authentication and TCP_OPEN/TCP_OPENED exchange when libcurl advertises `ws` and `wss`.
- Browser binding, relay listener/peer management, forwarding, flow control, CLI/config and FLEditor Connect/Disconnect remain future work.


### Archive 491 — browser FLT1 WebSocket binding

- [106 — Remote Tunnel Browser WebSocket Binding](106_REMOTE_TUNNEL_BROWSER_WEBSOCKET_BINDING.md): bind the FLEditor browser WebSocket event client to the FLT1 client adapter.
- Added `FlatTunnelWsBrowserClient`, which subscribes to the existing runtime socket `open`, `receive`, `close` and `error` events and drives the adapter only from an explicit serialized `poll()` call.
- On browser `open`, the binding sends HELLO; it then handles HELLO_ACK/AUTH/AUTH_OK and passes authenticated operations and FLT1 heartbeat through the adapter.
- Browser binary sends use the existing `flat_ws_event_client_send()` API. WebSocket control frames remain owned by the browser WebSocket implementation.
- Added `flvm#155` with a deterministic fake browser transport to verify event-broker integration, HELLO/AUTH handshake, heartbeat and close lifecycle.
- Added `doc_src/TUNNEL_WEBSOCKET_BROWSER.md`; the new binding source is included only in `Makefile.wasm` when `http=1`. Native HTTP sources and native socket backends remain unchanged.

**Validation boundary:** the host-side binding test validates the C event/adapter integration. A real Emscripten build and browser run remain required; they are not claimed in this archive. Relay peer management, authorization policy, TCP/UDP forwarding, WINDOW_UPDATE credit accounting, reconnect timers and FLEditor Connect/Disconnect controls remain future work. Local Simulator remains independent.


### Remote Tunnel — relay host foundation

- [x] Add native `FlatTunnelWsRelay` listener/peer manager with bounded active-peer and pending-upgrade capacities.
- [x] Drive incremental HTTP Upgrade without blocking on incomplete handshakes.
- [x] Parse active WebSocket frames incrementally across TCP read boundaries and process a bounded event batch per peer.
- [x] Assign monotonic peer IDs; route authentication and operation/error/close callbacks with peer identity.
- [x] Expose send, close, stats, stop and destroy APIs.
- [x] Add `flvm#156` multi-client loopback coverage for handshake, auth, operation dispatch, admission rejection and shutdown.
- [x] Add bounded per-peer and aggregate outbound queues with nonblocking partial writes and retryable backpressure.
- [ ] Add destination authorization policy and TCP forwarding.
- [ ] Add UDP forwarding and document WebSocket-over-TCP semantics.
- [ ] Add WINDOW_UPDATE credit accounting and resource quotas.
- [ ] Add relay executable, config validation, CLI, health/status and FLEditor Connect/Disconnect.

**Archive 492 boundary:** the native relay peer manager accepts and authenticates multiple WebSocket peers, but it does not yet open destination sockets or forward TCP/UDP. Archive 493 adds bounded nonblocking outbound queues; destination authorization, forwarding and flow control remain future work. The local virtual network remains independent and offline.


## Remote Tunnel — relay outbound backpressure (archive 493)

- [x] Add bounded per-peer outbound WebSocket frame queues and aggregate relay byte cap.
- [x] Flush partial frames using nonblocking writes; preserve offsets across polls.
- [x] Bound per-peer write work for event-loop fairness.
- [x] Return retryable `-2` backpressure from host-originated `relay_send` without disconnecting the peer.
- [x] Queue PONG/CLOSE control replies and defer peer release until CLOSE flush completes.
- [x] Expose queue byte/frame/backpressure statistics and clean counters on every teardown path.
- [x] Extend `flvm#156` with aggregate/per-peer saturation, retry and queue-drain checks.

**Archive 493:** removes synchronous blocking writes from the native relay peer manager. This is still not destination forwarding or a production public relay: authorization policy, TCP/UDP forwarding, rate limits and WINDOW_UPDATE remain subsequent work.

## Remote Tunnel — destination authorization (archive 494)

- [x] Add exact DNS hostname allowlist and inclusive port-range policy.
- [x] Normalize DNS names case-insensitively and ignore one trailing dot; no wildcard/suffix matching.
- [x] Deny private, loopback, link-local, unspecified, multicast, documentation and reserved IP ranges by default, with separate explicit private/loopback/link-local switches.
- [x] Apply IPv4 policy to IPv4-mapped IPv6 addresses.
- [x] Gate authenticated relay `TCP_OPEN` before host dispatch and return a protocol-level failure for denied destinations.
- [x] Add `flvm#157` policy coverage and relay denial integration in `flvm#156`.
- [ ] Add bounded asynchronous DNS resolution and authorize every returned numeric address.
- [ ] Connect to the exact checked address using nonblocking TCP; never perform a second DNS lookup after authorization.
- [ ] Add bidirectional TCP forwarding, half-close, channel cleanup and per-channel quotas.

**Archive 494 boundary:** authorization primitives and the relay pre-dispatch gate are implemented. DNS resolution and TCP forwarding are not implemented yet. Production relay hosts must configure a deny-by-default `authorize_tcp_open` callback and must check resolved IPs before connecting. Local Simulator remains independent.


## Remote Tunnel — asynchronous DNS resolution (archive 495)

- [x] Add a bounded native resolver queue with 1–4 workers and a configurable pending-request cap.
- [x] Validate requested hostname/port against the destination policy before DNS enqueue.
- [x] Resolve AF_UNSPEC TCP candidates off the relay event loop and normalize/deduplicate numeric IPv4/IPv6 addresses.
- [x] Reject the entire answer if any returned address fails destination policy; do not silently filter mixed public/private DNS answers.
- [x] Deliver completions only through caller-thread `flat_tunnel_resolver_poll()`.
- [x] Add monotonic request IDs, bounded address results, best-effort cancellation and deadline reporting.
- [x] Add `flvm#158` and FLEditor paired `tcp_server_client/{main,server,client}.fl` example.
- [ ] Connect to the exact returned numeric address with nonblocking TCP; never resolve the hostname again.
- [ ] Add bidirectional TCP forwarding, half-close, channel cleanup and per-channel quotas.

**Archive 495 boundary:** asynchronous DNS and policy checking are implemented as a standalone native helper, but the relay does not yet invoke it and no destination TCP connection is opened. `getaddrinfo()` cannot be forcibly interrupted; cancellation discards its result and destroy joins workers. The FLEditor server/client example uses the in-memory virtual network only and is not a Remote Tunnel relay. Local Simulator remains independent.


## Remote Tunnel — pinned nonblocking TCP connector (archive 496)

- [x] Add a single-use native connector that consumes only numeric resolver candidates.
- [x] Recheck every address and port against the destination policy immediately before opening a socket.
- [x] Attempt candidates sequentially with nonblocking TCP connect and `FlatIoReactor` write/error/hangup readiness.
- [x] Preserve one end-to-end monotonic deadline across all candidate attempts.
- [x] Expose cancellation, terminal statuses and explicit descriptor ownership transfer.
- [x] Add `flvm#159` loopback failover and forged/private-address rejection coverage.
- [ ] Integrate resolver and connector lifecycle into authenticated relay `TCP_OPEN` channel state.
- [ ] Add bounded bidirectional forwarding, partial writes, half-close, channel cleanup and per-channel/aggregate quotas.

**Archive 496 boundary:** the native pinned connector is implemented and tested as a standalone primitive. It rechecks the policy itself, so a fabricated resolver result cannot bypass address/port restrictions. The relay still does not wire `TCP_OPEN` to resolver/connector or forward stream data. The local FLEditor simulator and paired virtual TCP example remain independent of the native tunnel.


## FLEditor paired TCP example correction (archive 498)

- [x] Correct the paired client sample's event ordering: virtual `tcpConnect()` publishes `open` synchronously before returning, so a subscription installed after the call cannot observe it.
- [x] Register receive/error subscriptions after obtaining the peer, then queue the initial request directly; add progress output and a regression guard.
- [x] Preserve imported-module handler prefixing and server-side connection/receive subscriptions.

**Archive 498 boundary:** this fixes the missed-open-event defect in the example and is covered by the virtual TCP runtime regression suite plus FLEditor compile/source smoke checks. A full browser WASM run was not available in this environment because `emcc` is not installed; verify the sample in the user's FLEditor browser after importing this archive.


## FLEditor cooperative execution Stop (archive 499)

- [x] Change Run to Stop while an entry is executing, and restore Run only after runtime cleanup.
- [x] Export a guarded WASM cancellation request and observe it between cooperative scheduler quanta.
- [x] Escalate the active scheduler-owned runtime to `FLAT_RUNTIME_SHUTDOWN_CANCEL`, cancelling root/child tasks and their registered event work.
- [x] Wake pending terminal input with `FLAT_IO_PANIC_CANCEL`; report a distinct user-stopped terminal epilog.
- [x] Add source-level regression checks for UI wiring, WASM export and scheduler observation.

**Archive 499 boundary:** cancellation is cooperative and can be observed while the scheduler yields to the browser. It cannot forcibly interrupt a synchronous native/WASM call that never yields to the event loop. Browser execution still needs an Emscripten build and interactive browser validation; `emcc` is unavailable in this environment.


## FLEditor WASM task/Stop correction (archive 500)

- [x] Document that WASM `task.spawnFor` is cooperative event subscription, not OS thread creation.
- [x] Release idle event subscriptions during scheduled-run teardown after handler tasks drain/cancel.
- [x] Correct imported TCP example subroutines to use `return` rather than task-terminating `OK`.
- [x] Order example cleanup to drain handlers and stop the server before closing the client.
- [ ] Validate browser WASM Run/Stop after an Emscripten build.

**Archive 501:** adds `FlatTunnelTcpOpenManager` to orchestrate authenticated TCP_OPEN requests across destination policy, asynchronous DNS and pinned nonblocking TCP connect. It retains peer/channel identity after socket ownership transfers to the host, rejects duplicate channel opens, applies one DNS+connect deadline and cleans up on TCP_CLOSE or peer disconnect. `flvm#160` validates localhost resolution, real loopback connect, duplicate handling, descriptor transfer and late resolver completion suppression. Bidirectional TCP_DATA forwarding, partial writes, half-close and quotas remain next.


## Remote Tunnel checkpoint — archive 502: bounded TCP stream forwarder

- Added `FlatTunnelTcpForwarder` (`flat_tunnel_tcp_forward.h/.c`) for established `(peer_id, channel_id)` sockets. The forwarder owns attached descriptors and maintains bounded queues in both directions.
- Peer `TCP_DATA` is buffered and flushed to the destination with nonblocking partial writes. Destination reads are buffered and passed to a host callback that can accept, apply backpressure (retaining bytes), or fail.
- Peer `TCP_SHUTDOWN_WRITE` is propagated after queued peer bytes drain. Destination EOF is propagated as peer `TCP_SHUTDOWN_WRITE` after queued destination bytes are accepted. Normal close waits for both half-closes and empty queues; explicit close/peer disconnect cleans up immediately.
- Limits include max channels, per-direction per-channel buffer capacity, aggregate queued bytes and per-channel I/O budget.
- Added `flvm#161` with a real loopback socket pair, bidirectional payloads, callback backpressure retry, both half-close directions and cleanup/accounting checks.

**Integration boundary:** this primitive is not yet automatically wired into `FlatTunnelWsRelay` or `FlatTunnelTcpOpenManager`. The host must route `TCP_DATA`, `TCP_SHUTDOWN_WRITE`, `TCP_CLOSE` and peer-close events, and drive the forwarder poll. `WINDOW_UPDATE`, UDP forwarding and relay executable/config/CLI remain future stages.


## Remote Tunnel TCP bridge (archive 503)

- [x] Compose `FlatTunnelTcpOpenManager` and `FlatTunnelTcpForwarder` behind `FlatTunnelTcpBridge`.
- [x] Route authenticated TCP_OPEN, TCP_DATA, TCP_SHUTDOWN_WRITE, TCP_CLOSE and peer disconnect events.
- [x] Emit TCP_OPENED success/failure with protocol-valid status/port fields and transfer connected socket ownership into the forwarder.
- [x] Preserve bounded inbound/outbound backpressure semantics and owner-thread polling.
- [x] Add `flvm#162` end-to-end loopback bridge coverage.
- [ ] Wire the bridge callbacks into the concrete `FlatTunnelWsRelay` host and add an actual WebSocket peer-to-destination integration test.
- [ ] Add TCP listener/accept channels, WINDOW_UPDATE credit accounting and UDP forwarding.

**Archive 503 boundary:** the composition adapter is implemented and tested, but the existing WebSocket relay host still has to instantiate it and route callbacks. It is not yet a turnkey network relay.


## Remote Tunnel WebSocket relay TCP integration (archive 504)

- [x] Add a borrowed `FlatTunnelTcpBridge` attachment to `FlatTunnelWsRelay`, with explicit attach/detach ownership semantics.
- [x] Route authenticated TCP_OPEN, TCP_DATA, TCP_SHUTDOWN_WRITE and TCP_CLOSE messages into the bridge; retain generic callback dispatch for other operations.
- [x] Drive bridge DNS/connect/forwarder polling from the relay event loop.
- [x] Notify bridge before authenticated peer teardown and expose active TCP channel/buffer counters in relay stats.
- [x] Provide `flat_tunnel_ws_relay_tcp_bridge_send()` adapter and translate relay outbound queue saturation into forwarder retry semantics for TCP_DATA and TCP_SHUTDOWN_WRITE.
- [x] Fix length-delimited FLT1 hostname handling by copying it into bounded NUL-terminated storage before DNS submission.
- [x] Extend `flvm#156` to exercise authenticated WebSocket → relay → bridge → real loopback TCP destination and bidirectional payloads.
- [ ] Add a reserved control-message queue budget and end-to-end retry for inbound TCP_DATA saturation; current bounded input overflow closes the affected channel explicitly.
- [ ] Add listener/accept channels, WINDOW_UPDATE credit accounting, UDP forwarding and production relay configuration/CLI.

**Archive 504 boundary:** TCP open and bidirectional forwarding are now connected to the concrete native WebSocket relay and covered by a real WebSocket-to-loopback TCP integration test. The bridge remains borrowed by the relay; the host creates it with the relay send adapter and detaches it before destroying it. This is not yet a standalone production relay service.

## Remote Tunnel checkpoint — archive 505

- Added bounded outbound control-capacity reservation to the native WebSocket relay. Bulk `TCP_DATA` cannot consume configured byte/frame headroom required by `TCP_OPENED`, `TCP_CLOSE`, `TCP_SHUTDOWN_WRITE`, and other FLT1 control operations.
- Added `control_reserve_bytes` and `control_reserve_frames` to `FlatTunnelWsRelayConfig`, plus live control queue occupancy in relay stats. FIFO ordering is preserved; this is reserved capacity, not priority reordering.
- Inbound gateway backpressure remains explicitly unresolved: the current gateway consumes complete WebSocket frames and cannot pause/replay them. On bridge saturation the relay still closes that channel rather than silently dropping data.
- Focused validation: `make -j2 all`; `flvm[141-162]` (22/22); docs and FLEditor smoke checks.

## Remote Tunnel checkpoint — archive 506: inbound WebSocket backpressure

- [x] Add a result-bearing gateway callback so application backpressure does not fail or de-authenticate the session.
- [x] Retain one complete inbound WebSocket message per peer and pause processing subsequent frames until the bridge accepts the exact message.
- [x] Retry after bridge polling, preserve FIFO ordering and release retained storage on peer teardown.
- [x] Validate gateway retry and real WebSocket-to-loopback-TCP saturation/recovery in `flvm#153` and `flvm#156`.

## Remote Tunnel checkpoint — archive 507: per-channel TCP WINDOW_UPDATE

- [x] Add bounded `window_bytes` configuration to the TCP forwarder; preserve zero as the legacy no-credit mode.
- [x] Enforce peer-granted credit before destination-to-peer reads and consume credit only after outbound callback acceptance.
- [x] Enforce peer-to-destination receive credit and replenish only after successful destination socket writes.
- [x] Send initial channel receive credit after `TCP_OPENED`; route incoming channel-scoped `WINDOW_UPDATE` to the forwarder.
- [x] Reject zero/unknown-channel/over-window grants and TCP_DATA that exceeds granted credit; retain local queue backpressure as a separate safeguard.
- [x] Extend `flvm#161` and `flvm#162`; validate focused networking, ASan/UBSan and FLEditor smoke checks.
- [ ] Add session-aggregate credit, UDP datagram flow control, TCP listener/accept channels, standalone relay configuration/CLI and FLEditor Remote Tunnel Connect/Disconnect.

**Archive 507 boundary:** channel-scoped TCP flow control is implemented; session-aggregate and UDP credit are not. The relay is still an in-process native component rather than a standalone production service.


## Remote Tunnel checkpoint — archive 508: session-aggregate TCP flow control

- [x] Add bounded `session_window_bytes` configuration alongside per-channel `window_bytes`.
- [x] Track aggregate receive/send credit per authenticated peer session, shared across channels.
- [x] Define `WINDOW_UPDATE channel_id=0` as session-scoped credit without changing the payload schema.
- [x] Require both session and channel send credit before reading/staging destination TCP bytes.
- [x] Consume session and channel send credit only after outbound callback acceptance.
- [x] Consume session and channel receive credit on inbound TCP_DATA; replenish after successful destination writes.
- [x] Return discarded queued receive bytes to the session window when a channel closes while sibling channels remain.
- [ ] Add UDP datagram flow control, TCP listener/accept channels, standalone relay configuration/CLI and FLEditor Remote Tunnel Connect/Disconnect.

**Archive 508 boundary:** TCP flow control now has both per-channel and per-peer-session byte windows. `WINDOW_UPDATE` uses `channel_id=0` for the session aggregate and nonzero channel IDs for individual channels. UDP flow control and listener/accept are not included.


## Remote Tunnel checkpoint — archive 509: TCP listener / accepted channels

- [x] Add bounded native TCP listeners with explicit deny-by-default relay authorization.
- [x] Accept connections nonblocking and assign relay-owned high-bit channel IDs.
- [x] Forward accepted sockets through the existing TCP forwarder and its per-channel/session flow control.
- [x] Bound listener, accepted socket, peer-ledger and per-poll accept quotas; preserve accepted channels after listener stop.
- [x] Validate loopback listener/accept, WebSocket authorization and cleanup in `flvm#163` and `flvm#156`.

## Remote Tunnel checkpoint — archive 510: UDP bind / datagram forwarding

- [x] Add bounded native UDP sockets behind the attached relay bridge, using the existing FLT1 UDP operation schema.
- [x] Implement bidirectional UDP_DATAGRAM forwarding with exact datagram boundaries, including empty datagrams.
- [x] Add global/per-peer socket quotas, datagram-size limits and per-poll receive budgets.
- [x] Require explicit relay `authorize_udp_bind`; validate numeric outbound destinations against the destination policy.
- [x] Retain one complete received datagram per socket across outbound relay backpressure; return inbound `sendto` WOULD_BLOCK through gateway retry.
- [x] Classify UDP_DATAGRAM as bulk outbound traffic so it cannot consume the reserved control queue.
- [x] Add `flvm#164` real UDP loopback tests and extend `flvm#156` with authenticated WebSocket UDP round-trip and bind authorization.

**Archive 510 boundary:** UDP destination DNS resolution and UDP WINDOW_UPDATE-style credit are not included. UDP remains best-effort; a successful `sendto` confirms local OS acceptance only. Oversized received datagrams are explicitly dropped rather than forwarding truncated bytes. Standalone relay configuration/CLI, rate limiting and FLEditor Remote Tunnel controls remain future stages.


## FLEditor persistent Remote Tunnel client (archive 517)

- [x] Add a dedicated module-lifetime WASM `FlatRuntime` for Remote Tunnel, independent of one-shot program runs and the local Virtual Network Simulator.
- [x] Expose connect, bounded poll, disconnect and status exports; reuse the existing browser WebSocket and FLT1 adapter.
- [x] Wire Connect/Disconnect and Connecting → HELLO handshake → AUTH → Connected status into Settings → Networking.
- [x] Keep the bearer token session-only and clear temporary/copy buffers after handoff.
- [x] Add live authenticated state and received-message/PONG counters.
- [ ] Build WASM with Emscripten and validate against a running relay in a browser.
- [ ] Add automatic reconnect and configurable heartbeat.
- [ ] Map local virtual TCP/UDP endpoints to remote FLT1 channels and test end-to-end forwarding.

**Archive 517 boundary:** FLEditor can establish and authenticate a persistent FLT1 control connection. It does not yet forward local virtual TCP/UDP traffic through the relay. The browser WASM build and live browser-to-relay test remain pending because `emcc` is unavailable in this environment. See [Plan 126](126_FLEDITOR_PERSISTENT_REMOTE_TUNNEL_CLIENT.md).


## Remote Tunnel checkpoint — archive 518: FLEditor TCP destination route rules

- [x] Add a persisted enable/disable switch for selected outbound TCP routing.
- [x] Add exact hostname/IP + inclusive port-range rules, bounded to 64 entries.
- [x] Normalize case/trailing-dot DNS names and bracketed IPv6; reject malformed/wildcard rules and invalid ranges.
- [x] Add Settings UI to add/remove rules and display current policy.
- [x] Add deterministic matching tests for exact host, port range, disabled mode, duplicate and invalid rules.
- [ ] Apply the rules in the FlatL program runtime TCP connect path and map selected sockets to FLT1 TCP_OPEN/TCP_DATA channels.

**Archive 518 boundary:** the rule table is persisted and its matching contract is tested, but traffic steering is not active yet. Existing program TCP sockets still use the local simulator. Next stage must implement the runtime bridge and preserve local behavior for unmatched destinations. See [Plan 127](127_FLEDITOR_REMOTE_TCP_ROUTE_RULES.md).

## FLEditor external TCP runtime peers (archive 520)

- [x] Add an optional external transport contract to runtime virtual TCP peers.
- [x] Keep local VirtualNet as the unchanged default when no external route is selected.
- [x] Support asynchronous remote connect completion, send, receive, EOF, half-close and close through the normal socket API.
- [x] Preserve WAIT subscriber backpressure by retaining/retrying the exact incoming remote frame after receive-event consumption.
- [x] Add deterministic `flvm#170` coverage and preserve local TCP regression tests.
- [ ] Bind the external peer callbacks to the persistent browser FLT1 client and its TCP channel IDs.
- [ ] Apply FLEditor's persisted exact Host/Port and default/fallback policy to each runtime `tcpConnect`.
- [ ] Complete live browser-to-relay-to-destination TCP end-to-end testing; then implement UDP routing separately.

**Archive 520 boundary:** runtime external peers are implemented and tested with a deterministic transport double. FLEditor's persisted routing policy is not yet active in the runtime and the browser FLT1 client is not yet wired to these peer callbacks. See [Plan 128](128_FLEDITOR_REMOTE_TCP_RUNTIME_PEERS.md).


## Synchronization module — current through Resource Lock correctness follow-up

Phase I follows the authoritative [Sync phased plan](141_SYNC_PHASED_IMPLEMENTATION_PLAN.md). Implementation steps are numbered independently from archive snapshots. Archive 550 completed the cross-primitive lifecycle audit. Archive 551 adds repeated four-worker contention (`sync#008`), validates ten stress rounds under ASan/UBSan and five under TSan, and exercises all Phase I primitives through the no-pthreads Emscripten synchronization shim (`sync#009`). A focused follow-up fix gives Resource Lock string keys an owned lifetime through each runtime callback and corrects the `flvm#178` harness/fixture pairing; `sync#003` and `flvm#178` now pass their focused tests. The user subsequently confirmed `make rebuild` completed with `fleditor-wasm` and both `resource_lock.fl` and `sync_lifecycle.fl` ran successfully in the FLEditor browser. Phase I is closed. Phase II is active under [Plan 150](150_SYNC_PHASE_II_RWLOCK_BARRIER_DESIGN.md), beginning with Read/Write Lock (`rw`) and followed by Barrier (`br`).

## Synchronization module — archive 543

Archive 543 implements Step 2, runtime-wide Named Locks (`sync.nlLock`,
`sync.nlTryLock`, `sync.nlUnlock`). Names are case-sensitive strings, task-owned,
FIFO and scheduler-aware; busy try-lock returns false, owner termination
releases the name, and idle entries are reclaimed. `sync#002` covers
cooperative FIFO, worker-pool contention, try-lock, independent names,
ownership errors, failure cleanup and wait-cycle detection. Next is Step 3
Resource Locks (`rl`) using namespace + keys and atomic all-or-nothing
acquisition. WaitGroup, Once and Atomic follow. Read/Write Lock (`rw`) and
Barrier (`br`) remain deferred to Phase II.


## Sync test suite separation — Archive 546

The Mutex, Named Lock and Resource Lock regression cases have been moved from
`test/cases/flvm/` into `test/cases/sync/` as `sync#001-003`. Their case IDs are
now local to the dedicated suite. The native C helper targets in the Makefile,
test commands, implementation plans and generated documentation were updated.
`bin/run_tests sync -v -e` passes 3/3. The general FLVM suite now contains 175
cases and passed in bounded segments; the three synchronization cases pass
separately in `sync`.

## Sync implementation progress — current through Resource Lock correctness follow-up

- [x] Step 1 — `mx` Mutex (Archive 542; Plan 142).
- [x] Step 2 — `nl` Named Locks (Archive 543; Plan 143).
- [x] Step 3 — `rl` Resource Locks (Archive 544; API probes and PANIC refinement in Archive 545; Plan 144).
- [x] Step 4 — `wg` WaitGroup, task-ID based (`wgAdd`, `wgClose`, `wgWait`) (Archive 547; see Plan 145).
- [x] Step 5 — `oc` Once with native-to-VM block continuation (Archive 548; see Plan 146).
- [x] Step 6 — `at` Atomic (Archive 549; Plan 147).
- [x] Step 7 — cross-primitive lifecycle integration (Archive 550; Plan 148).
- [x] Step 8 — stress, sanitizer, no-pthreads shim, actual FLEditor WASM build and browser examples validated (Archive 551 plus user confirmation; Plan 149).
- [x] Phase I — complete.
- [x] Phase II RWLock — Plan 150 approved; Archive 566 completes RWLock implementation and validation. Barrier remains the next unimplemented Phase II primitive.
- [ ] Phase II Barrier — fixed-cohort reusable generation barrier with permanent BROKEN state.
- [~] Phase II overall — RWLock is complete in Archive 566; Barrier (`sync.br`) remains unimplemented and is the next workstream under Plan 150.


## Sync Phase II RWLock progress — Archive 565 (2026-12-04)

Archive 565 adds `sync#016`, running the 12-reader/1-writer RWLock workload through the Emscripten single-thread/no-pthreads shim and checking exact Atomic accounting plus runtime teardown. Focused `sync[10-16]` passes 7/7. This is a host-compiler branch test, not an actual Emscripten WASM build; `emcc` is unavailable. The attempted full `sync` suite showed an intermittent existing `sync#003` Resource Lock deadlock-test failure (both cycle tasks FAILED); isolated reruns passed, but one repeated invocation timed out. Keep that flake visible. Next is the final RWLock API/lifecycle audit before Barrier implementation.

## Sync Phase II RWLock completion — Archive 566 (2026-12-04)

Archive 566 completes the final RWLock API/lifecycle audit. Direct numeric RWLock IDs passed to `task.spawn()` now pin the handle immediately, before the child first uses it; references are released on every terminal task path. Task-creation rollback now releases partially registered mutex/Resource/RWLock references. `rwState()` reports `sync.rw.handle.invalid` consistently for a closed/unknown handle. Added `sync#017` (spawn-reference lifetime) and `sync#018` (invalid-state-handle diagnostic), both covering cooperative and native worker-pool execution. Added complete `sync.rw*` documentation and updated generated docs. Validation: `make -j2` PASS; `sync[10-18]` 9/9 PASS; full `sync` suite 18/18 PASS; `make docs` PASS (84 sections). The full FLVM suite was not run. Phase II RWLock is complete; next is Barrier (`sync.br`). Actual `emcc` WASM/browser verification remains a portability follow-up because `emcc` is unavailable; the host no-pthreads shim passes.


## Sync Phase II Barrier — Archive 567 (2026-12-04)

Plan 150 now specifies the Barrier wait graph as a directed bipartite graph
with task vertices and a generation-scoped group vertex. Arrived participants
point to the group; the group points only to not-yet-arrived participants.
This prevents intentional rendezvous from appearing as a peer cycle while
retaining real external-cycle detection through resources held by arrived
participants. Seven deterministic graph acceptance cases are defined. Archive
567 is design-only: no public Barrier API/runtime implementation is claimed.
Next: implement typed task/group wait-graph traversal and its tests before
adding `sync.br*` native callbacks.


## Sync Phase II Barrier — Archive 570 (2026-12-04)

Archive 570 adds and tests the isolated internal Barrier generation state
machine (fixed cohort, reusable generations, permanent BROKEN state). The
component is not yet wired into scheduler parking/wakeup, runtime registry,
terminal cleanup or the public `sync.br*` API. Next milestone: runtime
integration and live generation wait-graph edges, then `brCreate`/`brWait`.


## Sync Phase II Barrier — Archive 571 (2026-12-04)

Archive 571 adds the first public scheduler-integrated Barrier operations:
`sync.brCreate(taskIds)` and `sync.brWait(barrierId)`. The runtime owns a fixed
cohort registry and parks/wakes participants through the scheduler ready queue.
The final arrival advances the generation and wakes all waiters; retries
consume the completed generation result exactly once. Active barriers break
permanently when a participant becomes terminal, and live generation
hyper-edges participate in typed wait-graph cycle detection. Added
`sync#021`, covering two successful generations in cooperative and native
worker-pool modes. Validation: `make -j2` PASS; `sync#021` PASS; full `sync`
suite 21/21 PASS. `brGen`, `brState`, `brClose`, expanded BROKEN/cancellation
coverage, and sanitizer stress remain next.


#### Archive 572 — Barrier probes and safe close

Implemented `sync.brGen`, `sync.brState`, and `sync.brClose`. The probes are
read-only and observer-accessible. Generation is zero-based; state is ACTIVE
or BROKEN. Close is conservative in this stage: only a BROKEN barrier with no
remaining waiters can be closed; ACTIVE barriers are rejected because live
cohort members may still retain usable handles. Added `sync#022` for participant
FAIL, permanent BROKEN, waiter false result, probes, and close. Validation:
full `sync` suite 22/22 PASS; `make -j2` and `make docs` PASS. Next: broaden
participant PANIC/cancellation and multi-waiter BROKEN coverage, then Barrier
stress and sanitizers.


#### Archive 573 — Barrier terminal fan-out and close policy validation

Added three focused cases: `sync#023` validates that a PANIC participant
permanently breaks the Barrier and wakes multiple parked waiters with `false`;
`sync#024` validates native worker-pool cancellation of a participant parked in
`brWait`; and `sync#025` validates that `brClose` on ACTIVE fails with
`sync.br.close-busy` without mutating the Barrier. All three pass. Validation:
`make -j2` PASS; full `sync` suite 25/25 PASS; `make docs` PASS (84 sections).
Next: Barrier stress and sanitizer coverage, mixed Mutex/Resource Lock/RWLock
wait-graph cycles, and no-pthreads/WASM portability. Full FLVM suite not run.


#### Archive 574 — Barrier generation stress and independent cohorts

Added reusable-generation stress at 4, 8, and 16 participants, plus two
independent Barrier cohorts interoperating with Mutex, Resource Lock, RWLock,
and Atomic. Each stress case repeats five fresh runtimes in cooperative and
native worker-pool modes. Validation: `make -j2` PASS; full sync suite 29/29 PASS; `make docs` PASS
(84 sections). The full FLVM suite was not run. The focused ASan+UBSan attempt
exceeded the 300-second limit during build/test; TSan was not run. A stronger
mixed ordering with contended RWLock writers between Barrier waits was not
accepted: it produced `sync.br.deadlock` and remains an open wait-graph
composition investigation. Next: isolate that interaction, then run Barrier
ASan/UBSan/TSan and no-pthreads/WASM validation.


#### Archive 575 — Barrier/RWLock wait-graph composition

Investigated the mixed Barrier + contended RWLock `sync.br.deadlock` observed
in Archive 574. Added a deterministic acyclic cross-cohort wait-chain test
(`sync#030`) that must be accepted, and a deterministic real-cycle test
(`sync#031`) that must be rejected with `sync.br.deadlock`, break the Barrier,
and allow the surviving RWLock waiter to recover and complete. Both pass in
cooperative and native worker-pool modes over ten fresh runtime repetitions.
The existing typed wait-graph implementation needed no change: the original
reported cycle was genuine, while the acyclic chain is correctly accepted.
Validation: `make -j2` PASS; full sync suite 31/31 PASS; `make docs` PASS
(84 sections). Remaining: Barrier sanitizers, actual Emscripten/WASM
validation, and final Barrier lifecycle/API audit.


#### Archive 577 — Barrier handle-reference audit

Closed a lifecycle gap in `brClose()`: fixed-cohort participants now retain
Barrier handles until terminal cleanup, spawn arguments and API observers
register references, and close is rejected while any other live user remains.
`sync#033` verifies a BROKEN barrier cannot be freed while a registered
participant is still live but has not arrived. Remaining Phase II work is full
Barrier sanitizer coverage and actual Emscripten/browser validation; do not
claim those as complete based on the single-thread host shim.


#### Archive 578 — Barrier sanitizers and cancellation-wait race

Completed focused ASan+UBSan+LeakSanitizer coverage for Barrier wait graph,
state machine, runtime scheduler/lifecycle, multi-cohort stress, mixed
Barrier/RWLock composition, and handle-reference close behavior. TSan passes
native worker-pool stress, cancellation/wakeup, and the real mixed-lock cycle.
Fixed a `task.wait` race when its target was in cancellation cleanup, corrected
missing channel cleanup in runtime test harnesses, and made the cancellation
regression wait for the actual Barrier rendezvous before requesting cancellation.
Focused sync ranges through `sync#033`, `make -j2`, and `make docs` pass. Remaining
validation: actual `emcc`/browser execution for the cooperative WASM path and a
focused final public API/documentation review. Full FLVM suite remains intentionally
unrun.


#### Archive 579 — FLEditor WASM Barrier link manifest

Fixed the Emscripten linker inputs: `Makefile.wasm` now includes the Barrier
runtime and typed wait-graph implementation files required by `flat_runtime.c`.
The source archive includes `Makefile.wasm`. The dry-run and cooperative host
branch compile pass, and `sync[32]` passes. Actual Emscripten/browser validation
is still pending in an environment with `emcc`.

#### Archive 580 — FLVM focused regression fixes after WASM Barrier integration

Fixed the standalone `flvm#015` lifecycle harness source list to link the Barrier
runtime and wait-graph units now referenced by `flat_runtime.c`. Hardened Linux
UDP truncation detection by passing `MSG_TRUNC` to `recvmsg`, so the returned
original datagram length supplements `msg_flags`; this covers raw transport,
FlatRuntime UDP receive errors, and the Remote Tunnel UDP bridge's drop path.
Made the WebSocket relay and pinned connector tests wait for asynchronous accept
and upgrade state instead of assuming one immediate poll/accept observes it.
Corrected `flvm#166` to copy the example config and apply mode `0600` before its
first secret-bearing config validation. Validation: focused `flvm[15,120,137,156,159,164,166]`
7/7 PASS; `flvm[137,156,159,164]` repeated five times, all PASS; `make -j2`
and `make docs` PASS (84 sections). Full FLVM suite not rerun here.


## In-process message queues — Archive 582 approved V1 design (2026-12-04)

Sync Phase II (RWLock + Barrier) is implemented and validated through the
focused suite. The user confirmed the FLEditor WASM build succeeds after the
Archive 579 link-manifest fix and committed the Archive 580 FLVM regression
fixes after the full local test run.

Archive 582 updates [Plan 151](151_IN_PROCESS_MESSAGE_QUEUES_DESIGN.md) with
the approved V1 contract for a separate runtime-owned `mq` module. The queue
is bounded FIFO with scheduler-aware backpressure, manual ACK/NACK, stable
message IDs, non-destructive inspection, READY/IN_FLIGHT/ABANDONED states and
manual recovery of abandoned deliveries. A task ending with OK, FAIL, PANIC or
CANCEL without ACK/NACK moves its deliveries to ABANDONED; there is no silent
drop and no automatic retry loop. ACK deletes the queue-owned copy and frees
capacity. Capacity includes all three message states.

Administrative APIs include `mq.count`, non-destructive `mq.get`, `mq.drop`
(READY + NO_REPLY only), `mq.state`, `mq.getNRs`, `mq.getById`,
`mq.requeue` and `mq.discard`. `mq.sendLock` / `mq.sendUnlock` pause/resume
producers. `mq.close` releases the resource and invalidates its handle, in
accordance with FlatL `close()` convention; no `mq.destroy` or graceful
close/drain state is planned. Batch enqueue and atomic queue-to-queue move are
later phases.

Archive 582 is design-only. Next implement the bounded FIFO core and its
scheduler integration, then ACK/NACK/ABANDONED lifecycle, followed by stress,
sanitzer and cooperative WASM/native worker-pool validation. Keep the new
module separate from scheduler dispatch, `task.spawnFor()` event queues and
Channel transactions.


#### Archive 583 — MQ V1 status and inspection naming refinement

Refined the approved Plan 151 terminology without changing queue behavior. The
terminal state for a delivery whose consumer task exits without ACK/NACK is now
`NO_REPLY` (not `ABANDONED`): the payload is valid but has received no explicit
consumer response. `mq.getNRs(queue, count)` lists the IDs and metadata for these
messages, and `mq.getById(queue, messageId)` returns an independent payload
copy. Manual recovery and removal remain `mq.requeue()` and `mq.discard()`.
The state is still retained, consumes capacity, is not delivered automatically,
and is never silently deleted. This is a documentation-only naming checkpoint;
no runtime implementation is included.


## UIWeb — planned after MQ V1 (Plan 152)

The user approved the initial `uiweb` architecture, but explicitly placed its
implementation **after** the approved MQ V1 work in Plan 151. Do not start
UIWeb implementation before MQ V1 is implemented and validated.

Plan 152 records the intended scope: one explicit UI runtime handle and one
GUI event-loop thread managing multiple windows; `uiweb.create()` returns a
window handle, `uiweb.html()` loads user-provided HTML, `uiweb.eval()` schedules
JavaScript in a selected window, and `uiweb.start()` / `stop()` / `wait()` /
`state()` expose explicit runtime lifecycle. UIWeb must not create a hidden
FlatL task or block the FlatL program while its GUI loop runs.

The page is fully user-owned: HTML, CSS (including `<style>`), and JavaScript
are unrestricted within the selected WebView backend's normal capabilities.
No automatic JavaScript generation, DOM bindings, control helpers or widget
framework is included in V1. The JavaScript bridge exposes generic
`flat_emit(name, payload)` for application-defined events. Native WebView
callbacks independently expose navigation and page lifecycle events. Both
origins use the existing `task.spawnFor()` event-source mechanism with
`uiweb` as the source kind; no new `event` module is introduced. Native GUI
callbacks hand off copied event data to the runtime and never execute VM code
or wait synchronously for FlatL worker tasks.

See [Plan 152](152_UIWEB_DESIGN.md) for the approved scope, lifecycle rules,
non-goals, implementation ordering and initial proof-of-concept checklist.


## UIWeb browser/WASM lifecycle clarification — Archive 586 (2026-12-04)

Plan 152 was expanded after reviewing the full UIWeb discussion. The FLEditor
WASM backend uses the browser main-thread JavaScript event loop and the direct
FLEditor JavaScript ↔ WASM bridge; it does not create a native GUI thread. This
is distinct from the native desktop backend, where a runtime-managed GUI thread
owns the WebView event loop. A program that does not use `uiweb` must not open
tabs or display an authorization prompt. `uiweb.create()` creates a logical
pending window only; the FLEditor approval button synchronously attempts
`window.open()` calls during its own user gesture, then establishes each
window's `MessageChannel` asynchronously.

The grouped authorization design remains approved. Two details are explicitly
left open rather than treated as decisions: the exact point that seals a batch
of pending windows (using `uiweb.start()` for the initial batch is a candidate),
and whether `uiweb.title(windowId, title)` is the final public title API. The
confirmed fallback is `Window1`…`WindowN` in creation order; duplicate custom
titles remain separate entries. See Plan 152 sections 11.4–11.5.

MQ remains the next implementation task. Plan 151's current terminology is
`NO_REPLY`, `mq.getNRs()` and `mq.getById()`; older archive notes that say
`ABANDONED`, `mq.getAbandoned()` or `mq.getMessage()` are historical only.


#### Archive 590 — MQ V1 Phase A3b: public tryReceive envelope

This was the first public API slice. Archive 590 adds `mq.tryReceive(queue)`:
empty queues return `null`; successful delivery returns `{messageId, payload}`
and transitions the message to `IN_FLIGHT`. `flvm#182` validates the envelope,
payload and empty-queue path. `make -j2` and focused `flvm[182]` pass. ACK/NACK
are not yet available, so the test leaves the delivered message unsettled and
does not explicitly close that queue.

The user approved the same envelope for event-driven consumers:
`task.spawnFor(queue, 'mq', 'message', #handler, {mode:'serial'})` must deliver
`{messageId, payload}` unchanged, and share ACK/NACK/NO_REPLY behavior with
`mq.receive()` / `mq.tryReceive()`. Long-lived workers use event subscriptions,
not `while true` polling. This API decision is recorded in Plan 151; the MQ
event source and broker delivery integration are still pending. Next: implement
that event source, then task-held queue references and cleanup, followed by
scheduler-aware blocking `send` / `receive`, FIFO waiters and wait-graph
integration. MQ V1 is not complete.


#### Archive 587 — MQ V1 Phase A1: bounded storage primitive

Started implementation from approved Plan 151. Added `flat_mq` internal
storage with queue-owned value pools, monotone IDs, bounded FIFO READY storage,
consumer-owned receive copies and IN_FLIGHT ownership markers. Added READY
count/snapshot/drop operations, state snapshot and task-owned producer lock.
Focused `flvm#179` covers capacity, nested LIST deep-copy, FIFO, snapshot, drop
preserving IN_FLIGHT, send-lock ownership and accounting.

This is an internal core primitive only. It is not yet exposed as `use native
mq`; runtime registry/handle ownership, scheduler waiters and wait-graph
integration remain the next Phase A work. ACK/NACK and NO_REPLY remain Phase B.

Validation: `make -j2` PASS; `bin/run_tests flvm[179] -e` PASS (1/1).
WASM validation note: `make fleditor-wasm` was attempted but could not start
because `emcc` is unavailable in this environment. The source manifest is
updated; a real WASM compile remains pending an Emscripten-enabled build host.


#### Archive 588 — MQ V1 Phase A2: runtime registry and host API

Added the runtime-owned MQ registry and C host API (`flat_mq_runtime.h`) for
queue creation, send/receive and try variants, count/get/drop/state, producer
lock/unlock and explicit close. Runtime destruction now respects live MQ
entries, and scheduled-run teardown reclaims them after task cleanup.
Validation: `make -j2`, focused `flvm[179,180]` (2/2), and `make docs` (84
sections) PASS. The public native `mq` module, task handle references,
scheduler-aware waiters/wait-graph, Channel transaction guard and full
close-busy lifecycle remain pending in Phase A. ACK/NACK and NO_REPLY remain
Phase B.


#### Archive 589 — MQ V1 Phase A3a: public native module slice

Added built-in `use native mq` registration and the first task-bridge-backed
FlatL operations: `mq.create`, `mq.trySend`, `mq.count`, `mq.drop`,
`mq.sendLock`, `mq.sendUnlock` and `mq.close`. The first public test compiles
and runs a FlatL program through the scheduled runtime. Focused tests #179–#181
PASS (3/3), `make -j2` PASS, and `make docs` PASS (84 sections). The WASM
manifest includes `mod_mq.c`, but `emcc` is unavailable for a link check.

This was the first public API slice. Archive 590 adds `mq.tryReceive(queue)`:
empty queues return `null`; successful delivery returns `{messageId, payload}`
and transitions the message to `IN_FLIGHT`. `flvm#182` validates the envelope,
payload and empty-queue path. `make -j2` and focused `flvm[182]` pass. ACK/NACK
are not yet available, so the test leaves the delivered message unsettled and
does not explicitly close that queue.

The user approved the same envelope for event-driven consumers:
`task.spawnFor(queue, 'mq', 'message', #handler, {mode:'serial'})` must deliver
`{messageId, payload}` unchanged, and share ACK/NACK/NO_REPLY behavior with
`mq.receive()` / `mq.tryReceive()`. Long-lived workers use event subscriptions,
not `while true` polling. This API decision is recorded in Plan 151; the MQ
event source and broker delivery integration are still pending. Next: implement
that event source, then task-held queue references and cleanup, followed by
scheduler-aware blocking `send` / `receive`, FIFO waiters and wait-graph
integration. MQ V1 is not complete.

#### Archive 592 — MQ `task.spawnFor()` subscription registration

The user approved one `task.spawnFor()` message subscription per queue for MQ
V1. The subscription can be serial or parallel; parallel concurrency is
bounded by the existing `maxActive` option. Added runtime validation for the
reserved `('mq', 'message')` source: the queue must exist and a second
subscription for that queue is rejected. `flvm#183` covers registration,
duplicate rejection, unsubscribe and queue close. This is registration only;
scheduler-driven queue dequeue, standard-object envelope delivery, wakeups and
settlement ownership are the next implementation slice.


#### Archive 591 — MQ envelope type-system boundary

The user explicitly confirmed that the MQ delivery envelope is an ordinary
FlatL `object`, not a new VM/language type. Its `messageId` is a normal number
and `payload` can be any existing FlatL value. The same object is the contract
for `mq.receive()`, `mq.tryReceive()` and future MQ event-handler delivery via
`task.spawnFor(queue, 'mq', 'message', #handler, ...)`. No `Message`,
`Envelope` or `MQMessage` type will be added. Plan 151 and implementation
status record this compatibility constraint. This is a documentation
checkpoint; MQ event-source integration is still pending and is the next
implementation target.


#### Archive 593 — MQ Phase A3c2: scheduler-driven event delivery

The `task.spawnFor(queue, 'mq', 'message', #handler, options)` subscription is
now connected to the runtime scheduler. READY MQ messages make the subscription
dispatchable; successful sends wake the scheduler. The dispatcher claims a
message, constructs the same ordinary FlatL `{messageId, payload}` object used
by pull receive, creates the handler task, transfers IN_FLIGHT ownership to its
real task ID before making it runnable, and rolls the delivery back to READY
if task creation/dispatch fails. Existing serial/parallel and `maxActive`
accounting is reused. `flvm#184` and `make -j2` pass. ACK/NACK and terminal
`NO_REPLY` settlement are not yet present; the focused test explicitly releases
the delivery after handler execution. MQ V1 remains in progress.


#### Archive 593 — MQ Phase A3c2: scheduler-driven event delivery

The scheduler now dispatches READY queue messages to the one registered MQ
`message` subscription. It claims the message, constructs the standard FlatL
object envelope, creates the handler task before publishing it as runnable,
transfers IN_FLIGHT ownership to that task ID, and rolls the delivery back to
READY if task creation or start fails. Successful `mq.send` and `mq.trySend`
wake the scheduler. Existing serial/parallel and `maxActive` accounting is
reused. Tests #184 and #185 cover C-level scheduler delivery and the public
FlatL `task.spawnFor()` path. `make -j2`, `make docs` (84 sections), and the
focused MQ tests #179–#185 pass (7/7). ACK/NACK and terminal `NO_REPLY`
settlement are not yet implemented; MQ V1 remains in progress.


#### Archive 594 — MQ Phase B1: explicit ACK/NACK settlement

Added ownership-checked `mq.ack(queue, messageId)` and
`mq.nack(queue, messageId, requeue)` through the queue storage, runtime bridge
and public native module. ACK deletes an IN_FLIGHT message and frees capacity;
NACK with `true` returns the same ID/payload to the FIFO head; NACK with
`false` discards it. A different task cannot settle a delivery it does not
own. FLVM #186 validates the public FlatL path. `make -j2` and the focused test
pass. FLVM #185 also ACKs its event-handler delivery, validating the handler
task ownership path. Automatic terminal-task `NO_REPLY` settlement is still pending, so an
unsettled message currently remains IN_FLIGHT after its task ends; this is a
known temporary gap against the approved final V1 contract. Next: terminal
cleanup to NO_REPLY, then NO_REPLY inspection/recovery APIs.

## Message Queue (`mq`) — Archive 595

MQ Phase B2a adds terminal settlement for event-driven consumers: every MQ
`task.spawnFor()` handler tracks its queue/message identity, and an unsettled
`IN_FLIGHT` delivery moves exactly once to `NO_REPLY` when its handler reaches
terminal completion, failure/panic or cancellation. Explicit ACK/NACK remains
final and is not overridden by cleanup. NO_REPLY remains capacity-owning and
prevents close. Archive 596 (MQ Phase B2b) exposes the four administrative NO_REPLY APIs to
FlatL: `mq.getNRs(queue, count)`, `mq.getById(queue, messageId)`,
`mq.requeue(queue, messageId)` and `mq.discard(queue, messageId)`. `getNRs`
returns a list of standard FlatL objects with `messageId`, string `reason`
(`OK`, `FAIL`, `PANIC`, `CANCEL`), `attempts` and `consumerTaskId`. `getById`
returns a deep copy of a READY or NO_REPLY payload; it does not expose
IN_FLIGHT payloads. Requeue preserves the message ID and payload, while
discard releases capacity. FLVM #188 exercises all four APIs and FLVM #187
continues to cover automatic terminal settlement. Direct `mq.receive()` task
cleanup will be covered with its scheduler-aware implementation. See
[Plan 151](151_IN_PROCESS_MESSAGE_QUEUES_DESIGN.md).

### FLEditor Runtime / Tasks Monitoring

Runtime and Tasks telemetry is implemented in Archive 616. The WASM bridge exposes aggregate runtime lifecycle/scheduler counters and bounded per-task lifecycle snapshots; the existing Monitoring sections render these values and retain the last snapshot after disconnect. See `plans/137_RUNTIME_TASKS_TELEMETRY.md`.

## Stage903 — DBLM online secondary-index rebuild

Implement the user-approved resumable online rebuild workflow. `indexRebuildStart()` is create-or-resume, `indexRebuildStep()` advances bounded batches, `indexRebuildStatus()` is optional and reports READY when no rebuild is pending, `indexRebuildStop()` / `indexRebuildDrop()` discard temporary rebuild state without affecting the active READY index, and the existing synchronous `indexRebuild()` resumes and completes an interrupted rebuild. Persist progress and delta journaling across process restarts; `dblm.open()` discovers incomplete work but does not automatically run batches. Keep the active index readable and maintained until an atomic catalog publication of the rebuilt shadow index. See [Stage903 plan](stage903-dblm-online-index-rebuild.md).

Implementation delivered in Stage904. The runtime persists generation-scoped shadow/source/delta DBIs, journals writes transactionally, resumes after reopen, validates unique shadow postings, and atomically switches the catalog to the new physical DBI. See `plans/04_IMPLEMENTATION_STATUS.md` for targeted test results and the remaining local TF-PSA/WASM validation gaps.

## Stage905 — DBLM cost-based linear query planning

Replace the one-OR/AND-hint candidate planning limitation with recursive lowering of supported boolean expression trees into a linear sequence of `index_scan`, `union`, and `intersection` operations. Execution consumes numbered candidate slots iteratively; `dblm.find()` and filtered `dblm.count()` share this plan lowering and executor. `dblm.explain()` exposes the operation list, slot dependencies, exact leaf posting cardinalities, and estimated composite/root cardinalities. Composite estimates use a bounded independence heuristic from the total record count; unsupported predicates remain residual checks under the full JSON_QUERY evaluator. Candidate slots have bounded key counts and a shared live-memory budget with primary-scan fallback. See [Stage905 plan](stage905-dblm-cost-based-linear-query-planner.md).


## Stage906 — DBLM EXPLAIN ANALYZE

Add `dblm.explainAnalyze()` as a JSON-only companion to `dblm.explain()`. Execute the query once, returning the plan, estimates, per-operation actual candidate counts, final matched count, and execution metrics without returning query result records or keys. See [Stage906 plan](stage906-dblm-explain-analyze.md).


## Stage907 — DBLM bulk delete and database lifecycle APIs

Add `dblm.delWhere()`, `dblm.delPrefixKeys()`, `dblm.clear()`, and `dblm.reset()` with transactional primary/secondary-index maintenance. `clear()` preserves READY index definitions; `reset()` removes records, indexes, and rebuild metadata while keeping the same environment path usable. See [Stage907 plan](stage907-dblm-bulk-delete-and-reset.md).

## Stage908 — DBLM planner-aware bulk delete

Integrate `dblm.delWhere()` with the shared cost-based linear query planner. Use READY scalar indexes and the existing `index_scan`, `union`, and `intersection` executor when a safe bounded candidate plan exists; verify every candidate with the complete JSON_QUERY evaluator and apply the key selector. Candidate planning and deletion must share one write-transaction snapshot. Fall back to a primary scan inside that same transaction when no safe plan exists or candidate materialization exceeds configured bounds. Add regression tests for nested AND/OR plans, selector filtering, partial-index residual predicates, unsupported OR fallback, and post-delete secondary-index consistency. Keep the public signature unchanged. Native/FLEditor examples remain deferred until planner-aware deletion and lifecycle APIs are confirmed stable. See [Stage908 plan](stage908-dblm-planner-aware-bulk-delete.md).

## Stage909 — DBLM Native and FLEditor practical examples

After Stage908 planner-aware bulk deletion and the Stage907 lifecycle APIs are confirmed stable, add matching Native and FLEditor examples for ensure-index-if-missing, conditional JSONL import, indexed queries, explainAnalyze report output, and bulk deletion/reset workflows.


## Stage920 — DBLM online rebuild journal telemetry

Expose exact logical delta-journal entry count and encoded key/value bytes through `indexRebuildStatus()` and `indexRebuildStep()` status objects. The values are snapshot-consistent and derived from the delta DBI, preserving existing persisted metadata and latest-value-wins journaling. No journal cap or write backpressure is introduced until the telemetry can inform a safe policy. See [Stage920 plan](stage920-dblm-online-rebuild-journal-telemetry.md).

## Stage921 — DBLM bounded online rebuild journal

Add optional per-index `rebuildJournalMaxEntries` and `rebuildJournalMaxBytes` settings to `dblm.open()`. Both default to unlimited for compatibility. Preflight every affected rebuild journal before mutating primary records or active indexes; reject an over-budget write atomically with `dblm.rebuild.journal_limit`. Persist exact journal counters in rebuild metadata so write checks and status remain O(1) after legacy metadata is upgraded. See [Stage921 plan](stage921-dblm-bounded-online-rebuild-journal.md).

## Stage922 — DBLM LMDB storage and map-capacity telemetry

Expose `dblm.storageStats()` so applications can compare exact logical online-rebuild journal bytes with LMDB map capacity, `data.mdb` file length, allocated page extent, reader metadata, and primary-DB statistics. Do not automatically grow the map or retry `MDB_MAP_FULL` until a coordinated environment-wide remap protocol safely handles shared handles, active transactions/cursors, readers, and cross-process coordination. See [Stage922 plan](stage922-dblm-storage-capacity-telemetry.md).

## Stage923 — DBLM safe process-local LMDB map growth

Add `dblm.mapGrow(db, newMapSize)` as an explicit recovery primitive. Count every runtime LMDB transaction and serialize map remapping with transaction creation; allow shared handles but reject growth while any local transaction/cursor snapshot is active. Persist the larger map size on the next successful write commit. Do not transparently retry application operations; cross-process `MDB_MAP_RESIZED` adoption remains a separate follow-up. See [Stage923 plan](stage923-dblm-safe-process-local-map-growth.md).


## Stage924 — DBLM coordinated map-growth policies

Extend `dblm.mapGrow(db, newMapSize, mode?, timeoutMs?)` with `noActivity` and `wait` policies. `noActivity` fails immediately if a local transaction is active; `wait` waits for existing transactions to finish normally without blocking new starts, then atomically claims the resize window. Detect self-owned transactions to avoid deadlock and support bounded waits. `force` is reserved for a later archive until safe transaction invalidation is implemented. See [Stage924 plan](stage924-dblm-coordinated-map-growth.md).


## Stage925 — DBLM force map growth and transaction invalidation

Implement `dblm.mapGrow(..., 1)` as an explicit destructive strategy: coordinate the short DBLM native-operation gate, abort every registered process-local transaction for the target environment across VM instances, close cursors, discard uncommitted writes, and preserve invalidated handle tombstones so later actions fail with `dblm.resize.force.started`. Do not affect other processes. See [Stage925 plan](stage925-dblm-force-map-growth.md).

## Stage926 — DBLM resize lifecycle events and state snapshot

Publish DBLM map-growth lifecycle events (`started`, `finished`, `error`) through the existing `task.spawnFor()` event broker using the DB handle as the source selector, and expose `dblm.resizeState(db)` with the common event payload. Keep event handlers asynchronous and outside the resize critical section. Implement `dblm.waitResize()` separately with a scheduler-native park/wakeup path; do not use polling or block worker threads. See [Stage926 plan](stage926-dblm-resize-lifecycle-events.md).


## Stage927 — DBLM fully qualified resize event names

Use fully qualified event names `resize.started`, `resize.finished`, and `resize.error` with `task.spawnFor(db, 'dblm', eventName, #handler)`. Keep the payload `status` values as `started`, `finished`, and `error`; update examples, docs, and regression coverage. See [Stage927 plan](stage927-dblm-qualified-resize-event-names.md).


## Stage928 — DBLM scheduler-native waitResize

Implement `dblm.waitResize(db, timeoutMs?)` as a scheduler-native task park keyed by the process-wide DBLM environment source and resize generation. Signal on the terminal resize transition or a scheduler timer, retain recent generation-scoped terminal snapshots to close the state-check/register race, and return the terminal payload or a timeout snapshot without cancelling the resize. Do not poll, sleep, or block a worker thread. See [Stage928 plan](stage928-dblm-scheduler-native-wait-resize.md).


## Stage929 — DBLM WASM warning cleanup and cross-thread force audit

Remove Emscripten single-thread unused wait-path warnings while retaining the Native and Emscripten-pthread timed wait implementation. Audit foreign-thread write transaction handling for `mapGrow(force)`; preserve the safe `dblm.mapGrow.force.thread_busy` rejection because LMDB write transactions remain OS-thread-owned. No storageStats duplication and no cross-process resize work. See [Stage929 plan](stage929-dblm-wasm-warning-and-force-writer-audit.md).


### Stage930 — DBLM storage statistics percentages

Add derived `usedPercent` and `freePercent` fields to `dblm.storageStats()` so Native and FLEditor UIs can show map page-extent usage as a percentage. Keep the existing byte counters and semantics unchanged; percentage values are complementary, clamped to 0–100, and null for a zero map size. See [Stage930 plan](stage930-dblm-storage-stats-percentages.md).


## Stage931 — DBLM storage statistics FLEditor discovery

Expose `dblm/26_storage_stats.fl` in the FLEditor example picker and align the FLEditor documentation with the new `usedPercent` / `freePercent` fields. Add a focused smoke guard for API/docs/source parity. This does not add LMDB project persistence or cross-process resize. See [Stage931 plan](stage931-dblm-storage-stats-fleditor-discovery.md).


## Stage932 — DBLM broad regression and boundary validation

Broaden DBLM verification without changing runtime limits or storage semantics. Extend the planner-vs-primary-scan benchmark to 49%, 50%, and 51% around the default 2,048-candidate boundary while retaining exact expected-count assertions at 1%, 10%, 50%, and 90%. Give the benchmark a configurable explicit map size so larger row counts do not hit LMDB's 1 MiB default. Add a DBLM JSON_QUERY nested-wildcard regression that expands beyond 1,024 values and confirms that a record is counted once even when many nested values match. Add a dedicated headless Emscripten DBLM smoke and include it in the full WASM test target. Record Native suite, benchmark, LMDB probe, and repeated concurrency/lifecycle validation. Actual Emscripten build and browser validation are intentionally handed to the user. LMDB IndexedDB persistence, cross-process resize, and Remote Tunnel work are excluded. See [Stage932 plan](stage932-dblm-broad-validation.md).

## Stage935 — DBLM primary-key tags and typed key indexes

Add opt-in `keyTagMode` (0 disabled, 1 Boolean/Integer/String key tags) with persistent database settings and strict mode compatibility on reopen. Parse slash-separated primary-key segments as Boolean (`field`), Integer (`field=integer`), or String (`field:string`); ignore all key-tag parsing when the primary key begins with `#`. Maintain one `MDB_DUPSORT` key-tag DBI with numeric type discriminator 0/1/2, ordered Integer encoding for equality/range lookups, and collision-verified String hash lookup. Integrate `$key` into the existing DBLM JSON_QUERY `query` parameter for `find`, filtered `count`, and `delWhere`; key-only queries must not parse record values, while hybrid predicates use key indexes before JSON evaluation. Native `json.check/find/count` must reject `$key` with `json.query.key.not_supported`. Build tags for existing databases through resumable bounded backfill, maintain them atomically with writes/deletes, and benchmark million-key lookup, range, compound-query, maintenance, and backfill workloads. See [Stage935 plan](stage935-dblm-key-tag-indexes.md).

## Stage941 — DBLM primary-key Key Tags segment parser

Add an independent typed parser/validator for slash-separated primary-key Key Tags, with ASCII field identifiers, signed-int64 canonicalization, non-empty UTF-8 string values, bounded/deduplicated tags, and leading-`#` opt-out. Keep DBLM writes, LMDB indexes, backfill, query execution, and planner integration deferred. See [Stage941 plan](stage941-dblm-key-segment-parser.md).

## Stage942 — DBLM Key Tags AST matcher

Add a standalone evaluator for the Stage940 Key Tags AST over Stage941 parsed key tags. Define typed predicate and multi-value `!=` semantics, Boolean presence/absence, and safe AST evaluation. Keep DBLM API and LMDB index integration deferred. See [Stage942 plan](stage942-dblm-key-tags-matcher.md).

## Stage943 — DBLM Key Tags query integration (scan-only)

Integrate the Stage940 Key Tags AST, Stage941 segment parser, and Stage942 matcher into filtered `dblm.find(db, keyQuery, jsonQuery, limit, offset)` and `dblm.count(db, keyQuery, jsonQuery)`. Dispatch `*`/`=*`, exact `=name`, prefix `=name/*`, inclusive range `=[a..z]`, and otherwise Key Tags expressions. Evaluate Key Tags from primary-key segments and combine with JSON_QUERY using an outer AND; `jsonQuery == '*'` is an identity filter that avoids JSON predicate parsing. Use correctness-first primary scans for Key Tags and hybrid queries, retaining the existing JSON-only index planner. No Key Tags DBI, persistent keyTagMode, backfill, postings, or Key Tags planner. See [Stage943 plan](stage943-dblm-key-query-integration.md).


## Stage944 — DBLM Key Tags write validation and keyTagMode foundation

Add persistent `keyTagMode` 0/1 settings, strict compatibility on reopen, a correctness scan when upgrading a legacy mode-0 database to mode 1, and Stage941 segment validation on every new mode-1 primary-key write. Preserve the setting across `clear` and `reset`. Do not add Key Tags postings, backfill state, or index planning yet. See [Stage944 plan](stage944-dblm-key-tag-write-validation.md).


## Stage945 — DBLM Key Tags index foundation and atomic posting maintenance

Create persistent Key Tags postings, a collision-checked tag dictionary, and transactionally maintain postings on `set`, `del`, streaming bulk deletion, `clear`, and `reset`. Keep scans authoritative; defer backfill, READY state, and query planning. See [Stage945 plan](stage945-dblm-key-tag-posting-maintenance.md).

## Stage946 — DBLM Key Tags incremental backfill and READY publication

Implemented explicit bounded Key Tags backfill APIs (`keyTagRebuildStart`, `keyTagRebuildStep`, `keyTagRebuildStatus`). KTB1 progress and the last primary-key cursor persist in the Key Tags settings DBI. Each batch adds postings and advances progress in one LMDB transaction; `MDB_NODUPDATA` makes repair idempotent. Stage945's atomic live-write/delete maintenance remains active during the scan, so concurrent inserts and deletes require no separate delta journal. The final batch publishes READY atomically with its postings. `dblm.reset()` clears the backfill record so the database can be rebuilt from scratch. Query planning remains scan-based; postings are not used by find/count/delWhere yet. See [Stage946 plan](stage946-dblm-key-tag-incremental-backfill.md).

## Stage948 — DBLM Key Tags query planner integration

Use Stage945/946 Key Tags postings after the persistent backfill publishes
`READY` in the active LMDB snapshot. Add bounded candidate planning for field
existence, Boolean true, Integer comparisons/BETWEEN, and String equality;
compose safe AND intersections and OR unions, retain positive AND supersets
when residual predicates are unsupported, and re-evaluate the complete AST and
JSON_QUERY for every candidate. Integrate `find`, filtered `count`, and
`delWhere`, with scan fallback for non-READY state, unsupported expressions,
and candidate/memory budget limits. See
[Stage948 plan](stage948-dblm-key-tag-query-planner-integration.md).


## Stage949 — DBLM Key Tags cost planner and explain integration

Compare exact READY Key Tags candidate cardinality against the existing JSON
secondary-index estimate, select the smaller safe candidate source, and expose
the selected source through `explainAnalyze(..., keyQuery?)`. Preserve complete
predicate verification and scan fallback. Cross-index posting intersection is
deferred. [Stage949 plan](stage949-dblm-key-tag-cost-planner-explain.md).


## Stage971 — DBLM Numeric Key Index Backfill & Atomic Maintenance

Implemented the ordered numeric Key Tags DBI lifecycle after Stage970's foundation. `numericIndexBuild` creates or resumes a persisted NIB1 backfill, `numericIndexBuildStep` advances a bounded primary-key cursor, and `numericIndexBuildStatus` reports NOT_FOUND/BUILDING/READY. Integer postings use signed-order big-endian int64 encoding and are maintained atomically with set/delete/bulk-delete/clear. Live writes during backfill make the scan idempotent without a delta journal. READY is published with the final batch; reset recreates the numeric DBI and resets its state. Numeric range/BETWEEN query planning remains deferred to Stage972. See [Stage971 plan](stage971-dblm-numeric-index-backfill-maintenance.md).

## Stage972 — DBLM Numeric Range Query Planner Integration

Use the READY ordered numeric Key Tags DBI for signed-integer `>`, `>=`, `<`, `<=`, and inclusive `between` predicates. Keep integer equality on the collision-checked Key Tags hash path. Compose numeric candidate sets through the existing safe AND intersection and OR union planner rules, including the JSON-index streaming intersection path; retain scan/dictionary fallback whenever the numeric index is disabled or not READY. Re-evaluate the complete Key Tags AST and JSON_QUERY for every candidate. The numeric index remains exclusive to primary-key Key Tags and does not alter JSON secondary-index storage or planning. See [Stage972 plan](stage972-dblm-numeric-range-query-planner-integration.md).

## Stage973 — DBLM Numeric Index Benchmark & Optimization

Benchmark the numeric Key Tags B-tree against dictionary range scans with equivalent datasets and verified result counts. Reduce numeric range seek overhead with bounded stack scratch storage and one-time upper-bound encoding; add full signed-int64 endpoint coverage. Do not introduce an ungrounded selectivity threshold because observed crossover varies by cardinality and cache state. Numeric indexing remains opt-in. See [Stage973 plan](stage973-dblm-numeric-index-benchmark-optimization.md).

## Stage974 — DBLM Numeric Index Planner Observability

Extend `explainAnalyze()` with explicit Key Tags strategy, numeric-index state/use, posting-read counts, candidate counts before/after deduplication, and precise fallback reasons. Correct the numeric planner dispatch so inclusive `between` also reaches the READY numeric B-tree path. Preserve the existing query semantics and persistent format. See [Stage974 plan](stage974-dblm-numeric-index-planner-observability.md).


## Stage975 — DBLM Numeric B-tree + JSON Cursor Intersection

Use the READY numeric Key Tags B-tree as the candidate source for a single integer range/BETWEEN atom when intersecting with READY JSON equality cursors. Because numeric postings are ordered by value rather than primary key, collect them under a bounded budget, sort/deduplicate primary keys, and probe JSON cursors in the same LMDB snapshot. Preserve dictionary-stream fallbacks for unavailable numeric indexes and current multi-atom execution. See [Stage975 plan](stage975-dblm-numeric-json-cursor-intersection.md).


## Stage976 — DBLM Numeric B-tree for Multi-Atom JSON Cursor Intersections

Extend the direct Key Tags/JSON equality-cursor path to use a READY numeric B-tree range as the candidate source for exactly one positive numeric range atom inside a multi-atom AND expression. Re-evaluate the complete Key Tags AST for every candidate, preserve same-snapshot JSON probes, and fall back to dictionary posting streams when the numeric index is unavailable or the bounded candidate buffer overflows. See [Stage976 plan](stage976-dblm-numeric-multi-atom-json-intersection.md).


## Stage977 — DBLM Numeric B-tree for Multiple Range Predicates

Extend the direct Key Tags/JSON equality-cursor path to use one READY numeric B-tree range as the candidate source when a positive AND expression contains multiple numeric range predicates. Recheck the complete Key Tags AST for every candidate rather than merging independently value-ordered posting streams; preserve bounded-memory dictionary fallback. See [Stage977 plan](stage977-dblm-numeric-multiple-range-intersection.md).


## Stage978 — DBLM Numeric B-tree Most-Selective Range Driver

For a multi-range Key Tags AND + JSON equality-cursor plan, compare numeric posting cardinalities in the same LMDB snapshot and use the smallest measured range as the bounded candidate driver. Bound each estimate by the best count already seen and the candidate budget; keep deterministic first-atom tie-breaking, full-AST rechecks, and dictionary fallback. Expose estimate reads through `postingsRead`. See [Stage978 plan](stage978-dblm-numeric-most-selective-range-driver.md).


## Stage979 — DBLM Native + FLEditor WASM Strategy Benchmark Suite

Add perf-category case #202 under `test/cases/dblm/` and a shared runner that executes identical generated FlatL benchmark sources on Native and FLEditor WASM in isolated LMDB environments. Cover primary scan/JSON index, Key Tags dictionary/hash/posting paths, numeric B-tree, JSON/Key Tags intersections, dictionary and candidate-budget fallbacks, and uniform/dense/skewed distributions. Report warm-up-separated median/P95 query timings, separate index-build time, and `explainAnalyze()` planner counters including temporary candidate bytes. See [Stage979 plan](stage979-dblm-cross-platform-perf-suite.md).

## Stage980 — DBLM Independent Scale Benchmark Phases

Add individually selectable scale benchmark cases for transaction-batched
insert, secondary-index build, indexed updates with a READY index, and indexed
count/find. Keep fixture preparation outside each measured phase, preserve the
existing combined #37–39 cases, and document direct `bin/run_tests` selectors.
See [Stage980 plan](stage980-dblm-independent-scale-benchmark-phases.md).


## Stage981 — DBLM Skip Unchanged Secondary-Index Postings

For each READY JSON secondary index, compare the old and new deduplicated
extracted-key sets and remove/insert only the keys that actually changed. Keep
unique-index preflight and full-record online-rebuild journaling intact. Add a
correctness regression and a separate individual-autocommit benchmark where the
indexed value remains unchanged. Preserve default LMDB durability and do not
introduce transaction batching. See [Stage981 plan](stage981-dblm-skip-unchanged-index-postings.md).

## Stage982 — DBLM Skip Unneeded Old Primary-Value Reads

Avoid the primary-record `mdb_get()` in `dblm.set()` when Key Tags are disabled
and the catalog snapshot contains no READY secondary JSON index. When READY
indexes exist, load the old value lazily inside index maintenance; when Key
Tags are enabled, retain the lookup needed to distinguish inserts from
immutable-key overwrites. Preserve online rebuild journaling, explicit
transaction snapshots, per-call autocommit, and default LMDB durability. See
[Stage982 plan](stage982-dblm-skip-unneeded-old-value-read.md).

## Stage983 — DBLM DBI Lifecycle & Concurrent Drop Tests

Add native LMDB probes for active reader/cursor behavior across `mdb_drop(...,
0)` and `mdb_drop(..., 1)`, in-process and cross-process. Test same-name DBI
recreation, explicit local `mdb_dbi_close()` after old readers drain, and a
test-only transaction/cursor lease registry prototype. Keep runtime behavior
unchanged until these observations are reviewed. See
[Stage983 plan](stage983-dblm-dbi-lifecycle-concurrency-tests.md).

## Stage984 — DBLM Retired DBI Handle Registry

Integrate transaction and cursor reference tracking for secondary-index DBI
handles. `indexDrop()` now empties the named DBI with `mdb_drop(..., 0)`, retires
the local generation by LMDB snapshot ID, and closes the local handle only after
all snapshots/cursors that could see it have drained. Recreate registers a new
generation. Online rebuild publication retires the old physical DBI and
registers the shadow generation. See
[Stage984 plan](stage984-dblm-dbi-retired-handle-registry.md).


## Stage985 — DBLM Cross-Process Index Generation Lifecycle

Add a native POSIX two-process integration case proving that a process B
read-only snapshot retains the pre-DROP secondary JSON index view while
process A updates the record, drops the index with `mdb_drop(..., 0)`, and
recreates the same index name. After B releases its old snapshot, a fresh
transaction in B must resolve the recreated catalog/index and return the new
JSON record. This validates LMDB MVCC plus process-local handle retention; it
does not mean B learned A's local registry generation. See
[Stage985 plan](stage985-dblm-cross-process-index-generation.md).

## Stage986 — DBLM Cross-Process Lifecycle Stress & Recovery

Add native POSIX case #208 with four consecutive cross-process
DROP/recreate cycles while B retains one old snapshot. Verify the old snapshot
after every cycle, then verify the final generation in B after the old
transaction ends, after A closes its environment, and after B closes and
reopens its own environment. No production runtime lifecycle changes. See
[Stage986 plan](stage986-dblm-cross-process-lifecycle-stress.md).

## Stage987 — DBLM Internal DBI Lifecycle Audit

Audit main, catalog, rebuild metadata, Key Tags settings/postings/hash/records,
optional numeric Key Tags, and secondary JSON index DBIs. Record the actual
`open`/use/`clear`/`reset`/`close` lifecycle and keep the Stage984 registry
limited to secondary JSON index generations unless tests prove another DBI
needs leases. Highlight that `reset_begin()` is process-local and that
cross-process `mdb_drop(..., 1)` behavior remains untested. Define Stage988's
two-process reset/Key Tags test matrix. See
[Stage987 plan](stage987-dblm-internal-dbi-lifecycle-audit.md).


## Stage988 — DBLM Cross-Process Reset & KeyTags DBI Lifecycle

Add native POSIX case #209 to test `dblm.reset()` from process A while process
B holds a pre-reset read transaction. Cover Key Tags postings/hash/dictionary
lookups and optional numeric range postings with `numericKeyIndex` disabled and
enabled. Verify B's old snapshot, post-reset writes/rebuilds through its
already-open runtime, and fresh-environment reopen. Focused GCC and Clang
validation passed 10/10 each. No production lifecycle changes; see
[Stage988 plan](stage988-dblm-cross-process-reset-keytag-lifecycle.md).

## Stage989 — DBLM Cross-Process Reset Writer Serialization

Add native POSIX test #210 for process A resetting while process B holds an
active LMDB write transaction. Confirm reset serializes behind B's writer and
leaves the database empty after B commits. GCC passed 10/10 repetitions. This
is test-only and does not introduce cross-process leases or runtime changes;
see [Stage989 plan](stage989-dblm-cross-process-reset-writer-serialization.md).

## Stage990 — DBLM Simultaneous Cross-Process Reset

Add native POSIX case #211: two processes independently open the same DBLM
path, synchronize at a barrier, and execute `flat_dblm_reset()` concurrently.
Require both resets to complete and a fresh runtime to observe an empty
primary DB. GCC and Clang focused binaries passed 10/10 runs each (Clang linked
the GCC-built common objects). Test-only; no runtime/API changes. See
[Stage990 plan](stage990-dblm-simultaneous-cross-process-reset.md).

## Stage991 — DBLM Catalog Generation Cache Architecture & Tests

Document the proposed process-local immutable decoded-catalog cache, persistent
`catalog_epoch`/`catalog_generation`, transaction-snapshot selection, refcounted
retirement, cross-process invalidation, and Stage897 compatibility. Add a
standalone test-only LMDB cache model covering C1–C9; do not modify DBLM runtime
or persistent production metadata in this stage. GCC and Clang focused probes
pass 10/10 repetitions (9/9 checks per run). Runtime integration is deferred to
Stage992+. See [Stage991 plan](stage991-dblm-catalog-generation-cache-architecture-tests.md).


## Stage992 — DBLM Persistent Catalog Epoch & Generation Metadata

Add `__flat_dblm_meta_v1` with persistent `catalog_epoch` and
`catalog_generation`, initialize legacy environments transactionally, and bump
generation atomically with successful index define/build/drop and final online
rebuild publication. Reset advances epoch and restarts generation at zero in
the reset transaction. Keep the global decoded-catalog cache and the future
per-handle `indexCache: 0/1` option out of this stage. Runtime cases #213/#214
verify publication and abort semantics; see
[Stage992 plan](stage992-dblm-catalog-generation-metadata.md).


## Stage993 — DBLM Process-local Immutable Catalog Cache Registry

Implement the process-local immutable `FlatDblmIndexDef` version registry keyed
by environment identity + persistent epoch/generation. Loader work stays
outside the registry mutex; publication rechecks concurrent loads; refcounted
retirement preserves old snapshots and late old-snapshot loaders cannot evict
newer versions. Add standalone real-LMDB tests (#215). Keep DBLM `set`/`del`
integration and `indexCache` option for later stages. See
[Stage993 plan](stage993-dblm-process-local-catalog-cache-registry.md).


## Stage994 — DBLM Autocommit Catalog Cache Integration

Connect the Stage993 immutable catalog cache to autocommit secondary-index
maintenance in `set` and `del`. Read epoch/generation in the consuming LMDB
snapshot, load definitions from that same snapshot, and leave explicit
transactions on the Stage897 transaction-local cache. Add regression case #216
for generation transitions, multiple handles, explicit abort, rebuild, and
reset. The public `indexCache` option remains deferred. See
[Stage994 plan](stage994-dblm-autocommit-catalog-cache-integration.md).


## Stage995 — DBLM Lifecycle Probes Honor TMPDIR

Update native lifecycle probes #205 and #206 to create their temporary LMDB
environments beneath `TMPDIR` when configured, retaining `/tmp` as the POSIX
fallback and leaving the Windows temp-path behavior unchanged. This is a
test-harness portability fix only; no DBLM runtime or LMDB lifecycle semantics
change. #205 passed on the Linux validation host. #206 remains pending
Termux-side validation because the local native build could not complete.
See [Stage995 plan](stage995-dblm-lifecycle-probes-tmpdir.md).

## Stage996 — FGIR Instruction Limit 8192 & DBLM #196 Backfill Test

Raise the per-block FGIR instruction ceiling from 128 to 8192 while retaining
geometric dynamic allocation. Correct DBLM case #196 to perform six
`numericIndexBuildStep(db, 3)` calls before asserting `READY`, based on the
fresh-environment progress observed during Termux diagnosis. Remove temporary
debug output. No DBLM runtime or LMDB behavior changes; see
[Stage996 plan](stage996-fgir-limit-and-dblm196-backfill-test.md).

## Stage997 — DBLM Per-Handle Catalog Cache Option

Expose `indexCache: 0|1` in `dblm.open(path, options?)`, defaulting to `1`.
The setting belongs to each local DBLM handle and must not participate in
shared-environment compatibility checks: handles sharing one LMDB environment
may choose different values. `0` bypasses the process-local immutable catalog
cache for autocommit secondary-index maintenance; `1` uses the Stage993/994
cache. Explicit transactions always retain the Stage897 transaction-local
catalog snapshot cache, regardless of the originating handle's setting.
Cover mixed-policy handles, schema generation changes, autocommit set/delete,
and explicit transaction rollback. See
[Stage997 plan](stage997-dblm-per-handle-index-cache-option.md).


## Stage998.2 — Live Output in the Native Test Runner

Add opt-in `bin/run_tests -o` / `--outlive` behavior. The runner forwards child
stdout/stderr immediately while continuing to retain the bounded capture buffer
used by existing assertions. Preserve the default buffered behavior when the
option is absent, avoid printing captured output twice, and implement matching
POSIX and Windows pipe behavior.

## Stage998 — DBLM Catalog Cache Performance Comparison

Add reproducible performance cases comparing `indexCache: 0` and `indexCache: 1`
on the same DBLM workload and hardware. Include a 500,000-record initial
dataset and 25,000 autocommit updates, separate setup/build timing from update
timing, verify index consistency and equal final data, and report repeated
measurements (median and P95). Keep durability defaults unchanged and avoid
combining autocommit writes into larger transactions. This stage measures the
per-handle option introduced in Stage997; it does not change cache semantics.

## Stage998 — DBLM Catalog Cache Performance Comparison

Compare the per-handle `indexCache: 0` and `indexCache: 1` policies introduced
in Stage997 using identical 500,000-record fixtures and 25,000 individual
autocommit updates. Keep fixture creation and secondary-index construction
outside the timed update interval. Preserve LMDB's default durability and
individual autocommit semantics; do not use `noSync` or grouped update
transactions. Run warm-ups and repeated alternating samples, reporting median
and nearest-rank P95. Each sample must verify identical expected final
populations and `dblm.indexCheck()` integrity (zero missing/orphan entries).
See [Stage998 plan](stage998-dblm-index-cache-performance-benchmark.md).


## Stage998.1 — DBLM Benchmark Progress Visibility

- Add compile/run phase markers and periodic child-process heartbeat output to
  `test/bench/dblm_index_cache_compare.sh`.
- Keep the workload, LMDB durability, setup transaction, and timed individual
  autocommit update loop unchanged.
- Heartbeat indicates process liveness only; it does not claim percentage
  progress within fixture insertion or index construction.
- See [Stage998 benchmark plan](stage998-dblm-index-cache-performance-benchmark.md).

## Stage999 — POSIX Live PTY EOF Handling

Treat Linux PTY-master `EIO` after the child closes its slave as normal EOF in
both live-capture read loops. Preserve signal/exit decoding and bounded output
capture. Extend the existing port shell-capture regression to cover successful
live PTY completion and retained output. No CLI, Windows, or DBLM behavior
changes. See [Stage999 plan](stage999-run-tests-pty-eio-fix.md).


## Stage1000 — DBLM Index-Cache Benchmark Phase Timing

Instrument `perf[47]` internally so every sample reports separate elapsed times
for database open, fixture insertion, fixture commit, index definition, index build, pre-update
index check, the existing timed update loop, each indexed lookup, post-update
index check, and database close. Emit phase start markers so live output and
heartbeats identify the phase currently executing. Preserve the existing
`DBLM-INDEX-CACHE` update timing boundaries, workload, transaction boundaries,
LMDB durability, correctness checks, and summary statistics. Benchmark-only; no
DBLM runtime changes. See
[Stage1000 plan](stage1000-dblm-benchmark-phase-timing.md).


## Stage1001 — DBLM Benchmark Warm-up Statistics Correction

Correct the Stage1000 benchmark runner so explicitly configured warm-up runs are
not appended to measured sample files. Warm-ups remain visible and execute the
same workload; only measured rounds contribute to summary statistics. No runtime
or benchmark workload semantics change. See
[Stage1001 plan](stage1001-dblm-benchmark-warmup-stats.md).

## Stage1002 — DBLM Index-Cache Catalog-Size Benchmark

Extend `perf[47]` with a configurable 1–32 READY-index catalog. Every record
contains the indexed `state` field and fixed values for all additional indexed
fields; the timed update changes only `state`. Build and validate every selected
index outside the timed update loop, and retain separate phase timings. This
isolates whether the catalog cache advantage grows with definition count while
keeping the same autocommit workload. Benchmark-only; no runtime changes. See
[Stage1002 plan](stage1002-dblm-index-cache-catalog-scale.md).

## Stage1003 — DBLM Index-Cache Benchmark Payload Chunking

Generate fixture JSON from short runtime string fragments so all 1–32-index
benchmark variants remain within FlatL compiler payload and source-line limits.
The record contents and update workload are unchanged. Benchmark-only; no DBLM
runtime changes. See
[Stage1003 plan](stage1003-dblm-index-cache-benchmark-payload-chunking.md).


## Stage1006 — DBLM indexCheck Diagnostics

Add opt-in MDB_GET_BOTH, MDB_SET, and MDB_NEXT counters inside indexCheck and a dedicated perf[49] run that reports pre/post indexCheck phase timings for both indexCache modes. No algorithm or persistence changes.

## Stage1011 — DBLM Binary JSON Format Specification

Specify the new `jsonFormat` environment property: `0` is the current JSON text
format and remains the default; `1` is a recursive DBLM Binary JSON format; `2`
is reserved for a distinct schema-driven object/table format. A database has one
persistent format, all handles/processes must agree, and opening with a
mismatched format fails. No implicit migration or mixed-format database is
supported. Define format 1 as a self-contained recursive tree with an explicit
record header, typed nodes, object property directories, array element
directories, UTF-8 strings, and record-relative offsets. Preserve nested
objects and arrays rather than flattening them. Keep `dblm.get()`'s public JSON
text result and reuse the already-parsed document for index extraction when
format 1 is integrated. This stage is specification-only; encoder/decoder,
metadata enforcement, runtime integration, direct path access, index
integration, and benchmarks are deferred to Stages1012–1016. See
[Stage1011 plan](stage1011-dblm-binary-json-format-specification.md).


## Stage1012 — DBLM Binary JSON Encoder and Decoder

Implement the standalone recursive `FLJ1` encoder/decoder and round-trip/corruption tests. Keep `dblm.open()`, persistent format metadata, `dblm.set()`/`dblm.get()`, and index maintenance unchanged; those are Stage1013 and later.


## Stage1013 — DBLM Binary JSON Array Decode Fix

Fix format-1 array decoding so every decoded element (including NULL, booleans, numbers, and strings) is retained in order. Decode child nodes into a temporary FlatValue array and construct the destination with `flat_list_build()`, which pins nested collection values during construction. Move the codec test from duplicate case ID 216 to unique case ID 218 and update its Makefile source path. No DBLM storage integration or format contract changes.


## Stage1014 — DBLM Binary JSON Nested Decode Diagnostics

Add phase-specific diagnostics to codec case 218 to identify whether the remaining deeply nested document failure occurs during parsing, encoding, decoding, stringification, or corruption validation. Do not change codec/runtime behavior until the failing phase is known.


## Stage1015 — DBLM Binary JSON Object Decode Fix

Fix recursive format-1 object decoding by decoding all members into temporary key/value arrays and constructing each object once with `flat_obj_build()`. This mirrors the safe array reconstruction strategy introduced in Stage1013. Preserve key order and existing FLJ1 wire format. Keep DBLM storage integration deferred.


## Stage1016 — DBLM Binary JSON Empty-Object Decode Fix

Handle zero-member `BN_OBJECT` nodes with `flat_obj_empty()` instead of passing NULL temporary arrays to `flat_obj_build()`. Extend case 218 with nested empty-object/empty-array combinations and remove the obsolete duplicate `216_binary_json_codec` registration while retaining `216_autocommit_catalog_cache`. No FLJ1 wire-format or DBLM runtime integration changes.


## Stage1017 — DBLM Binary JSON Object Value Binding Fix

Correct `flat_obj_build()` to bind each copied value in the destination object's entry, not the temporary source array. This prevents nested list/object references from remaining unbound and being reaped or reused during later allocations. Case 218's deeply nested round-trip is the regression test. No FLJ1 wire-format or DBLM runtime integration changes.

- Stage1018 — DBLM Binary JSON Decoder Child Lifetime Fix: pin recursively decoded children during sibling decoding; see [Stage1018 plan](stage1018-dblm-binary-json-decoder-child-lifetime-fix.md).


## Stage1019 — DBLM jsonFormat Persistent Environment Configuration

Add `jsonFormat: 0|1|2` to `dblm.open()`, persist the chosen value in the environment metadata DBI, and reject mismatches across handles/processes. Existing C open APIs continue to default to format 0. Format 2 remains reserved. Add DBLM case #219. Do not change primary-value `set/get` storage or index maintenance in this stage. See [Stage1019 plan](stage1019-dblm-json-format-persistent-config.md).

## Stage1020 — DBLM jsonFormat Test TMPDIR Portability Fix

Update DBLM case #219 to derive its `mkdtemp()` path from `getenv("TMPDIR")`, falling back to `/tmp` only when unset. Validate path construction for truncation. No DBLM runtime or `jsonFormat` behavior changes. See [Stage1020 plan](stage1020-dblm-json-format-test-tmpdir-fix.md).

## Stage1021 — DBLM Binary JSON `set()` Storage Integration

For `jsonFormat: 1`, parse the input once, encode FLJ1, and store binary primary values. Reuse the parsed tree for READY secondary-index extraction; decode previous FLJ1 values for overwrite maintenance and make primary-record index build/rebuild/check paths format-aware. Keep rebuild-journal values in JSON text, preserve format-0 behavior and autocommit/durability, and reject writes in reserved format 2. Add DBLM case #220 to inspect the raw LMDB record. `dblm.get()` remains intentionally unintegrated until Stage1022. See [Stage1021 plan](stage1021-dblm-binary-json-set-storage.md).


## Stage1022 — DBLM Binary JSON Strict `set()` Validation

Make format-1 `dblm.set()` use strict JSON parsing, not the query parser's text-to-JSON-string fallback. Reject malformed, empty, whitespace-only, and embedded-NUL inputs before writing. Fix case #220 to compare canonicalized values using separate pools rather than requiring original object-key order. Focused case #220 passed locally; full DBLM suite was attempted but did not complete in the available run window. See [Stage1022 plan](stage1022-dblm-binary-json-strict-set-validation.md).


## Stage1028 — FLJ1 Direct JSON Pointer Reads in DBLM

Add `dblm.getPath(dbOrTransaction, key, jsonPointer)` for `jsonFormat: 1`. Validate the complete FLJ1 document, traverse RFC 6901 paths through zero-copy views, and decode only the selected subtree for compact JSON-text output. Missing keys/paths return `null`; format 0 remains unchanged and is not supported by this direct binary API. DBLM case #227 covers nested objects/arrays, escaped pointer segments, scalar/null/empty values, root selection, missing paths, and read transactions. See [Stage1028 plan](stage1028-flj1-dblm-get-path.md).


## Stage1029 — DBLM Format-Independent JSON Path Mutations

Standardize `dblm.getPath`, `dblm.setPath`, and `dblm.delPath` on one public JSON path syntax independent of `jsonFormat`. Paths begin with `$`, use `.property` and `[index]`, and reserve `[<]` / `[>]` for array-edge operations: set prepends/appends, delete removes the first/last element. `setPath` replaces the root at `$`, replaces existing array indices, and may create only the final object property; intermediate containers and array indices must exist. `delPath` cannot delete the root. Path mutations parse and validate the supplied JSON value, then use the regular DBLM write path to preserve secondary-index maintenance and transaction behavior. Case #228 covers format 0 and format 1 parity, path reads, property creation, array edge insertions/deletions, indexed deletion, and root replacement. See [Stage1029 plan](stage1029-dblm-json-path-api.md).

## Stage1030 — DBLM JSON Path Regression and Integrity Tests

Harden Stage1029 through transaction/snapshot, secondary-index, unique-constraint, format-parity and invalid-path tests (#229–#238). Regression coverage exposed and fixed two collection-lifetime issues in copy-on-write mutations and an unconditional NUL-byte check that incorrectly rejected binary FLJ1 documents. See [Stage1030 plan](stage1030-dblm-json-path-regression-tests.md).

## Stage1031 — DBLM JSON Format and JSON Path Performance Baseline

Add Native baselines for JSON text versus FLJ1 path operations, secondary-index build/rebuild/check, map growth/storage telemetry, and `indexCache: 0/1` using the existing cache comparison benchmark. Keep timing thresholds informational, use three measured rounds with warmups excluded, preserve default LMDB durability and per-call autocommit, and do not change runtime behavior. See [Stage1031 plan](stage1031-dblm-json-path-performance-baseline.md).

## Stage1032 — DBLM JSON Path Benchmark Warm-up Accounting Fix and Results

Fix warm-up sample exclusion in `test/bench/dblm_json_path_compare.sh` using a POSIX `case` pattern, and document the first 2,000-row Termux measurements for JSON format 0/1 and `indexCache: 0/1`. Keep all runtime behavior, durability, and autocommit semantics unchanged. See [Stage1032 plan](stage1032-dblm-json-path-benchmark-warmup-fix-and-results.md).

## Stage1033 — DBLM JSON Path `setPath()` Phase Profiling

Add opt-in aggregate phase timing for `setPath()` to separate record loading, replacement JSON parsing, copy-on-write mutation, stringify, and the regular DBLM store path. Keep profiling disabled by default and do not alter API semantics, durability, autocommit, or the clean benchmark workload. The initial 100-row profile shows the store path dominates; binary encoding, index maintenance, and commit remain combined and need separate measurement before optimization. See [Stage1033 plan](stage1033-dblm-json-path-setpath-profile.md).

## Stage1043 — DBLM FLJ1 Rebuild Replay and Catalog Cache Synchronization Fixes

Keep rebuild-journal payloads in JSON text, but re-encode replayed values to
FLJ1 before extracting index keys and writing the rebuild source DBI for
`jsonFormat:1`. Protect the shared catalog-cache lease pointer/identity fields
under `dblm_lock()` while keeping cache loading outside that lock. Synchronize
catalog-cache diagnostic counters and their take/reset operation. Clarify that
`jsonFormat:2` remains reserved with no value codec yet; its future direction is
schema-based object storage reusing compiled FlatL `<schemas>` definitions via
separate `addObjDef` / `setObj` / `getObj` / `delObj` APIs. Add repeated-key
format-1 rebuild replay regression coverage and concurrent diagnostic-counter
test coverage. See [Stage1043 plan](stage1043-dblm-flj1-rebuild-cache-race-fixes.md).


## Stage1045 – FLJ1 Canonical-Order Invariant and Serializer Fast Path

Remove the direct serializer's per-object order scan and heapsort fallback. The FLJ1 encoder writes object members in recursive canonical bytewise order. The initial Stage1045 implementation also checked this invariant in `flat_json_binary_open()`; that GET-time validation was removed by Stage1046 because the writer invariant is instead verified by tests. See [Stage1045 plan](stage1045-flj1-canonical-order-fast-path.md).

## Stage1046 – FLJ1 Round-Trip Contract Without GET-Time Canonical Validation

Add `flat_json_binary_open_fast()` for trusted internally generated FLJ1 values and route `dblm.get()` / `dblm.getPath()` through it, avoiding a recursive validation pass. Keep full validation available for untrusted/diagnostic paths; accessors enforce local bounds while traversing. The encoder guarantees canonical order. Extend DBLM case #239 to check canonical order on newly encoded values and require encode -> decode -> encode byte-for-byte equality. No wire-format, public API, durability, or autocommit changes. See [Stage1046 plan](stage1046-flj1-no-canonical-validation-on-get.md).


## Stage1052 — DBLM FLJ1 Index Write-Path and Scan Optimizations

Reuse the parsed `DblmJsonDocument` on format-1 `dblm.set()` for READY index maintenance instead of reopening encoded FLJ1. Use `flat_json_binary_open_fast()` for trusted primary values in index diffing and in `indexBuild()` / rebuild / `indexCheck()` scans. Add binary search to `flat_json_binary_object_get()` on canonical object directories. Fix the three DBLM JSON bench drivers that defaulted scratch output to the current directory when `TMPDIR` was unset so they match `${TMPDIR:-/tmp}` like the other bench scripts. No API or format-0 changes. See [Stage1052 plan](stage1052-dblm-flj1-index-write-path-optimization.md).


## Stage1053 — DBLM Format-1 `*Val` JSON APIs

Add `dblm.setVal`, `dblm.getVal`, `dblm.setPathVal`, and `dblm.getPathVal` for `jsonFormat: 1` only. Eliminate JSON-text round-trips on application read/write paths while keeping text `set`/`get`/`setPath`/`getPath` and format 0 unchanged. Missing keys/paths panic on `*Val` reads; JSON `null` remains a stored value. Cases #243–#244 and `doc_src/natives/dblm.md`. See [Stage1053 plan](stage1053-dblm-format1-val-api.md).


## Stage1054 — Termux LMDB and OpenSSL 4 Build Compatibility

Fix the Android/Termux Clang build failure caused by the `mdb_env_close_active` macro dropping the `excl` argument, and replace deprecated OpenSSL 4 `SSL_set1_host()` use with `SSL_set1_dnsname()` while retaining IP address verification and older OpenSSL compatibility. No LMDB synchronization or TLS verification-policy changes. See [Stage1054 plan](stage1054-termux-lmdb-openssl4-build-compat.md).

## Stage1055 (optional) — DBLM Text `getPath` Missing-Key Semantics

Align text `dblm.getPath` with `dblm.getPathVal` by panicking on missing primary keys or paths instead of returning `null`. Breaking change for cases #227/#228; defer until callers migrate or explicit version policy allows it.

## Stage1115 — List Edge Assign Sugar (`[<]` / `[>]`)

Implemented assign-only list edge sugar (`xs[<]` / `xs[>]`, nested `stock.locations[>]`, …) on the expression-path assign path; tests `list` #6–#10. See [Stage1115 plan](stage1115-list-edge-assign-sugar.md).
