**FFI1 — Library Manager:** architecture and lifecycle contract for the new `ffi` module: distinct Library/Call Handles, shared open generations, RETIRED/refcount/deferred unload, and process isolation as the only general strong force-stop boundary. Details: [FFI1_LIBRARY_MANAGER.md](FFI1_LIBRARY_MANAGER.md). Standalone C subsystem validated by the user on Termux.

**FFI2 — Symbol Resolution:** adds opaque, generation-pinning Symbol Handles, POSIX `dlsym` / Windows `GetProcAddress`, explicit borrowed-address lifetime, and regression coverage for missing symbols and deferred unload. Details: [FFI2_SYMBOL_RESOLUTION.md](FFI2_SYMBOL_RESOLUTION.md). Standalone C subsystem; host tests pass, Termux validation pending.

**Stage1005 — DBLM indexCheck Performance Optimization:** reduces repeated LMDB cursor work by using exact `MDB_GET_BOTH` posting lookup for non-unique indexes, reusing the primary cursor for reverse lookups, and hoisting max-key-size lookup. Both integrity passes and snapshot semantics remain. Details: [1005_DBLM_INDEXCHECK_PERFORMANCE.md](1005_DBLM_INDEXCHECK_PERFORMANCE.md). Runtime validation pending.

**Stage1004 — DBLM Performance Diagnostics:** adds opt-in process-local counters and timing for rebuild metadata reads, DBI registry lookups, catalog-cache activity/copy volume, and `dblm.indexCheck`; emits `DBLM-PERF-DIAG` records on final close. Perf case #48 exercises the diagnostic path. Details: [1004_DBLM_PERFORMANCE_DIAGNOSTICS.md](1004_DBLM_PERFORMANCE_DIAGNOSTICS.md). Diagnostics are disabled by default and add overhead when enabled.

# FlatL — Task Runtime & Channels plans

Acest director păstrează deciziile de arhitectură, direcția și ordinea de implementare pentru Task Runtime, Channel și viitoarea integrare UI. Scopul este ca lucrul să poată continua într-o conversație nouă fără să depindă de istoricul chatului.

**Ultima etapă de networking:** arhiva 521 adaugă nucleul bridge-ului client TCP FLT1 pentru `FlatRuntimeVirtualTcp`: mapare socket/channel, OPEN/OPENED, DATA bidirecțional, credit per canal/sesiune, FIFO inbound bounded, backpressure, half-close și close; integrarea callback-ului browser WASM și transferul efectiv al regulilor din UI rămân etapa 522. Arhiva 520 oferă contractul runtime pentru peer-uri TCP externe. Arhiva 519 adaugă politica unificată de transport FLEditor: simulator local și Remote Tunnel independente, enable separat pentru Remote/TCP/UDP, reguli Host/IP + interval porturi pentru TCP și UDP cu selecție Local/Remote, transport implicit și fallback Strict/Local/Remote; forwarding-ul efectiv al socketurilor prin FLT1 rămâne etapa următoare. Arhiva 518 adaugă setările persistente pentru reguli TCP Remote Tunnel; arhiva 517 adaugă clientul FLT1 persistent în FLEditor cu Connect/Disconnect și handshake HELLO/AUTH; arhiva 516 adaugă profilul endpoint Remote Tunnel în Settings. Arhiva 515 adaugă listener HTTP administrativ separat, legat exclusiv la `127.0.0.1`, cu `/health`, `/ready`, `/metrics` Prometheus, statistici relay și peer counts per tenant; arhiva 514 adaugă reload SIGHUP pentru rotația/revocarea token-urilor și actualizarea politicilor tenant, cu deconectarea sigură a peer-ilor existenți și audit events; arhiva 513 adaugă autentificare statică multi-tenant pentru serviciul standalone Remote Tunnel, identitate legată de peer și reguli exacte host/port izolate per tenant; arhiva 512 adaugă executabilul POSIX `flat-tunnel-relay`, configurare strictă și lifecycle foreground; arhiva 511 adaugă DNS asincron pentru UDP și destination pinning; arhiva 510 adaugă forwarding UDP nativ bidirecțional peste Remote Tunnel, cu `UDP_BIND`/`UDP_BOUND`/`UDP_DATAGRAM`/`UDP_CLOSE`, autorizare deny-by-default pentru bind, verificarea politicii pentru destinații numerice, limite per peer/global și retry pentru o datagramă păstrată per socket la backpressure; arhiva 509 adaugă TCP listener/accept, canale relay-assigned și forwarding prin TCP bridge; arhiva 508 adaugă flow control TCP agregat per sesiune peste ferestrele per canal din arhiva 507, folosind `WINDOW_UPDATE` cu `channel_id=0`; arhiva 507 adaugă flow control TCP bidirecțional per canal; arhiva 506 adaugă inbound backpressure lossless în WebSocket relay; arhiva 505 rezervă capacitate outbound pentru control; arhiva 504 integrează bridge-ul TCP în WebSocket relay; arhiva 502 adaugă forwarding TCP bidirecțional bounded; arhiva 501 adaugă orchestration TCP_OPEN; arhiva 496 adaugă connector TCP nonblocking pinned; arhiva 495 adaugă resolver DNS asincron bounded. Remote Tunnel are acum și un executabil standalone POSIX cu configurare strictă și autentificare statică multi-tenant; rămân pași separați rate limiting per tenant, Origin policy internă, TLS integrat, reconnect/heartbeat automat și integrarea traficului TCP/UDP al programelor FlatL cu canalele FLT1. Simulatorul local din FLEditor rămâne independent și offline-capabil. Utilizatorul a confirmat anterior rebuild-ul WASM complet pentru UDP; integrarea nouă a setărilor trebuie verificată printr-un nou rebuild și test în browser. Arhiva 351 Task/Channel WASM este validată de utilizator atât prin `make fleditor-wasm-test` în Termux, cât și prin rularea manuală a celor trei exemple în browser. Arhiva 352 implementează `#panic.#target.any`, inclusiv caller-chain și child-task VM. Lucrul se oprește după etapa B; UI Runtime și validarea worker pool pe Windows rămân pentru o etapă viitoare.

- [104 — Remote Tunnel Gateway Session Adapter](104_REMOTE_TUNNEL_GATEWAY_SESSION_ADAPTER.md): server-side HELLO/HELLO_ACK/AUTH boundary and paired adapter interoperability.
- [129 — FLEditor Remote TCP FLT1 Client Bridge](129_FLEDITOR_REMOTE_TCP_FLT1_CLIENT_BRIDGE.md): bridge client între peer-urile TCP externe ale runtime-ului și mesajele FLT1, flow control și backpressure.
- [111 — Remote Tunnel Pinned Nonblocking TCP Connector](111_REMOTE_TUNNEL_PINNED_CONNECTOR.md): pinned numeric-address connection, failover, deadline and descriptor ownership.
- [66 — Event-driven Task Dispatch and Host Event Sources](66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md): roadmap pentru `task.spawnFor()`, surse generice de evenimente, politici serial/parallel, sockets native și browser/WASM.
- [218 — Task topic application events](218_TASK_TOPIC_APPLICATION_EVENTS.md): API-ul `task.topic` implementat; hardening pentru atomicitate registry/broker, close graceful, validare ASCII și race tests.
- [208 — WSS Graceful TLS Shutdown and Public Listener API](208_WSS_GRACEFUL_TLS_SHUTDOWN_AND_PUBLIC_LISTEN.md): TLS `close_notify` după WebSocket CLOSE și API public `wss.listen()`.

## Documente

- [01 — Decizii și contracte de design](01_DECISIONS.md): ce am agreat explicit și ce nu trebuie schimbat accidental.
- [02 — Roadmap și fazare](02_ROADMAP.md): milestones v1.0, v1.5, v2.0 și v2.5, livrabile și criterii de acceptare.
- [03 — Audit inițial al runtime-ului](03_RUNTIME_AUDIT.md): constatările tehnice din arhiva 57 și limitele arhitecturii actuale.
- [04 — Stadiul implementării](04_IMPLEMENTATION_STATUS.md): ce există în arhiva curentă, ce nu este încă implementat și următorul pas.
- [05 — Roadmap original](05_SOURCE_ROADMAP.md): copia planului inițial furnizat pentru Task Channels, păstrată pentru trasabilitate.
- [06 — Worker Pool Architecture Specification](06_WORKER_POOL_SPEC.md): inventarul ownership-ului curent și specificația arhitecturii worker pool v2.0 și criteriile de validare.
- [07 — Native Module Thread-Safety Audit](07_NATIVE_THREAD_SAFETY_AUDIT.md): auditul stării globale a modulelor native, limitele de ownership și politica de capabilități pentru pluginuri.
- [08 — External Dependency Concurrency Audit](08_EXTERNAL_DEPENDENCY_AUDIT.md): evaluarea documentației upstream și a modului concret de utilizare PCRE2, Lexbor și libcurl în FlatL.
- [09 — Cancellation Request and Worker Shutdown Specification](09_CANCELLATION_SHUTDOWN_SPEC.md): contractul request-only cancellation, cleanup deținut de worker, DRAIN/CANCEL și join.
- [10 — Native Synchronization and Invocation Gates](10_NATIVE_SYNC_GATES.md): mutex abstraction multiplatformă, gates per modul, integrarea policy în dispatcher și protecția DOM teardown.
- [11 — Scheduler Synchronization Foundation](11_SCHEDULER_SYNC_FOUNDATION.md): primitive multiplatformă și MPMC ready queue introduse în arhiva 299; arhiva 302 integrează coada în schedulerul cooperativ.
- [12 — Runtime Scheduler Mutex Integration](12_RUNTIME_SCHEDULER_MUTEX.md): integrarea `FlatMutex` în `FlatRuntime`, sincronizarea task registry/wait graph și ownership-ul dispatch; arhiva 302 completează integrarea ready queue și mutex-ul Channel; fără worker threads.
- [13 — Build Target Source Parity](13_BUILD_TARGET_PARITY.md): corecțiile de build pentru testul HTTP `pkg-config` fallback și completarea surselor comune lipsă din `Makefile.wasm`.
- [14 — Ready Queue Integration and Channel Mutex Conversion](14_READY_QUEUE_CHANNEL_MUTEX_INTEGRATION.md): integrarea cozii FIFO/MPMC în schedulerul cooperativ și înlocuirea spin gate-ului Channel cu `FlatMutex`.
- [15 — Request-only Cancellation Runtime](15_CANCELLATION_REQUEST_RUNTIME.md): API request-only, safe-point cleanup deținut de scheduler și limitele pre-worker.
- [16 — Runtime DRAIN/CANCEL State Machine](16_RUNTIME_SHUTDOWN_STATE_MACHINE.md): admission closure, DRAIN/CANCEL lifecycle, blocked-wait status și escaladare.
- [17 — Runtime Worker Pool](17_RUNTIME_WORKER_POOL.md): pthread worker creation, shared scheduler dispatch, idle condition wait, startup rollback, shutdown wakeup and join.
- [18 — Worker Task Wait and Channel Contention Audit](18_WORKER_TASK_WAIT_CHANNEL_AUDIT.md): executes nested `task.wait()` and contended Channel transactions under four real workers, repeated across independent runtime lifecycles.
- [19 — Worker Wait-Graph and Cancellation Audit](19_WORKER_WAIT_GRAPH_CANCELLATION_AUDIT.md): validates chain/cycle behavior, cancellation of a middle waiter, and cleanup of a cancelled Channel waiter under real workers.
- [20 — Termux Test Portability](20_TERMUX_TEST_PORTABILITY.md): fixes locale helper linkage, targets malformed SCHM data correctly, and makes scheduler/cancellation regressions less timing-sensitive on mobile systems.
- [21 — Worker HTTP and DOM Lifecycle Audit](21_WORKER_HTTP_DOM_LIFECYCLE_AUDIT.md): real concurrent libcurl requests and DOM VM lifecycle/cancellation under the worker pool; DOM remains serialized pending broader validation.
- [22 — Termux Worker-Test Failure Diagnostics](22_TERMUX_WORKER_FAILURE_DIAGNOSTICS.md): corrects stale task/channel capability expectations and makes `run_tests` include captured output when an exec command fails; six Termux-specific failures remain to be diagnosed on device.
- [23 — Shell Capture Diagnostics](23_SHELL_CAPTURE_DIAGNOSTICS.md): captures stderr from complete compound commands and retains the actual final output tail on POSIX and Windows.
- [24 — Worker Test Stage Diagnostics](24_WORKER_TEST_STAGE_DIAGNOSTICS.md): adds explicit markers before FlatL compilation, C harness compilation, and harness execution for the seven Termux worker-test failures; `port[4]` verifies markers survive nonzero exits.
- [25 — Signal-aware Test Process Status](25_SIGNAL_AWARE_TEST_PROCESS_STATUS.md): preserves POSIX signal termination separately from ordinary exit codes; `port[5]` validates the signal result.
- [26 — VM Guard Stack Scratch](26_VM_GUARD_STACK_SCRATCH.md): moves large `OP_GUARD` scratch arrays from the worker thread stack into heap-backed VM state.
- [27 — Worker Task Cleanup Race](27_WORKER_TASK_CLEANUP_RACE_AUDIT.md): verifies cleanup ownership against concurrent cancellation requests.
- [28 — Native Plugin Loading Race Audit](28_NATIVE_PLUGIN_LOADING_RACE_AUDIT.md): covers concurrent first-use plugin loading and capability freeze.
- [29 — Worker Startup Failure Injection](29_WORKER_STARTUP_FAILURE_INJECTION.md): deterministic partial worker creation and join-failure rollback coverage.
- [30 — Multi-Runtime Worker-Mode Ownership](30_MULTI_RUNTIME_WORKER_MODE_OWNERSHIP.md): validates process-wide worker-mode reference ownership across independent runtimes.
- [31 — FlatThread Join Ownership](31_FLAT_THREAD_JOIN_OWNERSHIP.md): serializes same-runtime join ownership and preserves native handles across join failures.
- [32 — Worker Multi-Graph Cancellation Stress](32_WORKER_MULTI_GRAPH_CANCELLATION_STRESS.md): exercises independent wait graphs and simultaneous cancellation.
- [33 — Worker Channel Shutdown Stress](33_WORKER_CHANNEL_SHUTDOWN_STRESS.md): covers Channel contention and shutdown cleanup.
- [34 — Worker DAG Cancellation Stress](34_WORKER_DAG_CANCELLATION_STRESS.md): covers converging wait-graph cancellation.
- [35 — Worker DAG Staged Cancellation](35_WORKER_DAG_STAGED_CANCELLATION.md): covers staged cancellation at RUNNING/WAITING safe points.
- [36 — Worker Seeded DAG Stress](36_WORKER_SEEDED_DAG_STRESS.md): covers reproducible seeded wait-graph topologies.
- [37 — Worker Mixed Shutdown Soak](37_WORKER_MIXED_SHUTDOWN_SOAK.md): exercises concurrent DRAIN/CANCEL escalation and repeated runtime cleanup.
- [38 — Worker Failure Isolation Soak](38_WORKER_FAILURE_ISOLATION_SOAK.md): checks task-local failure across repeated worker-runtime lifecycles.
- [39 — Emscripten Single-Thread Worker Gate](39_EMSCRIPTEN_SINGLE_THREAD_WORKER_GATE.md): validates the no-pthreads synchronization branch and clean worker-start rejection.
- [62 — Block-scoped Panic Any](62_BLOCK_SCOPED_PANIC_ANY.md): defines and validates `#panic.#target.any`, caller-chain precedence, explicit PANIC and child-task VM recovery.
- [63 — DOM Construction and Mutation API](63_DOM_MUTATION_API.md): extends the Lexbor-backed DOM module with node creation, tree mutations, attribute/data/property writes and explicit document ownership semantics.
- [64 — DOM DocumentFragment](64_DOM_DOCUMENT_FRAGMENT.md): adds `dom.createFrag(page)` for detached subtree construction and ordered fragment insertion.
- [40 — Windows FlatSync / FlatThread Audit](40_WINDOWS_FLAT_SYNC_AUDIT.md): audits SRWLOCK/condition-variable semantics and FlatThread create/join ownership; adds a portable FlatThread contract regression while keeping real Windows validation open.
- [55 — FGIR Native-Unit Storage Audit](55_FGIR_NATIVE_UNIT_STORAGE_AUDIT.md): audits the remaining fixed `FgirProgram.native_units[32]` table and selects an isolated dynamic outer-table conversion.
- [56 — FGIR Dynamic Native-Unit Storage](56_FGIR_DYNAMIC_NATIVE_UNIT_STORAGE.md): converts only the outer native-unit table to owned dynamic storage and preserves inline per-unit declarations.
- [60 — FGIR / dense în `.fl` (`&`, `@fb:pool` / `@fb:natives` / `@fb:slots`)](60_FB_DENSE_FL_OPCODE_SECTIONS.md): v1 pod + fallback, parse direct FGD11+, **v1b** compile (FGD37+), v2 T1 + VM; **fără `-Odense`**. Regresie: suite **`flc_fb_dense`** (`test/cases/flc_fb_dense/`, **40** cazuri). Apeluri: [62](62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md); matrice + pregătire v1b: [63](63_FGD31_DENSE_DIRECT_FGIR_FALLBACK_AUDIT.md); **fork decizie v1b (A vs B):** [64](64_FGD37_V1B_COMPILE_REPRESENTATION_FORK.md). Copie: `.cursor/plans/fb-dense-bytecode-fl-opcode-sections.plan.md`.
- [41 — VM Worker ASan/UBSan Regression](41_VM_WORKER_ASAN_REGRESSION.md): extends sanitizer validation to the multi-Channel worker/shutdown stress test and Emscripten single-thread rejection path; records the focused FLVM 1–55 sweep and remaining grouped-run timeout.
- [Native module thread capabilities](../doc_src/NATIVE_THREAD_CAPABILITIES.md): enum-ul de capabilități, declarația pluginurilor, fallback-ul conservator și enforcement-ul worker-mode.

- [61 — FLEditor WASM Task/Channel Runner](61_FLEDITOR_WASM_TASK_CHANNEL_RUNNER.md): wires the existing cooperative FlatRuntime task bridge into the browser WASM run API and adds runnable FLEditor examples for inventory transactions, rollback and task results.
- [67 — WebSocket Event Pipeline ASan/UBSan Validation](67_WEBSOCKET_EVENT_SANITIZER_VALIDATION.md): records repeated sanitizer coverage for socket event replay, WebSocket registry/transport, runtime event bridge and FlatL native sockets bridge, including the live-WebSocket capability boundary.

## Reguli pentru continuarea lucrului

- Testele automatizate se scriu exclusiv în framework-ul existent `bin/run_tests`, în structura `test/cases/`; nu se creează teste sau runner-e Python.

1. Citește acest director înainte de orice modificare majoră la Task Runtime.
2. Verifică sursele curente; documentele descriu intenția și constatările la momentul arhivei indicate, nu înlocuiesc auditul codului actual.
3. Păstrează API-urile și semantica marcate ca decizii agreate. Orice schimbare trebuie documentată aici.
4. Nu marca o fază completă doar pe baza build-ului: sunt necesare teste pozitive, negative, panic/cleanup și verificări de resurse.
5. Testele funcționale se integrează în `test/cases/` și se execută prin `bin/run_tests`.
6. Nu introduce Python-based tests sau runner separat.
7. Nu implementa worker threads înainte ca starea VM/executor/native runtime să fie izolată per execuție.

**Baseline inițial:** `flatL-main-251-task-runtime-foundation.zip`, derivată din `flatL-main(57).zip`.

**Ultima arhivă de networking:** arhiva 484 adaugă setările Networking persistente în FLEditor și configurarea WASM a simulatorului înainte de fiecare Run. Utilizatorul a confirmat anterior rebuild-ul WASM complet pentru UDP; integrarea nouă a setărilor trebuie verificată printr-un nou rebuild și test în browser.

**Ultimul checkpoint validat integral de utilizator:** arhiva 398 trece `make test` în Termux (1204/1204). Arhiva 399 adaugă motorul incremental HTTP Upgrade; așteaptă validarea utilizatorului pe Termux înainte de integrarea următoarei etape.

**Checkpoint archive 302:** queue publication/pop este integrat în runtime, cu `try_pop` nonblocking, eliminare FIFO a ID-urilor pentru WAITING/cancel și claim atomic sub `scheduler_mutex`. Channel folosește acum `FlatMutex`. `flvm[39]` validează accesul concurent la un Channel comun (8 thread-uri × 2.000 set/read), iar testele 037/039 trec sub ThreadSanitizer. Worker pool-ul este introdus în arhiva 305.


**Checkpoint archive 303:** request-only cancellation is published under `scheduler_mutex`; the scheduler cleans unowned requests and the current dispatch owner cleans RUNNING tasks after `flat_vm_step()` returns. `flvm[40]` verifies CREATED/RUNNABLE/WAITING/RUNNING, idempotency and terminal-result precedence.

**Checkpoint archive 304:** adds `flat_runtime_shutdown_request()`, lifecycle/status queries, DRAIN admission closure, CANCEL of all nonterminal tasks, blocked-DRAIN detection, and DRAIN-to-CANCEL escalation. `flvm[41]` verifies cooperative lifecycle behavior. Archive 305 subsequently adds the actual worker pool and join.


**Checkpoint archive 305:** `flat_runtime_workers_start()` creează pool-ul fix, iar `flat_runtime_workers_join()` cere lifecycle STOPPED. Worker turns folosesc schedulerul existent cu `schedule_active` ca numărător; apelul public `flat_runtime_schedule()` rămâne exclusiv și este respins cât timp pool-ul este activ. Native worker mode respinge UNSUPPORTED la dispatch; task/channel sunt SERIALIZED. Vezi `17_RUNTIME_WORKER_POOL.md`.



**Checkpoint archive 306:** `flvm[43]` runs the existing `027_channel_native` program through a four-worker runtime pool. It validates two child tasks contending for one Channel transaction, parent `task.wait()` completion, rejection of suspension while holding a transaction, DRAIN/join, and teardown. The complete lifecycle is repeated 20 times in one process and the same 20-run test passes under GCC ThreadSanitizer. This is a focused regression, not a general worker-mode thread-safety certification. See `18_WORKER_TASK_WAIT_CHANNEL_AUDIT.md`.


**Checkpoint archive 307:** `flvm[44]` verifies a four-task wait chain, cycle rejection, cancellation of a middle waiter (waking its dependent), and cancellation/cleanup of a task parked on Channel contention while its transaction owner is cancelled. `flvm[40-44]` passed individually; the dedicated test passed 100 consecutive plain runs and six GCC ThreadSanitizer runs. No runtime semantics changed. Full suite (1179 discovered), ASan/UBSan, Windows workers and actual Emscripten linking remain unvalidated. See `19_WORKER_WAIT_GRAPH_CANCELLATION_AUDIT.md`.


**Checkpoint archive 308:** fixes the four test cases reported failing by the user on Termux. `types[108]` now links `flat_locale.c`; `types[72]` inserts malformed data at the SCHM/JBMX boundary rather than corrupting BPAR; `flvm[38]` uses a DOM gate hold point for a stable RUNNING-state check; `flvm[40]` has a 30-second mobile-friendly deadline. All four focused tests pass on the available POSIX host; the exact Termux failures for `flvm[38]` and `[40]` still require confirmation with verbose output on device. No runtime behavior changed. See `20_TERMUX_TEST_PORTABILITY.md`.


## Worker HTTP/DOM checkpoint — archive 309

- [x] Exercise 32 real libcurl GET requests from 4 FlatRuntime workers against an ephemeral loopback server; assert response status/body and observe at least two in-flight requests (four observed).
- [x] Ensure the HTTP test bypasses `FLAT_HTTP_MOCK_FILE` and relies on worker-start manifest preflight for `flat_http_prepare()`.
- [x] Execute 48 independent DOM VM/document lifecycles under 4 workers with per-task content assertions.
- [x] Cancel a task while its DOM native invocation is blocked at the serialized module gate; verify safe-point cancellation, VM teardown, worker join and destruction.
- [x] Preserve `dom` as `PENDING_THREAD_SAFETY_VALIDATION` with effective `SERIALIZED` policy.
- [ ] Add plugin loading/preparation race tests under concurrent worker startup and post-start admission.
- [ ] Add deterministic worker creation failure injection for each partial-start rollback point.
- [ ] Validate Windows worker execution, final TSAN/ASan/UBSan matrix and actual Emscripten build.

**Archive 309 result:** `flvm[45]` and `[46]` pass; each dedicated test binary passed 10 consecutive executions. The HTTP loopback server observed four simultaneous connections. HTTP and DOM each passed 10/10 final GCC TSAN runs; HTTP ASan/UBSan passed, while DOM ASan/UBSan compilation exceeded the command limit. DOM remains serialized; no capability promotion is made. Every selected regression `flvm[38-46]` passed individually; the grouped run hit the execution limit. See `21_WORKER_HTTP_DOM_LIFECYCLE_AUDIT.md`.


**Checkpoint archive 310:** corrects stale assertions in `flvm[34-35]`: `task` and `channel` are `SERIALIZED`, not `UNSUPPORTED`. The exec-case runner now includes the captured output tail on unexpected exit, so Termux failures identify the failing stage. `flvm[34-35]` and the previously failing `[38]`, `[40]`, `[42]`, `[43]`, `[45]`, `[46]` pass individually on the available POSIX host. The six Termux-specific failures remain unverified pending the improved diagnostics from the device; no runtime behavior changed. See `22_TERMUX_WORKER_FAILURE_DIAGNOSTICS.md`.


**Checkpoint archive 311:** fixes shell-capture diagnostics left incomplete in archive 310. POSIX capture redirects stderr for the whole compound command, drains all output and retains the final 4095 bytes; Windows capture also retains the final bytes. New `port[2-3]` regressions validate early-stage stderr and large-output tail retention. All `flvm[34-46]` cases passed individually on the available POSIX host, but the full grouped invocation did not complete within the command limit. Termux confirmation is still required. See `23_SHELL_CAPTURE_DIAGNOSTICS.md`.


**Checkpoint archive 312:** `flvm[38]`, `[40]`, `[42]`, `[43]`, `[44]`, `[45]`, and `[46]` now emit explicit stderr markers before each command stage (FlatL compile, C harness build, harness execution). This is diagnostic-only: no runtime behavior changed. On the available POSIX host, `make all -j2`, `port[2-4]`, and all seven focused worker tests passed individually. The Termux rerun remains pending; the last stage marker should distinguish compilation from harness/runtime failure. See `24_WORKER_TEST_STAGE_DIAGNOSTICS.md`.


**Checkpoint archive 313:** the Termux output shows the seven failures reach `[stage:run-harness]` but emit no harness diagnostic. POSIX `pclose()` signal termination was being collapsed to exit code 1. The shell-capture API now returns negative signal numbers and the test runner reports `terminated by signal N`; this is diagnostic only and does not change runtime code. Termux rerun remains required. See `25_SIGNAL_AWARE_TEST_PROCESS_STATUS.md`.

- [31 — FlatThread Join Ownership Audit](31_FLAT_THREAD_JOIN_OWNERSHIP.md): contractul join pe POSIX/Windows, ownership exclusiv al join-ului per runtime și regresia pentru apelanți concurenți.
- [32 — Worker Multi-Graph Cancellation Stress](32_WORKER_MULTI_GRAPH_CANCELLATION_STRESS.md): stres cu grafuri independente, cereri simultane de anulare și DRAIN/cleanup în worker pool.

- [33 — Worker Channel / Shutdown Stress](33_WORKER_CHANNEL_SHUTDOWN_STRESS.md): four-Channel multi-writer transactions, concurrent waiter cancellation, DRAIN completion and post-join CANCEL cleanup.

- [34 — Worker DAG Cancellation Stress](34_WORKER_DAG_CANCELLATION_STRESS.md): converging wait-graph DAGs with deterministic topology variants and simultaneous cancellation.
- [35 — Worker DAG Staged Cancellation Stress](35_WORKER_DAG_STAGED_CANCELLATION.md): deeper fan-out/fan-in graphs with cancellation staged at RUNNING and WAITING states under real workers.

- [35 — Worker DAG Staged Cancellation Stress](35_WORKER_DAG_STAGED_CANCELLATION.md): deeper fan-out/fan-in graphs with cancellation staged at RUNNING and WAITING states under real workers.

- [36 — Worker Seeded DAG Stress](36_WORKER_SEEDED_DAG_STRESS.md): topologii DAG reproductibile cu seed fix, anulări concurente și verificarea cleanup-ului după DRAIN.

- [38 — Worker Failure Isolation and Lifecycle Soak](38_WORKER_FAILURE_ISOLATION_SOAK.md): 100 runtime lifecycle cycles per run, with task-local failures isolated from healthy workers and complete DRAIN/join/cleanup checks.

- [44 — Worker Lifecycle Sanitizer Sweep](44_WORKER_LIFECYCLE_SANITIZER_SWEEP.md): completed `flvm[1-55]` coverage in three groups and extends ASan/UBSan/TSAN validation across worker cancellation, mixed shutdown and failure-isolation harnesses.
- [45 — WASM API and Lifecycle Testing](45_WASM_API_LIFECYCLE_TESTING.md): Node.js headless coverage of the exported WASM C API, repeated execution lifecycle, and explicit `fs.mkdir()` setup before CSV reading.

**Checkpoint arhiva 335:** adaugă testarea headless a API-ului WASM și lifecycle-ului în Node.js, precum și un scenariu FlatL `fs.mkdir()` + `file` + `csv`; toate cele nouă teste Node.js trec cu artefactele WASM din snapshot. Rebuild-ul prin Emscripten SDK a fost ulterior confirmat de utilizator pe Termux în arhivele 336–339. Arhiva 334 confirmă PASS pentru toate cele 55 de cazuri `flvm` în trei invocări grupate și validare ASan/UBSan pentru testele worker selectate, plus TSAN pentru `flvm[52]`. O singură invocare completă `flvm[1-55]` și execuția workerilor pe Windows rămân porți deschise.

- [46 — WASM Node.js Test Runner Fix](46_WASM_NODE_RUNNER_FIX.md): separă `WASM_NODE` de selecția `NODE` a serverului FLEditor și repară invocarea testelor `.mjs`.
- [47 — WASM Limits, Recovery and Memory](47_WASM_LIMITS_RECOVERY_MEMORY.md): testează jump/step limits, panic recovery, creșterea memoriei WASM și consemnează working set-ul mare al compilării FGIR.

**Checkpoint arhiva 337:** extinde testele WASM în Node.js cu jump/step limits, panic recovery, creștere de memorie și 100 de execuții repetate; toate cele zece teste trec pe artefactele WASM arhivate. Snapshot-ul arhivat a măsurat 845 MB high-water. După rebuild pe Termux, utilizatorul a raportat 1,263,337,472 bytes, stabili după warm-up. Diferența dintre artefactele WASM este consemnată în planul 47; layout-ul fix `FgirProgram` rămâne cauza structurală investigată.

- [48 — FGIR Linker Peak Memory](48_FGIR_LINKER_PEAK_MEMORY.md): traces the three full-size FGIR allocations on the no-import WASM link path and removes redundant scratch programs without changing language limits.

**Checkpoint arhiva 338:** reduce peak-ul linkerului pentru programe fără importuri de la trei `FgirProgram` simultane la unul, iar pentru programe cu importuri reutilizează scratch-ul și elimină a treia structură. Utilizatorul a confirmat ulterior pe Termux că arhivele 339 și 338 trec testele WASM, iar FGIR dinamic din arhiva 339 reduce compile high-water la 42.729.472 bytes.

- [49 — FGIR Dynamic Storage](49_FGIR_DYNAMIC_STORAGE.md): dynamic capacity-managed FGIR block and instruction arrays, deep-clone ownership, lifecycle cleanup, and WASM memory regression coverage.
- [50 — FGIR Parser Storage Audit](50_FGIR_PARSER_STORAGE_AUDIT.md): confirms there is no separate AST, measures remaining fixed FGIR metadata, and selects dynamic outer schema storage as the next isolated change.
- [51 — FGIR Dynamic Schema Storage](51_FGIR_DYNAMIC_SCHEMA_STORAGE.md): dynamic capacity-managed outer schema declaration array, preserving inline schema fields and the 64-schema language limit.
- [54 — Native Test Harness Object Cache](54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md): reuses configuration-keyed FB/VM/platform object files across native C integration harnesses without reducing test coverage.
- [52 — FGIR Function Storage Audit](52_FGIR_FUNCTION_STORAGE_AUDIT.md): audits the remaining fixed function metadata table, confirms inline-only function records and safe value-copy semantics, and documents parser `def`-sugar pointer invalidation risks before dynamic conversion.

**Checkpoint archive 342:** audit-only follow-up after the user's complete archive 341 validation (1,156/1,156 native tests; WASM API and aggregate WASM suite passed with 42,729,472-byte compile high-water). Measures the fixed function table at 1,008,640 bytes and identifies parser/linker reserve points. No C/runtime changes. See `plans/52_FGIR_FUNCTION_STORAGE_AUDIT.md`.
- [57 — FGIR Export Storage Audit](57_FGIR_EXPORT_STORAGE_AUDIT.md): measures and audits the fixed 256-entry export manifest, its `.fmod` consumption boundary, and the isolated dynamic-storage conversion.
- [58 — FGIR Dynamic Export Storage](58_FGIR_DYNAMIC_EXPORT_STORAGE.md): converts the fixed export manifest to owned geometric storage while preserving `.fmod` behavior and the 256-symbol limit.
- [59 — FGIR Optional-Native Storage Audit](59_FGIR_OPTIONAL_NATIVE_STORAGE_AUDIT.md): audits the remaining fixed FGIR optional-native union, its relationship to per-unit declarations and the separate bytecode FNAT manifest, and selects an isolated dynamic conversion.

- [70 — WebSocket Server Registry Lifecycle](70_WEBSOCKET_SERVER_REGISTRY_LIFECYCLE.md): ownership, active-operation tracking, interruptible close and deterministic teardown for native WebSocket listeners and peers.
- [71 — Runtime I/O Reactor and Event Wakeup](71_RUNTIME_IO_REACTOR_AND_EVENT_WAKEUP.md): portable readiness reactor, cross-thread wakeup, scheduler event publication wake semantics, and the planned bridge into the WebSocket server transport.

- [72 — Runtime-owned WebSocket Server](72_RUNTIME_OWNED_WEBSOCKET_SERVER.md): runtime ownership of the native server registry and host API boundary.
- [73 — Runtime I/O Service Thread](73_RUNTIME_IO_SERVICE_THREAD.md): single owner thread above the portable readiness reactor.
- [74 — Runtime WebSocket Nonblocking Accept](74_RUNTIME_WS_NONBLOCKING_ACCEPT.md): listener readiness registration, runtime-owned asynchronous accept, and bounded accepted-peer queue.

- [75 — Runtime WebSocket Incremental HTTP Upgrade](75_RUNTIME_WS_INCREMENTAL_UPGRADE.md): transport-level nonblocking HTTP Upgrade state machine, bounded incremental parsing and partial 101 response writes; next step is FlatIoService peer-readiness integration.
- [76 — Runtime WebSocket Incremental Frames](76_RUNTIME_WS_INCREMENTAL_FRAMES.md): socket-independent incremental RFC 6455 decoder, exact consumed-byte reporting, fragmentation and control-frame event validation; next step is runtime peer/read-queue integration.
- [54 — Native Test Harness Object Cache](54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md): shared configuration-keyed native runtime objects for C integration harnesses; archive 403 extends cache coverage to the five runtime/WebSocket cases that had bypassed it.

- [84 — TCP/UDP Ownership Audit and UDP Resolver Fallback](84_TCP_UDP_OWNERSHIP_AUDIT_AND_UDP_FALLBACK.md): records the transport ownership/lock-order review and the UDP hostname fallback error-reporting fix from archive 460.

- [89 — I/O Reactor Readiness-Batch Fairness](89_IO_REACTOR_READINESS_BATCH_FAIRNESS.md): round-robin readiness scan cursor when more descriptors are ready than the caller's event capacity.

## Networking — latest checkpoints and next initiative

- [89 — I/O Reactor Readiness-Batch Fairness](89_IO_REACTOR_READINESS_BATCH_FAIRNESS.md): descriptor-identity round-robin scanning when more registrations are ready than one event batch can return.
- [90 — FLEditor WASM Virtual Sockets and Optional Tunnel](90_FLEDITOR_TCP_UDP_BROWSER_TUNNEL.md): browser-only in-memory TCP/UDP simulator first; optional remote WebSocket tunnel later. No standalone gateway is required for FLEditor use.
- [91 — FlatRuntime Socket Backend Contract](91_SOCKET_BACKEND_CONTRACT.md): stable FlatL socket API, native backend, WASM virtual backend, event ownership and optional remote tunnel boundary.
- [92 — Optional Remote Tunnel Session and Channel Lifecycle](92_TUNNEL_SESSION_AND_CHANNEL_LIFECYCLE.md): retained FLT1/HELLO/AUTH groundwork for optional remote relay only; not needed by the local simulator.
- [93 — WASM Virtual Network Core](93_WASM_VIRTUAL_NETWORK_CORE.md): in-memory virtual UDP endpoint routing, bounded datagram queues, wildcard/ephemeral binds, backpressure and C tests.
- [94 — Runtime Virtual UDP Adapter](94_RUNTIME_VIRTUAL_UDP_ADAPTER.md): runtime-owned source IDs and standard receive-event publication for multiple runtimes sharing one virtual network.
- [95 — FlatL Virtual UDP End-to-End](95_FLATL_VIRTUAL_UDP_E2E.md): real FlatL request/reply using the virtual runtime UDP bridge, `task.spawnFor` and Channel.
- [96 — Virtual TCP Transport Core](96_VIRTUAL_TCP_TRANSPORT_CORE.md): in-memory TCP listeners, paired peers, ordered stream buffers, backpressure, half-close and core tests.
- [97 — Runtime Virtual TCP Adapter](97_RUNTIME_VIRTUAL_TCP_ADAPTER.md): FlatRuntime TCP source IDs, standard event publication, WAIT-backpressure recovery and WASM task-bridge selection.
- [98 — FlatL Virtual TCP End-to-End](98_FLATL_VIRTUAL_TCP_E2E.md): runnable FlatL TCP echo example, arbitrary stream chunk accumulation, `task.spawnFor`, and bidirectional half-close.
- [99 — Virtual TCP Multi-client Lifecycle Hardening](99_VIRTUAL_TCP_MULTI_CLIENT_LIFECYCLE_HARDENING.md): multi-client stream isolation, accepted-peer survival, bounded stopped-listener history and listener handle reclamation.
- [Tunnel Gateway Protocol](../doc_src/TUNNEL_GATEWAY_PROTOCOL.md): version-1 `FLT1` binary frame layout, assigned frame IDs, strict codec boundary and security/session work still pending.

**Archive 469:** `flvm#140` exercises 70 simultaneously readable runtime UDP sockets across the I/O service's 64-event batch boundary. `flvm[134-140]` passes on the current POSIX workspace. Termux and Windows/Winsock validation remain open.


**Archive 472:** introduces the C-only `FLT1` protocol frame codec and `flvm#141`. It is retained as optional remote-relay groundwork; it is not needed by the offline simulator.


**Architecture correction (archive 474):** the original standalone-gateway-first plan is superseded. FLEditor users must be able to run virtual sockets with only a browser. The in-memory virtual network is the primary WASM backend; a remote WebSocket relay is optional. See plans 90–93.


**Archive 475:** adds an additive FlatRuntime virtual UDP adapter and `flvm#144`, verifying event delivery between two runtimes sharing one in-memory network. Existing native UDP and WASM bridge selection are unchanged.

**Archive 478:** adds the `FLAT_RUNTIME_DISABLE_UDP` guard around virtual UDP teardown, fixing the minimal runtime test link without changing enabled UDP behavior.

**Archive 479:** uses the complete supplied branch snapshot and adds the virtual UDP adapter/network sources to the real `Makefile.wasm` source graph. The user confirmed the full Termux rebuild, including WASM, succeeds and all 145 registered `flvm` tests pass.

**Archive 480:** adds the transport-only virtual TCP listener/peer model to `FlatVirtualNet`, including ordered byte streams, bounded queues, partial reads, write-half shutdown, EOF, abortive close and readiness callbacks. `flvm#146` covers core semantics. Runtime TCP adapter and FlatL/WASM bridge integration remain next.


**Archive 482:** adds `flvm#148` and a runnable FLEditor virtual TCP echo example. It validates the existing `sockets.tcp*` language API, multiple stream writes, chunk accumulation and EOF/half-close in both directions. A fresh Termux WASM rebuild and browser run remain to be confirmed.

**Archive 483:** hardens virtual TCP for 24 simultaneous clients and repeated listener creation/stop. Stopped listener objects are now freed and handle capacity reclaimed; a fixed 64-ID history preserves recent stopped-state diagnostics without unbounded tombstone growth. `flvm#149`, the focused regression group, ASan/UBSan/leak checks, native build, docs and FLEditor example smoke test pass. FLEditor Networking Settings remain the next UI phase.

**Archive 481:** integrates `FlatRuntimeVirtualTcp` with the existing TCP task bridge. Two runtimes sharing one `FlatVirtualNet` exchange TCP stream data and lifecycle events; `flvm#147` checks connection/open events, embedded-NUL stream bytes, 256-event WAIT backpressure recovery, half-close, reverse-direction traffic and teardown. Native TCP remains unchanged. The WASM source graph includes the adapter, but a fresh Termux Emscripten build and FlatL/FLEditor TCP E2E are still pending.

- [100 — FLEditor Virtual Network Settings](100_FLEDITOR_VIRTUAL_NETWORK_SETTINGS.md): adds persistent simulator/TCP/UDP toggles and bounded resource controls to FLEditor Settings, applied before each WASM run.

- [100 — FLEditor Virtual Network Settings](100_FLEDITOR_VIRTUAL_NETWORK_SETTINGS.md): persistent TCP/UDP simulator controls, WASM configuration and live resource statistics.
- [101 — Remote Tunnel Operations and Lifecycle](101_REMOTE_TUNNEL_OPERATIONS_AND_LIFECYCLE.md): operational contract for FLEditor Connect/Disconnect, relay service start/stop, configuration, authentication, reconnect, shutdown and troubleshooting.


**Archive 486:** adds `doc_src/REMOTE_TUNNEL_OPERATIONS.md` and plan 101. The guide documents the future hosted/self-hosted workflow, client Connect/Disconnect, relay service lifecycle, configuration responsibilities, security, reconnect and troubleshooting. It clearly states that only FLT1 framing and session primitives exist today; there is no runnable tunnel client/relay, CLI or FLEditor tunnel control yet.
- [102 — Remote Tunnel operation payload schemas](102_REMOTE_TUNNEL_OPERATION_PAYLOADS.md): FLT1 v1 control/TCP/UDP message payload contract and codec validation.

- [103 — Remote Tunnel WebSocket/FLT1 Client Adapter](103_REMOTE_TUNNEL_WEBSOCKET_ADAPTER.md): transport-independent binary WebSocket message adapter, HELLO/HELLO_ACK/AUTH/AUTH_OK client state machine, heartbeat and lifecycle validation.

- [105 — Native Remote Tunnel WebSocket Binding](105_REMOTE_TUNNEL_NATIVE_WEBSOCKET_BINDING.md): native client and upgraded gateway-peer wrappers around the existing WebSocket transports.
- [106 — Remote Tunnel Browser WebSocket Binding](106_REMOTE_TUNNEL_BROWSER_WEBSOCKET_BINDING.md): browser WebSocket event-client binding to the FLT1 client adapter, serialized event pumping and credential lifecycle.

- [107 — Native Remote Tunnel Relay Peer Manager](107_REMOTE_TUNNEL_RELAY_PEER_MANAGER.md): bounded native WebSocket listener, incremental upgrades, peer IDs, authentication callback routing, multi-peer polling and deterministic shutdown.
- [108 — Remote Tunnel Relay Outbound Queues and Backpressure](108_REMOTE_TUNNEL_RELAY_OUTBOUND_QUEUES.md): bounded per-peer/aggregate output queues, nonblocking partial writes, retryable backpressure and deterministic queue cleanup.

- [109 — Remote Tunnel Destination Authorization](109_REMOTE_TUNNEL_DESTINATION_AUTHORIZATION.md): exact hostname and port allowlists, IP-range classification, DNS-rebinding boundary and the authenticated relay TCP_OPEN authorization gate.


- [110 — Remote Tunnel asynchronous DNS resolver](110_REMOTE_TUNNEL_ASYNC_DNS_RESOLVER.md): bounded native DNS worker queue, policy validation of every numeric result, caller-thread completion polling and paired FLEditor TCP server/client example.

- [112 — FLEditor Cooperative Execution Stop](112_FLEDITOR_EXECUTION_STOP.md): Run/Stop UI, guarded WASM cancellation request and scheduler-owned task cleanup.

- [113 — FLEditor WASM Tasks and Cancellation Cleanup](113_FLEDITOR_WASM_TASKS_AND_CANCEL_CLEANUP.md): cooperative event subscriptions, Stop cleanup and imported subroutine return semantics.
- [112 — Remote Tunnel TCP_OPEN Orchestration](112_REMOTE_TUNNEL_TCP_OPEN_ORCHESTRATION.md): connects authenticated TCP_OPEN requests to bounded async DNS and pinned nonblocking connect, retaining per-peer/channel lifecycle through close.

- [113 — Remote Tunnel TCP Forwarder](113_REMOTE_TUNNEL_TCP_FORWARDER.md): bounded bidirectional TCP stream queues, partial writes, callback backpressure and half-close lifecycle.

- [114 — Remote Tunnel TCP bridge](114_REMOTE_TUNNEL_TCP_BRIDGE.md): composes TCP_OPEN orchestration and bounded bidirectional forwarding behind one relay-loop adapter.

- [115 — Remote Tunnel relay control queue reservation](115_REMOTE_TUNNEL_RELAY_CONTROL_RESERVATION.md)

- [116 — Remote Tunnel relay inbound backpressure](116_REMOTE_TUNNEL_RELAY_INBOUND_BACKPRESSURE.md): lossless pause/retry of complete inbound WebSocket messages while the TCP bridge is backpressured.

- [117 — Remote Tunnel TCP WINDOW_UPDATE flow control](117_REMOTE_TUNNEL_TCP_WINDOW_FLOW_CONTROL.md): enforces bounded per-channel TCP byte credit in both directions using the existing FLT1 `WINDOW_UPDATE` operation.
- [118 — Remote Tunnel session-aggregate TCP flow control](118_REMOTE_TUNNEL_SESSION_AGGREGATE_FLOW_CONTROL.md): adds per-peer aggregate credit using `WINDOW_UPDATE` with `channel_id=0`, shared across that peer’s TCP channels.

- [119 — Remote Tunnel TCP_LISTEN / ACCEPT channels](119_REMOTE_TUNNEL_TCP_LISTEN_ACCEPT.md): authorized native TCP listeners, bounded nonblocking accept, relay-assigned channels, and forwarding through the existing TCP bridge.

- [120 — Remote Tunnel UDP forwarding](120_REMOTE_TUNNEL_UDP_FORWARDING.md): bounded UDP_BIND/UDP_DATAGRAM forwarding, destination policy, per-peer quotas and lossless retry under outbound backpressure.

- [121 — Remote Tunnel UDP DNS resolution and destination pinning](121_REMOTE_TUNNEL_UDP_DNS_RESOLUTION_AND_PINNING.md): bounded asynchronous datagram DNS, exact host/IP policy checks, per-channel numeric destination pinning and FIFO retry while resolution is pending.

- [122 — Standalone Remote Tunnel relay service](122_REMOTE_TUNNEL_STANDALONE_RELAY_SERVICE.md): independent POSIX `flat-tunnel-relay` process, strict config and graceful lifecycle.
- [123 — Remote Tunnel tenant authentication and destination isolation](123_REMOTE_TUNNEL_TENANT_ISOLATION.md): identity-aware peer authentication, distinct tenant tokens, exact host/port-pair authorization and bounded per-tenant peer admission.

- [124 — Remote Tunnel Runtime Security Management](124_REMOTE_TUNNEL_RUNTIME_SECURITY_MANAGEMENT.md): validated SIGHUP security-policy reload, token/tenant rule rotation and revocation, forced peer reauthentication, and sanitized audit events.

- [125 — Remote Tunnel Relay Health, Metrics & Operations](125_REMOTE_TUNNEL_RELAY_HEALTH_METRICS.md): optional loopback-only admin listener, health/readiness and Prometheus metrics, with explicit metric and shutdown boundaries.


## Archive 516 — FLEditor Remote Tunnel endpoint profile

Archive 516 adds the Remote Tunnel endpoint profile to Settings → Networking.
The profile is distinct from the existing browser-local Virtual Network
Simulator and supports `ws`/`wss`, a separate host/IP field (DNS, IPv4 and
IPv6), a separate port, connection timeout, maximum frame size, URL preview
and Copy URL. The authentication token is held in `sessionStorage` for the
current browser tab and is not written into the persisted endpoint profile.

This archive deliberately does not report a connected state or expose a fake
Connect button. Inspection showed that `FlatTunnelWsBrowserClient` requires a
`FlatRuntime` that outlives the client, while FLEditor currently creates and
destroys a runtime for each one-shot `flat_runtime_run_scheduled()` call. The
next step must define a module-lifetime runtime/client owner (or an equivalent
explicit runtime service), then wire Connect/Disconnect, HELLO/AUTH, event
polling, status and reconnect behavior. Local simulator TCP/UDP remains
independent and must continue to work when the remote profile is empty or the
relay is offline.

Validation in this archive: `make fleditor-networking-smoke` and
`make fleditor-theme-smoke` pass; host/IP URL tests cover `127.0.0.1`, DNS,
`::1`, bracketed IPv6 and invalid endpoint inputs.

- [102 — FLEditor Independent TCP/UDP Transport Policy](102_FLEDITOR_INDEPENDENT_TRANSPORT_POLICY.md): independent local/remote transports, per-protocol exact route rules, default transport and open-time fallback semantics.

- [128 — FLEditor Remote TCP runtime peers](128_FLEDITOR_REMOTE_TCP_RUNTIME_PEERS.md): transport-neutral external TCP peer lifecycle, async open, event delivery and lossless receive backpressure handoff.

- [130 — FLEditor Remote TCP WASM bridge integration](130_FLEDITOR_REMOTE_TCP_WASM_BRIDGE_INTEGRATION.md): attaches the FLT1 TCP client bridge to each program runtime, dispatches authenticated channel messages, and applies persisted Host/Port routing plus fallback policy while keeping the WebSocket session and local simulator independent.

- [133 — FLEditor Remote UDP WASM bridge](133_FLEDITOR_REMOTE_UDP_WASM_BRIDGE.md)

- [134 — Remote Tunnel WASM UDP client robustness](134_REMOTE_TUNNEL_WASM_UDP_CLIENT_ROBUSTNESS.md): validates positive event-publication success codes, outbound backpressure retry, empty/burst datagram boundaries, inbound event-queue saturation, close and transport-loss cleanup.

- [135 — Remote Tunnel UDP channel multiplexing and isolation](135_REMOTE_TUNNEL_UDP_CHANNEL_MULTIPLEXING.md): isolates simultaneous UDP socket channels, enforces channel limits, purges queued datagrams on per-socket close, ignores late closed-channel traffic, and adds a two-socket WASM E2E case.

- [136 — Remote Tunnel UDP functional stress coverage](136_REMOTE_TUNNEL_UDP_FUNCTIONAL_STRESS.md): deterministic eight-socket, 512-datagram-per-direction functional stress with ordering, integrity, isolation and partial-close checks; performance benchmarks remain separate.

- [137 — Remote Tunnel UDP reconnection and channel rebinding](137_REMOTE_TUNNEL_UDP_RECONNECTION.md): invalidates old channels on transport loss, keeps virtual UDP sockets alive, and lazily binds fresh FLT1 channels after re-authentication without replaying stale datagrams.

- [138 — Remote Tunnel UDP native adapter performance baseline](138_REMOTE_TUNNEL_UDP_PERFORMANCE_BASELINE.md): informational native throughput measurements across 1/2/4/8 sockets and 16/256/1200-byte payloads, with setup excluded and no machine-dependent thresholds.

- [139 — Remote Tunnel UDP end-to-end performance](139_REMOTE_TUNNEL_UDP_E2E_PERFORMANCE.md): informational five-sample latency baseline for one- and two-socket FlatL UDP request/reply runs through the actual WASM bridge, WebSocket and FLT1 relay.

- [140 — Sync Module Architecture](140_SYNC_MODULE_ARCHITECTURE.md): records the hybrid cooperative/native-worker execution model, task/VCX/Channel ownership, scheduler-aware synchronization contract, and staged Mutex/WaitGroup/Once/Atomic design before public primitive implementation.
- [141 — Sync Module: phased public API and implementation plan](141_SYNC_PHASED_IMPLEMENTATION_PLAN.md): Phase I API and stages for Mutex (`mx`), Named Locks (`nl`), Resource Locks (`rl`), task-ID WaitGroup (`wg`), Once (`oc`) and Atomic (`at`); Phase II defers Read/Write Lock (`rw`) and Barrier (`br`).
- [142 — Scheduler-aware Mutex implementation](142_SYNC_MUTEX_IMPLEMENTATION.md): Step 1 implementation details, runtime-owned handles, FIFO task handoff, poison recovery, task references and validation.
- [143 — Runtime-wide Named Locks implementation](143_SYNC_NAMED_LOCKS_IMPLEMENTATION.md): Step 2 implementation details for name-based runtime registry, FIFO handoff, try-lock, owner cleanup and validation.
- [144 — Runtime-owned Resource Locks](144_SYNC_RESOURCE_LOCKS_IMPLEMENTATION.md): Step 3 implementation details for atomic namespace/key sets, conflict-aware FIFO, partial unlock, typed keys, lifecycle cleanup and validation.
- [145 — Sync WaitGroup implementation](145_SYNC_WAIT_GROUP_IMPLEMENTATION.md): Step 4 task-ID registration, terminal accounting, concurrent waiters and scheduler integration.
- [146 — Sync Once implementation](146_SYNC_ONCE_IMPLEMENTATION.md): Step 5 one-time block initialization and native-to-VM continuation.
- [147 — Sync Atomic implementation](147_SYNC_ATOMIC_IMPLEMENTATION.md): Step 6 signed 64-bit runtime-owned atomic values, sequential consistency, checked addition and worker-pool validation.


- [150 — Sync Phase II: Read/Write Lock and Barrier design](150_SYNC_PHASE_II_RWLOCK_BARRIER_DESIGN.md): approved `rw`/`br` APIs, reader batching/writer fairness, abandoned-writer poisoning, fixed task-ID Barrier cohorts, `brGen`/`brState` probes and permanent broken-barrier behavior.
- [151 — In-Process Task Message Queues](151_IN_PROCESS_MESSAGE_QUEUES_DESIGN.md): approved V1 design for bounded FIFO producer/consumer queues, scheduler-aware backpressure, ACK/NACK, `NO_REPLY` recovery (`mq.getNRs`, `mq.getById`), producer send-locking and runtime-owned handle lifetime; implementation pending.
- [152 — UIWeb multi-window WebView runtime and FlatL event bridge](152_UIWEB_DESIGN.md): confirmed architecture for a special logical FlatL UI Task, one UI runtime with numeric `windowId` handles, explicit `uiweb.evaljs(windowId, js)`, user-owned HTML/CSS/JavaScript, and `task.spawnFor()` event delivery. FLEditor/WASM requests separate browser popup windows, uses per-window `MessageChannel`, and presents one grouped authorization modal with an **Open all windows** action. Native and WASM share the FlatL API while using platform-appropriate UI event-loop dispatch. Archives 680–685 implement the browser host, WASM event ingress, FlatL API bridge, `task.spawnUi()` and presentation modes. Archives 686–690 add the optional Windows adapter foundation, per-window `flat_emit` binding, and shared runtime event ingress dispatched on scheduler threads. The default native build remains stub-only; Windows build/link integration and real WebView2 validation are still pending.

- [173 — EXS Sync Parallel Processing](173_EXS_SYNC_PARALLEL_PROCESSING.md): first user-facing `exs_sync` example, demonstrating Task fan-out, Atomic aggregation and WaitGroup join through the public CLI.

- [157 — Runtime-wide Graceful Task Termination](157_RUNTIME_WIDE_GRACEFUL_TASK_TERMINATION.md): FLEditor Stop uses cooperative runtime-wide cancellation, closes UIWeb and cancels event subscriptions/queued deliveries before waiting for scheduler-owned task cleanup.

- [179 — Native HTTP Cooperative Cancellation](./179_NATIVE_HTTP_COOPERATIVE_CANCELLATION.md)

- [171 — TLS Runtime Listener Policy Ownership](171_TLS_RUNTIME_LISTENER_POLICY_OWNERSHIP.md): stage 722 adds an opaque, atomically installed listener policy with explicit transfer-on-success and exactly-once release semantics; TLS handshake/data-path integration remains pending.

- [172 — TLS Explicit Handler Handshake Contract](172_TLS_EXPLICIT_HANDLER_HANDSHAKE_CONTRACT.md)

- [177 — TLS Server Handshake I/O Pump](177_TLS_SERVER_HANDSHAKE_IO_PUMP.md)
- [198 — Sync Atomic Swap API naming](198_SYNC_ATOMIC_SWAP_NAMING.md): replaces the verbose public `atExchange` / `atCompareExchange` names with `atSwap` / `atSwapIf`, preserving atomic semantics and adding explicit return-value assertions.
- [199 — TLS Client Runtime Readiness Review](199_TLS_CLIENT_RUNTIME_READINESS_REVIEW.md): audits the completed public `tls.connect()` lifecycle, certificate verification, ownership, cancellation, deadlines, close-notify and TCP compatibility; fixes standalone TLS test linking and records platform validation boundaries.

- [206 — WSS Registry TLS Handshake Integration](206_WSS_REGISTRY_TLS_HANDSHAKE_INTEGRATION.md): listener-owned cloned TLS policy, per-peer TLS stream ownership, readiness-driven handshake and encrypted HTTP Upgrade response flush; public `wss.listen()` remains deferred until post-upgrade frame I/O is integrated.

- [207 — WSS Post-Upgrade TLS Reactor I/O](207_WSS_POST_UPGRADE_TLS_REACTOR_IO.md): continues ciphertext feed/pump/drain after HTTP Upgrade, serializes TLS stream access, routes queued WebSocket frames through TLS, and preserves WRITE readiness while encrypted output remains pending.

- [208 — WSS Graceful TLS Shutdown and Public Listen](208_WSS_GRACEFUL_TLS_SHUTDOWN_AND_PUBLIC_LISTEN.md): completes local TLS `close_notify` after WebSocket CLOSE and exposes the public native `wss.listen()` listener API.
- [209 — WSS Public API End-to-End Audit](209_WSS_PUBLIC_API_END_TO_END_AUDIT.md): verifies the public FlatL WSS server against simultaneous OpenSSL clients, including TEXT/BINARY, PING/PONG, both close directions and failed-handshake cleanup.

- [210 — Native WSS Client Transport](210_NATIVE_WSS_CLIENT_TRANSPORT.md): adds an OpenSSL-backed native `wss.connect()` transport independent of libcurl WebSocket protocol support, preserving certificate/hostname verification and the existing FlatL socket event lifecycle.

- [211 — Native WSS Client Deadlines and Robustness](211_NATIVE_WSS_CLIENT_DEADLINES_AND_ROBUSTNESS.md): converts the native WSS client to nonblocking TLS I/O with monotonic deadlines, validates timeout and verification failures, and exercises automatic client PONG handling.

- [212 — Native WSS Client Message and Close Lifecycle Hardening](212_NATIVE_WSS_CLIENT_MESSAGE_AND_CLOSE_LIFECYCLE.md): assembles fragmented TEXT/BINARY messages with interleaved control frames, bounds aggregate message size, echoes CLOSE payloads unchanged and avoids duplicate CLOSE during TLS cleanup.

- [213 — Native WSS Client Shutdown Lifecycle](213_NATIVE_WSS_CLIENT_SHUTDOWN_LIFECYCLE.md): makes the client TLS `close_notify` exchange nonblocking and bounded by the close timeout, uses the requested timeout for the WebSocket CLOSE write, and validates idle-peer cleanup.

- [214 — Native WSS Runtime Ownership and Shutdown](214_NATIVE_WSS_RUNTIME_OWNERSHIP_AND_SHUTDOWN.md): closes remaining runtime-owned WS/WSS clients during CANCEL and common run teardown, joins reader threads outside the registry lock, and verifies three simultaneously open WSS clients are closed automatically.

- [215 — JWT Crypto Provider Boundary and RSA Backend Preparation](215_JWT_CRYPTO_BACKEND.md): isolates JWT signing and verification behind a shared Native/WASM provider; vendors TF-PSA-Crypto 1.3.0 directly (without TLS/X.509), integrates RSA PKCS#1 v1.5 for RS256/384/512, and adds platform CSPRNG adapters. Native validation is complete; Emscripten runtime validation remains the next gate.
- [216 — JWT Registered Claims Validation Hardening](216_JWT_CLAIMS_HARDENING.md): validates NumericDate and registered claims strictly, with bounded leeway, expected issuer/audience/subject policies and required-claim handling.
- [217 — WASM Single-Thread Sync Test Build Isolation](217_WASM_SYNC_TEST_BUILD_FIX.md): isolates host-compiler synchronization-shim tests from JWT and TF-PSA-Crypto build dependencies, and removes an unused WebSocket link dependency from the runtime lifecycle test.
- [219 — JWT HMAC Algorithm Conformance](219_JWT_HMAC_CONFORMANCE.md): adds fixed HS256/384/512 known-answer tokens, exact minimum-key checks, long-key pre-hashing coverage, and VM/Native parity validation.

- [220 — Task subscription wait primitives](220_TASK_SUBSCRIPTION_WAITS.md): API and implementation plan for cooperative waitForStarted/Completed/All/Idle.
- [221 — DBSL IndexedDB project storage](221_DBSL_INDEXEDDB_PROJECT_STORAGE.md): mixed project/IndexedDB file storage, backend-aware file operations, Project Explorer indicators and recursive deletion, portable project import/export, and separation of project databases from persistent `:mem:name` databases (Archive 823 planning).


## FLEditor storage recovery follow-up

- [Stage832 — FLEditor Storage Recovery dialog](stage832-fleditor-storage-recovery-dialog.md): replaces browser prompts with an in-editor orphan inspector, editable restore destination and export filename, and explicit restore/delete confirmations.

- [Stage833 — FLEditor orphan restore rollback integrity](stage833-fleditor-orphan-restore-rollback.md): restores the exact project files, IndexedDB path index, parent-directory list and editor cache state when orphan restoration or final project persistence fails.

- [Stage834 — FLEditor concurrent Storage Recovery mutations](stage834-fleditor-concurrent-storage-recovery.md): adds race regressions for simultaneous orphan restores, restore/delete in both transaction orders, and duplicate deletes using serialized readwrite transactions in the IndexedDB test double.

- [Stage835 — DBSL SQLite database assets in FLEditor IndexedDB](stage835-dbsl-indexeddb-database-assets.md): adds explicit `kind: "sqlite"` metadata and database-specific IndexedDB create/list/read/write operations, preserving kind and identity through rename, copy, and orphan restore without inferring from extensions.

- [Stage836 — DBSL WASM SQLite runtime lifecycle bridge](stage836-dbsl-wasm-runtime-lifecycle.md): loads explicit SQLite project assets into a private synchronous WASM workspace before runs and persists database files back to IndexedDB at runtime boundaries, excluding SQLite payloads from generic Base64/MEMFS snapshots.

- [Stage837 — DBSL SQLite-aware project operations and portable archives](stage837-dbsl-sqlite-project-operations.md): adds database-aware rename/copy/delete, real-byte download and ZIP export, explicit SQLite import, and version-2 archive metadata while retaining version-1 compatibility and never classifying by extension.

- [Stage838 — DBSL WASM filesystem overlay for SQLite project assets](stage838-dbsl-wasm-filesystem-overlay.md): makes explicitly tagged databases visible to `fs.exists`, `fs.isFile`, `fs.listDir`, and safe `fs.remove` during a WASM run, then reconciles removed assets at the runtime boundary.

- [Stage839 — DBSL and `file.*` handle interoperability](stage839-dbsl-file-handle-interoperability.md): routes explicitly tagged SQLite assets through the private workspace for `file.*` operations and adds exclusive leases against concurrent DBSL connections or other file handles.

- [Stage840 — Project Explorer Runtime Coordination](stage840-project-explorer-runtime-coordination.md)

- [Stage841 — SQLite Workspace Atomic Persistence](stage841-sqlite-workspace-atomic-persistence.md): commits all SQLite workspace writes, creates and removals in one IndexedDB transaction, preserving prior payloads on failure.
- [Stage842 — SQLite Project Storage Recovery and Consistency](stage842-sqlite-project-storage-recovery.md): journals SQLite metadata/payload commits atomically and reconciles the separate FLEditor project index after interrupted persistence.
- [Stage843 — Native DBSl documentation and runnable examples](stage843-dbsl-documentation-and-examples.md): registers the Native dbsl reference page, documents all eight APIs, and adds runnable Native and FLEditor SQLite examples.

- [Stage845 — DBSL named in-memory SQLite path isolation](stage845-dbsl-named-memory-isolation.md): recognizes `:mem:name:` as a shared SQLite in-memory URI in WASM, keeping it out of project files; snapshot persistence and the Settings UI remain Stage846 work.

- [Stage853 — DBSL named-memory persistence and Settings](stage853-dbsl-named-memory-persistence.md): persists `:mem:name:` snapshots independently of project files and adds Settings → DBSL Persistent memory and Drop.
- [Stage855 — DBLM LMDB foundation and Emscripten feasibility probe](stage855-dblm-lmdb-foundation-and-wasm-probe.md): records the `dblm` architecture/roadmap and adds a real-LMDB C probe for native and Emscripten filesystem feasibility before module integration.
- [Stage856 — DBLM LMDB probe DBI handle correction](stage855-dblm-lmdb-foundation-and-wasm-probe.md): fixes the standalone probe to pass the integer default-database handle (`0`) instead of `NULL` to LMDB APIs.
- [Stage875 — DBLM Native core and shared LMDB environments](stage875-dblm-native-core.md): adds the initial Native/WASM build integration, binary-safe KV API, process-wide LMDB environment registry, tests and native documentation.
- [Stage876 — DBLM explicit transactions](stage876-dblm-transactions.md): adds task/thread-owned read/write transaction handles, commit/abort, transaction-aware KV operations, VM cleanup and Makefile recipe visibility.

- [Stage877 — DBLM ordered cursors](stage877-dblm-cursors.md): adds task/thread-owned cursor handles, ordered traversal and range seek, stable DB-backed snapshots, explicit-transaction cursor borrowing and lifecycle checks.

- [Stage878 — DBLM key selectors and JSON_QUERY](stage878-dblm-query-selectors.md): adds exact/prefix/range/all selectors, `dblm.find()` pagination and filtered `dblm.count()` using the shared JSON_QUERY evaluator.

- [Stage879 — DBLM secondary-index contract](stage879-dblm-secondary-index-contract.md): specifies the opt-in JSON-path index API, typed scalar encoding, unique/non-unique storage, named DBIs, catalog metadata, atomic backfill and primary/index transaction consistency.

- [Stage880 — DBLM persistent index catalog](stage880-dblm-index-catalog.md): adds versioned persistent index definitions and Native define/drop/list APIs.
- [Stage881 — DBLM index materialization and atomic maintenance](stage881-dblm-index-materialization.md): adds typed scalar indexes, atomic backfill/READY publication, and same-transaction set/delete maintenance.
- [Stage882 — DBLM exact secondary-index lookup](stage882-dblm-index-lookup.md): adds typed exact-value lookup, deterministic primary-key results, pagination, and DB/transaction snapshot support.

- [Stage883 — DBLM JSON_QUERY secondary-index planner](stage883-dblm-json-query-index-planner.md): adds conservative scalar-equality planning for `dblm.find` and filtered `dblm.count`, retaining full JSON_QUERY evaluation and primary-scan fallback.

- [Stage884 — DBLM Multi-Index Intersection](stage884-dblm-multi-index-intersection.md)

- [Stage885 — DBLM selectivity-aware index planning](stage885-dblm-selectivity-aware-planner.md): estimates exact equality-key cardinalities with LMDB duplicate counts and starts multi-index intersection with the smallest candidate set.

- [Stage886 — DBLM Adaptive Intersection & Early Termination](stage886-dblm-adaptive-intersection.md): short-circuits zero-cardinality predicates, stops posting scans once all current candidates are found, and retains only primary keys until final JSON evaluation.

- [Stage887 — DBLM Merge-Based Intersection](stage887-dblm-merge-intersection.md): uses a forward merge cursor and compact membership bitset to reduce per-candidate work and memory during multi-index intersection.

- [Stage888 — DBLM Packed Candidate Arena](stage888-dblm-packed-candidate-arena.md): stores sorted candidate primary keys in a shared byte arena with offset descriptors, eliminating per-key heap allocations and redundant candidate sorting.

- [Stage890 — DBLM Adaptive Intersection Strategy](stage890-dblm-adaptive-intersection-strategy.md): selects inline bitmap, heap bitmap or sparse packed survivors using candidate cardinality, observed overlap and average primary-key length; adds uniform/dense/skewed benchmark harness.

- [Stage891 — DBLM Intersection Cost Model Calibration](stage891-dblm-intersection-cost-calibration.md): calibrates sparse versus bitmap selection from actual per-pass allocations and descriptor work; adds a 2/4/8-index short/long-key benchmark matrix.

- [Stage892 — DBLM intersection runtime telemetry](stage892-dblm-intersection-runtime-telemetry.md)

- [Stage893 — DBLM JSON_QUERY planner explain diagnostics](stage893-dblm-query-planner-explain.md): adds opt-in stderr explanations for index selection, estimates, intersection strategies and fallback decisions.
- [Stage894 — DBLM structured query planner explanation](stage894-dblm-query-planner-explain-api.md): adds `dblm.explain()` returning a structured plan summary and ordered index estimates without executing the query.
- [Stage895 — DBLM secondary-index integrity check](stage895-dblm-index-integrity-check.md): adds a read-only, snapshot-consistent audit of expected and stored secondary-index postings.\n- [Stage896 — DBLM atomic secondary-index rebuild](stage896-dblm-index-rebuild.md): adds an explicit atomic rebuild operation for an existing READY index without dropping its definition.\n- [Stage897 — DBLM transaction-local index catalog cache](stage897-dblm-transaction-index-cache.md): avoids repeated catalog scans during batches of writes in one explicit transaction.

- [Stage906 — DBLM EXPLAIN ANALYZE](stage906-dblm-explain-analyze.md): adds a JSON-only execution analysis API with per-operation actual candidate counts and query execution metrics.

- [Stage919 — DBLM configurable query candidate budgets](stage919-dblm-configurable-query-budgets.md): exposes the existing 262,144 candidate and 64 MiB planner budgets through `dblm.open` options, applies them consistently to linear/legacy intersection and union planning, and enforces shared-environment compatibility.

- [Stage920 — DBLM online rebuild journal telemetry](stage920-dblm-online-rebuild-journal-telemetry.md): exposes exact per-rebuild delta journal entry and logical-byte telemetry.
- [Stage921 — DBLM bounded online rebuild journal](stage921-dblm-bounded-online-rebuild-journal.md): adds optional per-index journal entry/byte caps with preflight rejection before primary or active-index mutation.
- [Stage922 — DBLM LMDB storage and map-capacity telemetry](stage922-dblm-storage-capacity-telemetry.md): adds `dblm.storageStats()` to distinguish map capacity, `data.mdb` file length, page extent, reader metadata, and primary-DB statistics from logical rebuild-journal bytes. Automatic map growth and transparent `MDB_MAP_FULL` retries remain deferred until a safe shared-environment remap protocol is defined.
- [Stage923 — DBLM safe process-local LMDB map growth](stage923-dblm-safe-process-local-map-growth.md): adds explicit `dblm.mapGrow()` with transaction-counted remap coordination, shared-handle support, no-shrink semantics, and documented cross-process `MDB_MAP_RESIZED` boundaries. No automatic `MDB_MAP_FULL` retry is introduced.

- [Stage924 — DBLM coordinated map-growth policies](stage924-dblm-coordinated-map-growth.md): extends `dblm.mapGrow()` with immediate `noActivity` and normal-completion `wait` strategies, timeout handling, self-deadlock detection, and a documented deferred `force` mode.

- [Stage925 — DBLM force map growth and transaction invalidation](stage925-dblm-force-map-growth.md): implements destructive `force` mode, process-wide VM transaction discovery, cursor closure, stable invalidation panic reasons, and rollback validation.
- [Stage926 — DBLM resize lifecycle events and state snapshot](stage926-dblm-resize-lifecycle-events.md): publishes `started`, `finished`, and `error` through `task.spawnFor(db, 'dblm', ...)`, with a stable shared-environment event source and `dblm.resizeState(db)` snapshot; scheduler-native `waitResize` remains a follow-up.

- [Stage927 — DBLM fully qualified resize event names](stage927-dblm-qualified-resize-event-names.md): uses `resize.started`, `resize.finished`, and `resize.error` as event names while retaining the short lifecycle `status` values in the shared payload.

- [Stage928 — DBLM scheduler-native waitResize](stage928-dblm-scheduler-native-wait-resize.md): adds a scheduler-parked DBLM resize wait with timeout, generation-scoped wakeup, lost-wakeup protection, and no worker-thread blocking or polling.

- [Stage929 — DBLM WASM warning cleanup and cross-thread force audit](stage929-dblm-wasm-warning-and-force-writer-audit.md): removes Emscripten single-thread unused wait-path warnings and records why foreign-thread LMDB write transactions must continue to be rejected by `mapGrow(force)`.

- [Stage930 — DBLM storage statistics percentages](stage930-dblm-storage-stats-percentages.md): adds complementary `usedPercent` and `freePercent` fields derived from the existing LMDB map-capacity snapshot.

- [Stage931 — DBLM storage statistics FLEditor discovery](stage931-dblm-storage-stats-fleditor-discovery.md): expose the Stage930 storage statistics example in the FLEditor picker and guard its API/docs/source parity.

- [Stage932 — DBLM broad regression and boundary validation](stage932-dblm-broad-validation.md): expands planner selectivity coverage around the 50% candidate boundary, adds a DBLM nested-wildcard regression above 1,024 expanded values, adds a dedicated Emscripten DBLM smoke target, and records broad Native/LMDB validation results.

- [Stage935 — DBLM primary-key tags and typed key indexes](stage935-dblm-key-tag-indexes.md): approved design for persistent `keyTagMode`, Boolean/Integer/String primary-key segments, `#` opt-out, one typed key-tag DBI, separate Key Tags and JSON query expressions, legacy primary-key selectors dispatched by the `=` prefix (including equivalent no-filter forms `*` and `=*`), a globally reserved `*` byte forbidden in stored primary keys, legacy-key validation during backfill, resumable backfill, and million-key scalability validation.


- [Stage938 — DBLM reserved wildcard byte in primary keys](stage935-dblm-key-tag-indexes.md): clarifies that `*` and `=*` are no-filter aliases, forbids `*` in all stored primary keys regardless of `keyTagMode`, preserves `*` as selector syntax in `=name/*`, and requires legacy-key detection to block a false READY backfill state.

- [Stage939 — DBLM reserved wildcard write validation](stage939-dblm-reserved-wildcard-write-validation.md): first implementation slice for the Key Tags roadmap; rejects `*` in newly written primary keys regardless of Key Tags mode, while preserving read/delete access for legacy records pending migration handling.
- [Stage940 — DBLM Key Tags expression parser](stage940-dblm-key-query-parser.md): adds a standalone typed Key Tags parser and owned AST with Boolean/Integer/String predicates, `exists`, inclusive integer `between`, logical precedence, parentheses, bounded parser resources, and focused sanitizer-backed tests. LMDB indexes and DBLM API integration remain deferred.
- [Stage941 — DBLM primary-key Key Tags segment parser](stage941-dblm-key-segment-parser.md): adds a standalone typed segment parser/validator with UTF-8 and int64 rules, bounded deduplication, and leading-`#` opt-out; DBLM/LMDB integration remains deferred.
- [Stage942 — DBLM Key Tags AST matcher](stage942-dblm-key-tags-matcher.md): standalone typed predicate and Boolean-expression evaluator over Stage941 parsed key tags; no DBLM/LMDB integration yet.
- [Stage943 — DBLM Key Tags query integration (scan-only)](stage943-dblm-key-query-integration.md): connects the Stage940 parser, Stage941 segment parser, and Stage942 matcher to `dblm.find()` / filtered `dblm.count()` using separate `keyQuery` and `jsonQuery` filters, selector dispatch, outer-AND semantics, and correctness-first primary scans; LMDB Key Tags indexes and backfill remain deferred.

- [Stage944 — DBLM Key Tags write validation and keyTagMode foundation](stage944-dblm-key-tag-write-validation.md): persists mode 0/1, enforces reopen compatibility, validates legacy keys before enabling mode 1, rejects malformed new primary-key segments on mode-1 writes, and preserves mode across reset; Key Tags postings and backfill remain deferred.

- [Stage945 — DBLM Key Tags index foundation and atomic posting maintenance](stage945-dblm-key-tag-posting-maintenance.md): adds collision-checked tag dictionary storage, transactional DUPSORT postings for mode-1 writes/deletes, and safe FKT1-to-FKT2 settings migration; query scans remain authoritative until backfill and READY publication.
- [Stage946 — DBLM Key Tags incremental backfill and READY publication](stage946-dblm-key-tag-incremental-backfill.md): adds bounded resumable Key Tags backfill, persistent cursor/progress, transactional posting repair, live-write compatibility, and atomic READY publication; Key Tags planner integration remains deferred.
- [Stage951 — DBLM adaptive cross-index intersection](stage951-dblm-adaptive-cross-index-intersection.md): uses in-place sparse binary probing for highly skewed candidate sets and sorted merge for balanced sets, and exposes the chosen cross-intersection strategy through `explainAnalyze()`.
- [Stage952 — DBLM streaming multi-way index intersection](stage952-dblm-streaming-multiway-index-intersection.md): streams eligible positive Key Tags AND postings into bounded JSON candidate arrays, compacts candidates in place, exposes posting/memory telemetry, and preserves materialized fallback for OR/NOT and unsupported predicates.

- [Stage953 — DBLM cursor-to-cursor streaming intersection](stage953-dblm-cursor-to-cursor-streaming-intersection.md): merges two READY JSON equality-index posting cursors directly in one LMDB snapshot, avoiding candidate arrays and bypassing the candidate-count budget for a two-leaf AND plan.

- [Stage954 — DBLM Multi-Way Cursor Merge](stage954-dblm-multiway-cursor-merge.md): extends Stage953 to pure AND plans with three or more READY JSON equality indexes, using one LMDB posting cursor per input and reporting per-cursor reads plus merge steps.

- [Stage956 — DBLM Key Tags multi-way JSON cursor merge](stage956-dblm-keytag-multiway-json-cursor-merge.md): merges the sorted posting streams for a positive typed Key Tags atom across multiple canonical tag IDs, deduplicates primary keys, and probes READY JSON equality cursors without materializing candidate sets.

- [Stage957 — DBLM multi-atom Key Tags cursor candidate filtering](stage957-dblm-multi-atom-keytag-cursor-filter.md): uses a positive atom from selected compound AND expressions as a safe Key Tags cursor seed, then rechecks the complete AST before collection; preserves the existing multi-String-atom streaming path and safe fallbacks.

- [Stage958 — DBLM true N-way Key Tags posting cursor intersection](stage958-dblm-true-nway-keytag-cursor-intersection.md): intersects every positive atom in a pure Key Tags AND tree through per-atom posting-stream heaps, then probes all READY JSON equality cursors without candidate materialization.
- [Stage959 — DBLM Key Tags OR branch cursor union](stage959-dblm-keytag-or-branch-cursor-union.md): independently executes eligible positive Key Tags AND branches against READY JSON equality cursors, then merges their sorted primary-key results with deduplication; unsupported branches and budget overflow retain the safe fallback.

- [Stage960 — DBLM Key Tags direct hash equality lookup](stage960-dblm-keytag-hash-equality-lookup.md): resolves positive Boolean-true, Integer-equality, and String-equality atoms through the collision-checked canonical hash dictionary, avoiding full dictionary scans while retaining enumeration for exists/range predicates.
- [Stage961 — DBLM Key Tags dictionary diagnostics](stage961-dblm-keytag-dictionary-diagnostics.md): adds `dblm.keyTagStats()` with dictionary/hash/posting cardinalities, tags without postings, orphan postings, and explicit-transaction snapshot visibility.
- [Stage962 — DBLM Key Tags dictionary prune](stage962-dblm-keytag-dictionary-prune.md): adds atomic `dblm.keyTagPrune()` to remove unused dictionary records, stale hash mappings, and orphan postings.
- [Stage963 — DBLM Key Tags query fast paths](stage963-dblm-keytag-query-fast-paths.md): completes direct hash lookup for key-only exact equality and preserves positive cursor seeds across `AND` expressions with residual `NOT`; records the approved opt-in `numericKeyIndex` design and explicit-build requirement for a future stage.

- [Stage964 — DBLM #148 test fixture isolation](stage964-dblm-148-test-fixture-isolation.md): fixes shared `/tmp/store` contamination in the `kind = "exec"` test by isolating its database, compiler output, and verifier in a case-specific directory; no DBLM runtime changes.

- [Stage965 — DBLM JSON index long values](stage965-dblm-json-index-long-values.md): uses the environment-specific LMDB key limit and rejects oversized indexed strings with `dblm.index.value_too_long` rather than silently omitting postings.
- [Stage966 — DBLM posting intersection optimization](stage966-dblm-posting-intersection-optimization.md): leapfrog seeks across Key Tags DUPSORT posting streams with `MDB_GET_BOTH_RANGE` and reuses stable LMDB key views to remove per-candidate copies.

- [Stage967 — DBLM write-path optimization](stage967-dblm-write-path-optimization.md): reuses the parsed primary-key Key Tags segments, skips redundant Key Tags dictionary/hash/posting work only for existing keys after backfill READY, and parses old/new JSON documents once each for all READY secondary indexes.
- [Stage968 — DBLM multi-value extraction allocation reduction](stage968-dblm-multivalue-extraction-allocation-reduction.md): grows extracted-key descriptor arrays geometrically, avoiding two reallocations for every distinct scalar in array-valued secondary-index paths.
- [Stage969 — DBLM multi-value hash deduplication](stage969-dblm-multivalue-hash-dedup.md): replaces quadratic extracted-key duplicate scans with a temporary collision-checked open-addressed hash table while preserving insertion order and persistent LMDB formats.

- [Stage970 — DBLM Numeric Key Index Foundation](stage970-dblm-numeric-key-index-foundation.md): adds the opt-in `numericKeyIndex` setting, FKT3 persistence, a reserved DUPSORT numeric-index DBI, BUILD_REQUIRED lifecycle state, and a tested sortable signed-int64 encoding; backfill, posting maintenance, and query planning remain deferred to later stages.
- [Stage971 — DBLM Numeric Key Index Backfill & Atomic Maintenance](stage971-dblm-numeric-index-backfill-maintenance.md): adds resumable `numericIndexBuild` APIs, persistent NIB1 cursor/progress, atomic signed-integer posting maintenance for writes/deletes/clear/reset, and READY publication; query-planner integration remains deferred.
- [Stage972 — DBLM Numeric Range Query Planner Integration](stage972-dblm-numeric-range-query-planner-integration.md): uses the READY ordered numeric Key Tags B-tree for signed-int64 range and BETWEEN predicates, preserving equality hash lookup, safe Boolean planning, JSON-index intersection, complete AST rechecks, and scan/dictionary fallback.
- [Stage973 — DBLM Numeric Index Benchmark & Optimization](stage973-dblm-numeric-index-benchmark-optimization.md): adds a verified numeric-vs-dictionary Key Tags range benchmark, reduces range seek scratch allocation and repeated bound encoding, and tests full signed-int64 endpoints without changing the persistent format or introducing a selectivity heuristic.
- [Stage974 — DBLM Numeric Index Planner Observability](stage974-dblm-numeric-index-planner-observability.md): exposes numeric-vs-dictionary Key Tags range planning and posting/candidate counters in `explainAnalyze()`, and corrects BETWEEN dispatch to the READY numeric B-tree path.

- [Stage975 — DBLM Numeric B-tree + JSON Cursor Intersection](stage975-dblm-numeric-json-cursor-intersection.md): uses the READY numeric Key Tags B-tree as a bounded, sorted/deduplicated candidate source for direct JSON equality-cursor intersection, retaining dictionary fallbacks and accurate telemetry.

- [Stage976 — DBLM Numeric B-tree for Multi-Atom JSON Cursor Intersections](stage976-dblm-numeric-multi-atom-json-intersection.md): uses one READY numeric range atom to drive JSON cursor probes for a positive multi-atom Key Tags AND expression, with full-AST rechecks and dictionary-stream fallback.

- [Stage977 — DBLM Numeric B-tree for Multiple Range Predicates](stage977-dblm-numeric-multiple-range-intersection.md): uses one positive numeric range as the candidate source for multi-range AND + JSON cursor plans and rechecks every additional range through the full Key Tags AST.

- [Stage978 — DBLM Numeric B-tree Most-Selective Range Driver](stage978-dblm-numeric-most-selective-range-driver.md): compares bounded posting cardinalities in the same LMDB snapshot and selects the smallest numeric range as the candidate driver for multi-range AND + JSON cursor plans.

- [Stage979 — DBLM Native + FLEditor WASM Strategy Benchmark Suite](stage979-dblm-cross-platform-perf-suite.md): adds perf-category case #202, isolated cross-platform execution of shared FlatL sources, median/P95 query timing, separate index-build timing, planner telemetry, and result/strategy comparisons.
- [Stage980 — DBLM independent scale benchmark phases](stage980-dblm-independent-scale-benchmark-phases.md): adds individually selectable insert-only, index-build-only, indexed-update-only, and indexed-query-only performance cases while preserving the existing combined scale benchmarks.

- [Stage981 — DBLM Skip Unchanged Secondary-Index Postings](stage981-dblm-skip-unchanged-index-postings.md)
- [Stage982 — DBLM Skip Unneeded Old Primary-Value Reads](stage982-dblm-skip-unneeded-old-value-read.md): defers the old primary JSON lookup until READY secondary-index maintenance actually needs it, while retaining Key Tags existence checks, online rebuild behavior, per-call autocommit, and default LMDB durability.
- [Stage983 — DBLM DBI Lifecycle & Concurrent Drop Tests](stage983-dblm-dbi-lifecycle-concurrency-tests.md): validates active reader/cursor behavior across `mdb_drop(..., 0|1)`, same-name recreation, cross-process visibility, explicit delayed local DBI close, and a test-only transaction/cursor lease registry. Runtime lifecycle remains unchanged.
- [Stage984 — DBLM Retired DBI Handle Registry](stage984-dblm-dbi-retired-handle-registry.md): adds process-local transaction/cursor leases for secondary DBI generations, deferred `mdb_dbi_close()` after `mdb_drop(..., 0)`, safe same-name recreation, and retirement on online rebuild publication.
- [Stage991 — DBLM Catalog Generation Cache Architecture & Tests](stage991-dblm-catalog-generation-cache-architecture-tests.md): documents the proposed process-local immutable decoded-catalog cache keyed by persistent epoch/generation and adds a standalone LMDB test model for C1–C9; no DBLM runtime integration.
- [Stage992 — DBLM Persistent Catalog Epoch & Generation Metadata](stage992-dblm-catalog-generation-metadata.md): adds the persistent metadata DBI and atomic generation/epoch publication at index schema changes and reset; no global cache yet.
- [Stage993 — DBLM Process-local Immutable Catalog Cache Registry](stage993-dblm-process-local-catalog-cache-registry.md): adds the immutable version/refcount registry, outside-lock loading/publication and snapshot-safe retirement; runtime `set`/`del` integration is deferred.
- [Stage994 — DBLM Autocommit Catalog Cache Integration](stage994-dblm-autocommit-catalog-cache-integration.md): uses the immutable version registry in autocommit set/del, reading epoch/generation from the consuming LMDB snapshot; explicit transactions retain Stage897 cache.
- [Stage995 — DBLM Lifecycle Probes Honor TMPDIR](stage995-dblm-lifecycle-probes-tmpdir.md): makes the #205 LMDB lifecycle probe and #206 retired-index integration test create temporary environments beneath `TMPDIR`, avoiding Termux `/tmp` permission failures; no runtime behavior changes.
- [Stage996 — FGIR Instruction Limit 8192 & DBLM #196 Backfill Test](stage996-fgir-limit-and-dblm196-backfill-test.md): raises the dynamically allocated FGIR per-block instruction ceiling to 8192 and corrects #196 to allow the sixth numeric-index backfill step; removes temporary diagnostics and changes no DBLM runtime behavior.
- [Stage997 — DBLM Per-Handle Catalog Cache Option](stage997-dblm-per-handle-index-cache-option.md): adds `indexCache: 0|1` to `dblm.open()`, keeps the policy local to each handle, and preserves Stage897 explicit-transaction caching.
- [Stage998.2 — Live Output in the Native Test Runner](stage9982-run-tests-live-output.md): adds `-o` / `--outlive` to stream child stdout/stderr as it arrives while retaining captured output for assertions.
- [Stage998 — DBLM Per-Handle Catalog Cache Benchmark](stage998-dblm-index-cache-performance-benchmark.md): compares `indexCache: 0` and `indexCache: 1` on 500K records and 25K individual autocommit updates, with correctness checks and median/P95 reporting.

- Stage998.1 — visible progress and heartbeat for the DBLM index-cache benchmark (part of [Stage998 plan](stage998-dblm-index-cache-performance-benchmark.md)).
- [Stage999 — POSIX Live PTY EOF Handling](stage999-run-tests-pty-eio-fix.md): treats Linux PTY-master `EIO` after child exit as normal EOF and adds a focused regression for successful live capture.
- [Stage1000 — DBLM Index-Cache Benchmark Phase Timing](stage1000-dblm-benchmark-phase-timing.md): instruments database setup, fixture insertion, index build/check, timed updates, lookups, and close independently without changing the compared workload or update timer boundaries.

- [Stage1001 — DBLM benchmark warm-up statistics correction](stage1001-dblm-benchmark-warmup-stats.md): excludes warm-up runs from the median/P95/min/max sample set while retaining their execution and visible output.
- [Stage1002 — DBLM index-cache catalog-size benchmark](stage1002-dblm-index-cache-catalog-scale.md): parameterizes `perf[47]` for 1–32 READY index definitions while updating only the indexed `state` field and preserving unchanged values in all additional indexes.
- [Stage1003 — DBLM index-cache benchmark payload chunking](stage1003-dblm-index-cache-benchmark-payload-chunking.md): assembles fixture JSON from short runtime string fragments so 16- and 32-index generated sources stay within compiler payload and line-length limits.

- [Stage1006 — DBLM indexCheck Diagnostics](1006_DBLM_INDEXCHECK_DIAGNOSTICS.md): isolate pre/post indexCheck timings and report cursor-operation counts in perf[49].
- [Stage1007 — DBLM Catalog Cache Diagnostics](1007_DBLM_CATALOG_CACHE_DIAGNOSTICS.md): time catalog-definition lookup sub-phases (meta, acquire, load, direct) in perf[50].
- [Stage1008 — DBLM Catalog Cache Fast Path](1008_DBLM_CATALOG_CACHE_FAST_PATH.md): combined `catalog_version` meta read, pinned defs view without memcpy, per-env catalog lease and `try_acquire` on warm paths.
- [Stage1009 — DBLM Rebuild Journal Fast Path](1009_DBLM_REBUILD_JOURNAL_FAST_PATH.md): skip journal probes on set/del when no online rebuild metadata is active.
- [Stage1010 — DBLM DBI Registry Batch Open](1010_DBLM_DBI_REGISTRY_BATCH_OPEN.md): per-environment registry lists and one-lock batch DBI open on the update path.
- [Stage1011 — DBLM Binary JSON Format Specification](stage1011-dblm-binary-json-format-specification.md): specifies `jsonFormat: 0|1|2`, persistent per-environment format identity, and the recursive offset-based binary JSON record contract for format 1; specification only, no runtime changes.

- [Stage1012 — DBLM Binary JSON Encoder and Decoder](stage1012-dblm-binary-json-codec.md): adds the standalone recursive format-1 codec and corruption/round-trip tests; DBLM storage integration is deferred.

- [Stage1013 — DBLM Binary JSON Array Decode Fix](stage1013-dblm-binary-json-array-decode-fix.md): fixes recursive array reconstruction by building decoded elements in one collection operation and assigns the codec test a unique DBLM case ID.

- [Stage1014 — DBLM Binary JSON Nested Decode Diagnostics](stage1014-dblm-binary-json-nested-decode-diagnostics.md): adds phase-specific diagnostics to codec case 218 to isolate the remaining deeply nested round-trip failure; codec implementation remains unchanged.

- [Stage1015 — DBLM Binary JSON Object Decode Fix](stage1015-dblm-binary-json-object-decode-fix.md): reconstructs decoded objects in one `flat_obj_build()` operation so nested collection values are pinned and retained consistently.

- [Stage1016 — DBLM Binary JSON Empty-Object Decode Fix](stage1016-dblm-binary-json-empty-object-decode-fix.md): handles zero-member objects without passing NULL arrays to `flat_obj_build()`, adds nested empty-container coverage, and removes the obsolete duplicate codec case 216.
- [Stage1017 — DBLM Binary JSON Object Value Binding Fix](stage1017-dblm-binary-json-object-value-binding-fix.md): fixes `flat_obj_build()` binding the temporary source value instead of the copied destination value, preventing nested collection slots from being reaped/reused.

- [Stage1018 — DBLM Binary JSON Decoder Child Lifetime Fix](stage1018-dblm-binary-json-decoder-child-lifetime-fix.md): retains each recursively decoded object/array child immediately so later sibling allocations cannot recycle its collection or string slot before parent construction.

- [Stage1019 — DBLM jsonFormat Persistent Environment Configuration](stage1019-dblm-json-format-persistent-config.md): adds the `jsonFormat: 0|1|2` open option, persists per-environment format identity, rejects mismatches, and adds DBLM case #219; `set/get` storage integration remains deferred.
- [Stage1020 — DBLM jsonFormat Test TMPDIR Portability Fix](stage1020-dblm-json-format-test-tmpdir-fix.md): makes case #219 create its temporary LMDB environments under `$TMPDIR`, supporting Termux without changing runtime behavior.
- [Stage1021 — DBLM Binary JSON `set()` Storage Integration](stage1021-dblm-binary-json-set-storage.md): parses format-1 JSON once, encodes FLJ1 for primary storage, reuses the parsed tree for READY index maintenance, decodes stored values for old-key/index rebuild extraction, rejects writes in reserved format 2, and adds DBLM case #220. `get()` decoding is deferred to Stage1022.

- [Stage1022 — DBLM Binary JSON Strict `set()` Validation](stage1022-dblm-binary-json-strict-set-validation.md): rejects non-JSON input for format-1 writes instead of converting it to a JSON string, and makes case #220 compare canonical JSON values independent of object-key order. Focused case #220 passed locally.

- [Stage1029 — DBLM format-independent JSON Path API](stage1029-dblm-json-path-api.md): standardizes getPath/setPath/delPath across JSON storage formats, including `[<]` and `[>]` array-edge operations.

- [Stage1115 — List edge assign sugar (`[<]` / `[>]`)](stage1115-list-edge-assign-sugar.md): assign-only prepend/append on LIST variables and OBJECT expression paths; runtime via `flat_path_set2` edge steps; tests `list` #6–#10.

- [Stage1030 — DBLM JSON Path regression tests](stage1030-dblm-json-path-regression-tests.md): hardens format-0/format-1 transaction, snapshot, index, unique-constraint and path-boundary coverage; fixes collection-lifetime corruption and FLJ1 NUL-byte handling found by regression tests.
- [Stage1031 — DBLM JSON format and JSON Path performance baseline](stage1031-dblm-json-path-performance-baseline.md): benchmarks format-0/format-1 path operations, index build/rebuild/check, map growth/storage telemetry, and the existing indexCache 0/1 comparison while preserving default durability and autocommit.
- [Stage1032 — DBLM JSON Path benchmark warm-up accounting fix and results](stage1032-dblm-json-path-benchmark-warmup-fix-and-results.md): fixes POSIX warm-up exclusion in the JSON Path benchmark and records the first 2,000-row Termux measurements; no DBLM runtime changes.
- [Stage1033 — DBLM JSON Path `setPath()` phase profiling](stage1033-dblm-json-path-setpath-profile.md): adds opt-in aggregate timings for record load, replacement parsing, copy-on-write mutation, stringify, and the regular DBLM store path; normal behavior remains unchanged.
- [Stage1043 — DBLM FLJ1 Rebuild Replay and Catalog Cache Synchronization Fixes](stage1043-dblm-flj1-rebuild-cache-race-fixes.md): keeps `jsonFormat:1` rebuild source values in FLJ1 across repeated journal replays, protects shared catalog-cache lease state, synchronizes diagnostic counters, and documents the future schema-based `jsonFormat:2` direction without implementing its APIs.
- [Stage1064 — DBSL result metadata and row fetch helpers](stage1064-dbsl-result-row-metadata-api.md): adds `columnCount`, `columnName`, `columnNames`, `row`, and `rowObj` on prepared statements; `row`/`rowObj` step once and return `null` at EOF; `rowObj` last-wins on duplicate result column names. Not implemented.
- [Stage1066 — DBSL `affectedRows` and `lastInsertId`](stage1066-dbsl-affected-rows-last-insert-id.md): connection-scoped `dbsl.affectedRows(db)` and `dbsl.lastInsertId(db)` immediately after Stage1064; no change to LIST/OBJECT VM caps. Not implemented.
- [Stage1065 — DBMAR MariaDB/MySQL client module](stage1065-dbmar-mariadb-mysql-client-module.md): optional Native `dbmar` (`dbmar=0` default; `dbmar_compile=1` when enabled); **15-function** `dbsl` parity; suites `test/cases/dbmar_mariadb` and `dbmar_mysql`; `FLAT_DBMAR_DSN` (fail if unset); external source `mariadb`; type map DECIMAL/DATETIME/JSON→STRING. Not implemented.

- [Stage 1093 — DBMAR Bridge Protocol Parity](stage1093-dbmar-bridge-protocol-parity.md): extends authenticated `/v1` with Native DBMAR metadata (`columnCount`, `columnName`, `columnNames`, `row`, `rowObj`) and connection counters (`affectedRows`, `lastInsertId`) for the upcoming C-only WASM connector.

- **Stage 1094 – DBMAR WASM HTTP transport/session:** `stage1094-dbmar-wasm-http-session-transport.md`. Introduces a separate C connector using browser Fetch via `flat_http_perform()`, authenticated Bridge `hello`, session injection for operations, and best-effort logout. Native DBMAR remains unchanged; module registration and full API mapping follow in Stages 1095–1096.

# DBMAR WASM connector – current checkpoint

- [Stage 1092 – DBMAR WASM connector design](stage1092-dbmar-wasm-connector-design.md): records the separate WASM connector decision and Bridge architecture.
- [Stage 1093 – Bridge protocol parity](stage1093-dbmar-bridge-protocol-parity.md): records the Bridge operations needed by the WASM API.
- [Stage 1094 – WASM HTTP transport and session](stage1094-dbmar-wasm-http-session-transport.md): adds the standalone HTTP/session client.
- [Stage 1095 – WASM runtime adapter boundary](stage1095-dbmar-wasm-runtime-adapter-boundary.md): documents the critical coupling between the existing native wrappers and `FlatDbmarRuntime`, and defines the backend-neutral refactor required before enabling WASM module registration.

**Current decision:** do not set `FLAT_WITH_DBMAR=1` in the WASM build. That macro selects the native Connector/C runtime. The WASM connector must use a separate compile-time backend and must not advertise `use native dbmar` until the complete API dispatch and VM lifecycle are connected.

## DBMAR WASM connector

- [Stage 1096 – DBMAR WASM remote handle registry](stage1096-dbmar-wasm-remote-handle-registry.md)

- [Stage 1097 – DBMAR WASM typed Bridge operations](stage1097-dbmar-wasm-typed-operations.md): adds C APIs for open/close/exec/prepare/bind/step/metadata/finalize/counters on top of the HTTP session and remote-handle registry; Native wrappers and WASM module registration remain deferred.

- [Stage 1102 – DBMAR WASM open/exec/close integration](stage1102-dbmar-wasm-open-exec-close-integration.md): connects the first executable WASM DBMAR path to VM dispatch and lifecycle. `open`, `exec`, and `close` use the authenticated Bridge client; prepared statements and result operations remain explicitly unsupported by this first adapter slice.

## FB7 — Binary Format v7

- [FB7-v12 — GUARD Semantics Audit](82_FB7_V12_GUARD_SEMANTICS_AUDIT.md): audit al semanticii existente `guard`, pentru ca reprezentarea FB7 să păstreze comportamentul FlatL și să nu introducă o semantică generică IF/ELSE sau BRANCH.
- [FB7-v13 — First Executable Terminal Slice](83_FB7_V13_FIRST_EXECUTABLE_SLICE.md): adds the first compiler-to-CODE-to-container-to-`flvm` execution path for a single `#main` containing `OK` or `FAIL`; `RETURN` and all other instructions remain explicitly unsupported.
- [FB7-v14 — Unmapped GUARD Execution](84_FB7_V14_UNMAPPED_GUARD_EXECUTION.md): extends the executable subset with one existing `GUARD` expression followed by `OK` or `FAIL`, preserving sequential success and unmapped false-guard failure; mapped `#or` handlers and `RETURN` remain deferred.
- [FB7-v15 — ASSIGN Execution Integration](85_FB7_V15_ASSIGN_EXECUTION.md): adapts typed FB7 ASSIGN operands to the existing `flvm` `OP_ASSIGN` implementation and preserves runtime assignment semantics.
- [FB7-v16 — Complete GUARD Execution Slice](86_FB7_V16_GUARD_EXECUTION.md): adds variable and dense GUARD execution, mapped/local/nested `#or` handlers, and source-mapped panic-handler routing while reusing the existing VM.
- [FB7-v17 — Native Declaration Transport and Native ASSIGN RHS](87_FB7_V17_NATIVE_ASSIGN.md): transports FNUN/FNAT metadata and enables native calls inside ASSIGN using the existing VM native resolver.
- [FB7-v18 — Native CALL Execution and fbdense `&na`](88_FB7_V18_NATIVE_CALL_EXECUTION.md): adds the NATV symbol catalog and connects ordinary native calls and dense `&na` to the existing native dispatch path.
- [FB7-v19 — Intermediate Terminal Instructions and GUARD/null Regression](89_FB7_V19_INTERMEDIATE_TERMINAL_GUARD_REGRESSION.md): permits existing `OK`/`FAIL` instructions before unreachable trailing source instructions, and adds exact plus observable regression coverage for `json#31` without changing GUARD evaluation.
- [FB7-v20 — Ordinary Blocks, CALL and RETURN](90_FB7_V20_ORDINARY_BLOCKS_CALL_RETURN.md): enables ordinary and imported block labels, adapts typed block references to existing `OP_CALL`, and executes `RETURN` through the existing VM call stack; FNUN source-unit scope and `io.docs` enumeration are covered.
- [FB7-v21 — FOREACH/NEXT and FREE](91_FB7_V21_FOREACH_NEXT_FREE.md): adapts typed collection-loop operands and FREE names to the existing `OP_FOREACH`, `OP_NEXT`, and `OP_FREE` instructions; covers variable, parsed-JSON, object-path and literal lists plus stale `io.ctxout` reference behavior.


## FFI — Foreign Function Interface

- [FFI1 — Library Manager](FFI1_LIBRARY_MANAGER.md): generation-aware library handles, retirement and deferred unload.
- [FFI2 — Symbol Resolution](FFI2_SYMBOL_RESOLUTION.md): generation-pinned symbol handles and platform symbol lookup.
- [FFI3 — Function Signatures](FFI3_FUNCTION_SIGNATURES.md): strict C signature grammar, fixed-width type descriptors and pointer ownership rules; invocation remains deferred to FFI4.
- [FFI4 — Call Handles](FFI4_CALL_HANDLES.md): asynchronous call lifecycle, libffi ABI invocation, worker ownership, borrowed pointer semantics, and the requirement to pin a symbol generation until the native call returns. The atomic symbol-pin primitive is implemented as the FFI4 foundation; call execution remains the next implementation slice.
- [FlatL Shared Library Builder — Deferred](FLATL_SHARED_LIBRARY_BUILDER_DEFERRED.md): future `.so` / `.dll` generation from FlatL programs, initially embedding the runtime and generating C ABI wrappers. Explicitly deferred; not part of current FFI work.

- [FFI5 — VM Integration](FFI5_VM_INTEGRATION.md)

- [FFI8 — VM ABI coverage and lifecycle regression tests](FFI8_VM_ABI_COVERAGE.md)

- [FFI9 — Error Handling and Resource Lifecycle](FFI9_ERROR_HANDLING_LIFECYCLE.md)
- [FFI10 — Concurrency and Stress Regression](FFI10_CONCURRENCY_STRESS.md)

- [FFI11 — ABI and Platform Compatibility](FFI11_ABI_PLATFORM_COMPATIBILITY.md)

- [FFI12 — ABI Layout and Numeric Boundaries](FFI12_ABI_LAYOUT_NUMERIC_BOUNDARIES.md)

- [FFI13 — Opaque C Struct Pointer Interoperability](FFI13_OPAQUE_STRUCT_POINTER_INTEROP.md): validates C-owned structure allocation, opaque pointer transport, accessor calls, and explicit destruction without introducing by-value aggregate ABI semantics.
- [FFI14 — ELF Exported Symbol Discovery](FFI14_ELF_SYMBOL_DISCOVERY.md): adds bounds-checked Linux/Android ELF dynamic-symbol enumeration, metadata objects, exact lookup, substring filtering, and symbol existence checks.
- [FB7-v32 — Implicit #main Completion Before Handler Blocks](../FB7-v32-PLAN.md): prevents an unterminated `#main` from falling through into following local `#or` handlers; preserves the existing GUARD transfer semantics and adds FB6/FB7 regression coverage.
