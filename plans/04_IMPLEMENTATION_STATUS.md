## DBLM indexCheck Performance Optimization — Stage1005

- Replaced non-unique expected-posting lookup (`MDB_SET` + duplicate scan)
  with exact `MDB_GET_BOTH` lookup for the `(index key, primary key)` pair.
- Reused the existing primary cursor for second-pass primary-key lookups
  instead of issuing a separate `mdb_get()` per stored posting.
- Hoisted `mdb_env_get_maxkeysize()` out of the per-record loops.
- Kept both integrity passes and the same LMDB snapshot; unique-index lookup
  retains its existing `MDB_SET` plus value comparison.
- Runtime validation pending; see
  [1005_DBLM_INDEXCHECK_PERFORMANCE.md](1005_DBLM_INDEXCHECK_PERFORMANCE.md).

---

## DBLM Performance Diagnostics — Stage1004

- Added opt-in per-environment counters and monotonic timing for rebuild metadata
  reads, DBI registry lookup scans, catalog-cache requests/loader activity and
  copied definition bytes, plus `dblm.indexCheck` work.
- Emits a machine-readable `DBLM-PERF-DIAG` record to stderr when the final
  process-local handle for the environment closes.
- Added perf case #48, which runs the existing index-cache comparison with
  diagnostics enabled and a smaller default workload. Perf case #47 remains
  unchanged when the diagnostic environment variable is unset.
- No changes to index maintenance algorithms, transaction boundaries,
  durability, or persisted DBLM formats.
- Diagnostics are disabled by default; enabling them adds measurement overhead.
- Validation pending: rebuild and run
  `bin/run_tests 'perf[48]' --categ=perf -v -e -o`, then run normal tests with
  `FLAT_DBLM_PERF_DIAG` unset.

---

## DBLM write-path optimization — Stage981 (2026-12-14)

- READY JSON secondary-index maintenance now compares old/new extracted key
  sets and skips `mdb_del`/`mdb_put` for unchanged encoded index values.
- Unique-index preflight and online-rebuild journaling remain unchanged; the
  latter still records the full updated primary value even when index keys do
  not change.
- Added DBLM correctness case #203 and informational perf case #45 for
  individual autocommit updates with an unchanged indexed field.
- No transaction batching, API/persistent-format change, or durability change.
- Validation: #203 and #39 PASS; perf #42 and #45 PASS at 100K/10K. One local
  sample measured 18.964 s for changed indexed values and 20.260 s for unchanged
  indexed values, so no wall-clock improvement is claimed from these samples.
  Repeat on Termux with multiple rounds.

---

## DBLM Numeric Key Index Foundation — Stage970 (2026-12-14)

- Added `numericKeyIndex: 0|1` to `dblm.open()`; mode 1 requires Key Tags mode 1. Added `keyTagsMode` as a plural alias for `keyTagMode`, accepting both when values agree.
- Persisted the numeric mode in FKT3 settings while retaining FKT1/FKT2 compatibility. Shared handles reject a numeric-mode mismatch; reopening a numeric-enabled environment without the option is rejected.
- Created the reserved `__flat_dblm_numeric_keytags_v1` `MDB_DUPSORT` DBI and persisted `numericIndexState` (`BUILD_REQUIRED` until explicit backfill). `dblm.reset()` preserves the empty DBI and resets that state.
- Added the sortable signed-int64 encoding primitive (sign-bit flip + big-endian) and tests #187–193, including FKT2 migration and shared-handle mode compatibility.
- Deliberately did not add query planner use, posting writes, or `numericIndexBuild()` yet. Range/`between` queries remain on the existing correct dictionary-scan path until the next stage can build and publish a complete index.
- Validation: DBLM harness 184 PASS; eight additional cases (#78, #124, #125, #127–#130, #133) require the unavailable TF-PSA native static library. `make CC=clang flvm jwt=0` PASS; GCC strict syntax validation PASS; `make docs jwt=0 tls=0` PASS (89 sections). WASM/Emscripten not run because `emcc` is unavailable.

---

## DBLM Native core — Archive 875 (2026-12-12)

- Integrated the real vendored LMDB source under `external/lmdb/liblmdb/` into
  the optional `dblm` native module and WASM source manifest. `dblm=0` omits the
  dependency; `dbsl` remains independent.
- Added `dblm.open/close/get/set/del/has/sync/count`. Values use FlatL's
  binary-safe STRING representation, and `get` copies LMDB page data into the
  FlatL string pool before ending its read transaction.
- Added a process-wide canonical-path registry because LMDB forbids duplicate
  environment opens within one process. Per-VM handles share the environment
  and reference-count it; the final close releases the DBI and environment.
- Added 7 passing `test/cases/dblm` cases for environment lifecycle, CRUD,
  reopen persistence, same-VM shared handles, binary/NUL and large values,
  invalid handles and key-length validation. A worker-VM sharing test exposed
  a runtime scheduling failure and is deferred. Added native docs and an example.
- Validation: `bin/run_tests 'dblm[1-5,7-8]' -v -e` PASS (7/7); focused
  `dbsl[1,2,6,8,18,20]` PASS (6/6); `make docs jwt=0 tls=0` PASS (89 sections);
  `sh test/lmdb/run_all_probes.sh native` PASS (Stages 870–874 plus mmap/lock).
  Native `dblm=0` build passed and omitted `dblm` from `flvm --mods`.
- Emscripten compilation of the new FlatL adapter was not run because `emcc`
  is unavailable in this environment. The previously user-validated real
  Emscripten/Node probes establish LMDB filesystem feasibility, not adapter
  parity. Full FlatL suite not run.

Next: explicit transaction handles and cursors, then selector/JSON_QUERY APIs
and FLEditor-specific LMDB persistence/export.

---

## FLEditor runtime-wide Stop — Archive 702 (2026-12-07)

- FLEditor Stop now closes UIWeb first and requests runtime-wide cooperative
  CANCEL rather than DRAIN. DRAIN remains the programmatic `task.shutdown()`
  behavior for applications that want accepted work to finish naturally.
- The WASM runtime shutdown bridge now closes event admission and cancels queued
  event deliveries/subscriptions for both DRAIN and CANCEL. CANCEL also requests
  scheduler-owned cleanup for every nonterminal task, including CREATED,
  RUNNABLE, RUNNING and WAITING tasks.
- Cancellation cleanup remains safe-point/owner controlled. It releases VM state,
  wait registrations, Channel transactions/references, synchronization ownership,
  MQ delivery ownership and event-handler accounting before publishing CANCELLED.
- A synchronous native C call that does not return to a scheduler safe point cannot
  be asynchronously interrupted; diagnostics must keep shutdown visibly in progress.
- Validation: `make fleditor-shutdown-smoke fleditor-uiweb-smoke` PASS;
  `bin/run_tests flvm[41] -v -e` PASS (1/1); `bin/run_tests task[213-214] -v -e`
  PASS (2/2); `bin/run_tests mq[222] -v -e` PASS (1/1). Emscripten/WASM rebuild
  unavailable in this environment; full suite not run.

## MQ V1 Phase B3c — delayed retry and exponential backoff — Archive 601 (2026-12-04)

- Extended `mq.setRetryPolicy` with optional `retryDelay`, `backoff` and
  `maxRetryDelay` fields while retaining required `maxAttempts`. All values
  use existing FlatL NUMBER values; no new language or message type was added.
- `retryDelay` is the first retry delay in milliseconds (default `0`, preserving
  immediate retry). `backoff` is an integer multiplier from `1` to `1000`
  (default `2`); `maxRetryDelay: 0` means no explicit cap.
- Added an internal DELAYED queue state. Delayed retries continue consuming
  total capacity but are excluded from READY dispatch and READY count. At the
  monotonic deadline they are appended to the READY tail, so fresh READY work
  is not blocked and delayed retries do not jump ahead of already-ready work.
- Scheduler idle deadlines now include delayed MQ retries only when an eligible
  `mq/message` handler subscription can dispatch them. Due messages are promoted
  by the scheduler; no busy-wait or per-message thread is used.
- `FAIL`/`PANIC` retry behavior and the `maxAttempts` ceiling are unchanged.
  When the ceiling is reached, the message moves to NO_REPLY. With no policy,
  or with `retryDelay: 0`, prior immediate/default behavior is preserved.
  Explicit NACK remains an immediate consumer-controlled operation.
- Added FLVM #192 for delayed state/capacity/FIFO ordering and FLVM #193 for
  scheduler deadline promotion and transition to NO_REPLY after exhaustion.
  Extended FLVM #191 to validate all four options through the native API.
- Validation: `make -j2` PASS; focused
  `bin/run_tests 'flvm[179,184,187,188,189,190,191,192,193]' -v -e` PASS
  (9/9); `make docs` PASS (85 sections). Full suite not run.

## MQ V1 Phase B3b — FlatL retry policy configuration and FLVM #184 fix — Archive 600 (2026-12-04)

- Added public `mq.setRetryPolicy(queue, { maxAttempts })`, using a standard
  FlatL OBJECT and the existing queue retry primitive.
- Fixed FLVM #184 to reflect terminal NO_REPLY cleanup: it verifies the
  retained NO_REPLY entry and explicitly discards it before queue close.
- Added FLVM #191 for FlatL retry-policy configuration, including disabling
  retries with `maxAttempts: 0`.
- Validation: `make -j2` PASS; focused
  `bin/run_tests 'flvm[184,179,187,188,189,190,191]' -v -e` PASS (7/7).
  Full suite not run.

## MQ V1 Phase B1 — explicit ACK/NACK settlement — Archive 594 (2026-12-04)

- Added ownership-checked `mq.ack(queue, messageId)` and
  `mq.nack(queue, messageId, requeue)` to the queue storage, runtime API,
  FlatTaskNativeBridge and public native `mq` module.
- ACK permanently removes the addressed IN_FLIGHT message and releases queue
  capacity. NACK with `true` requeues the same message at the FIFO head while
  preserving its ID; NACK with `false` deletes it and releases capacity.
- Only the current IN_FLIGHT consumer task can settle a message. The payload
  copy already delivered to the VM remains consumer-owned after ACK.
- Added FLVM #186 for public FlatL ACK/NACK behavior and count/capacity state.
  Extended FLVM #185 so an MQ `task.spawnFor()` handler ACKs its own delivery,
  covering ownership through the event-handler task path.
- Validation: `make -j2` PASS; `make docs` PASS (84 sections);
  `bin/run_tests 'flvm[179,180,181,182,183,184,185,186]' -v -e` PASS (8/8).
  No full suite was run.
- Important remaining Phase B work: automatically move unsettled deliveries
  to NO_REPLY on task terminal states (OK/FAIL/PANIC/CANCEL), plus NO_REPLY
  inspection/recovery APIs and tests. Until then, an unsettled delivery remains
  IN_FLIGHT; this is a temporary gap against the approved final V1 contract.

Next: implement terminal-task NO_REPLY settlement, then NO_REPLY metadata and
payload inspection/requeue/discard operations.

---

## MQ V1 Phase A3c2 — scheduler-driven `task.spawnFor()` delivery — Archive 593 (2026-12-04)

- The scheduler now recognizes READY messages on a registered `('mq', 'message')`
  subscription as dispatchable work. MQ send publication wakes the scheduler.
- Event dispatch claims a FIFO MQ message, builds the standard FlatL object
  `{messageId, payload}`, creates the handler task in CREATED state, transfers
  delivery ownership from the temporary subscription token to the handler task
  ID, then makes the task runnable.
- If handler task creation/dispatch fails, the claimed message is returned to
  READY. MQ message delivery is not copied into a generic independent event
  queue. Existing `serial` / `parallel` and `maxActive` accounting is reused.
- Added `flvm#184` for scheduler-driven handler execution and `flvm#185` for
  the public FlatL `task.spawnFor(queue, 'mq', 'message', #handler, options)`
  API end-to-end. Both validate the ordinary envelope object; #184 explicitly
  releases its IN_FLIGHT delivery because ACK/NACK are not yet implemented.
- Validation: `make -j2` PASS; `make docs` PASS (84 sections); focused
  `bin/run_tests 'flvm[179,180,181,182,183,184,185]' -v -e` PASS (7/7).
  No full suite was run.

Next: Phase B ACK/NACK and terminal-task `NO_REPLY` settlement, then task-held
queue references, blocking scheduler-aware send/receive, FIFO waiters and
wait-graph integration. MQ V1 is not complete.

---

## MQ V1 Phase A3c1 — single `task.spawnFor()` subscription registration — Archive 592 (2026-12-04)

- Added reserved MQ event-source validation for `sourceKind = 'mq'` and
  `eventName = 'message'`. The source queue must exist in the same runtime.
- Enforced the user-approved V1 rule: one MQ message subscription per queue.
  A duplicate subscription is rejected; after unsubscribe, a new subscription
  may be registered. Existing socket/other event sources are unaffected.
- The subscription retains the existing event options: `serial` or `parallel`,
  with `maxActive` limiting parallel handler concurrency. Actual queue-driven
  scheduler dispatch and envelope delivery are not yet implemented.
- Added FLVM test #183 for registration, duplicate rejection, unsubscribe and
  queue close.
- Validation: `make -j2` PASS; `bin/run_tests 'flvm[179,180,181,182,183]' -v`
  PASS (5/5). No full suite was run.

Next: scheduler-driven MQ queue dequeue/wakeup and delivery of the ordinary
`{messageId, payload}` object to the subscribed handler, preserving IN_FLIGHT
ownership and `maxActive`. ACK/NACK/NO_REPLY and blocking receive remain later
Phase A/B work.

---

## MQ V1 Phase A3b — public `mq.tryReceive()` envelope — Archive 590 (2026-12-04)

- Added `mq.tryReceive(queue)` to the public `use native mq` module and
  FlatTaskNativeBridge. Empty queues return `null`; successful delivery
  returns `{messageId, payload}` and moves the message to `IN_FLIGHT`.
- Added FLVM test #182 for envelope fields, payload preservation and the
  empty-queue path. The message remains IN_FLIGHT because ACK/NACK are Phase B.
- Validation: `make -j2` PASS; `bin/run_tests 'flvm[182]' -v` PASS (1/1).
- User-approved next API decision: `task.spawnFor(queue, 'mq', 'message',
  #handler, {mode:'serial'})` delivers the exact same envelope as
  `mq.receive()` / `mq.tryReceive()`. Both paths share ACK/NACK semantics; a
  handler ending without settlement transitions the delivery to `NO_REPLY`.
  No `while true` polling worker is required. This event-source integration is
  documented in Plan 151 but is not implemented yet.

Next: add the MQ `message` event source and broker wakeup/delivery ownership,
then task-held queue references and cleanup. Blocking send/receive, ACK/NACK,
waiters and wait-graph integration remain pending.

---

## MQ V1 Phase A3a — public native module slice — Archive 589 (2026-12-04)

- Added built-in `use native mq` registration and native dispatch.
- Added task-bridge operations for `mq.create`, `mq.trySend`, `mq.count`,
  `mq.drop`, `mq.sendLock`, `mq.sendUnlock` and `mq.close`.
- `mq.trySend` returns `false` for full/send-locked queues and does not wait.
- Added native capability metadata: MQ is THREAD_SAFE; runtime operations
  serialize registry transitions under the runtime lock.
- Added FLVM test #181 that compiles and executes a FlatL program through
  `flat_runtime_run_scheduled()`, covering capacity, send-lock, drop and close.
- Focused validation: tests #179–#181 PASS (3/3); `make -j2` PASS;
  `make docs` PASS (84 sections).
- WASM source manifest includes `mod_mq.c`; `emcc` is unavailable in this
  environment, so an actual WASM link remains unverified.

Still pending: `mq.send` / `mq.receive` scheduler suspension, `mq.tryReceive`
and delivery envelope, task-held queue references, task-terminal send-lock
cleanup, FIFO waiters/wakeups, wait-graph integration, full `close-busy`
accounting, ACK/NACK and NO_REPLY lifecycle. MQ V1 is not complete.

---

## MQ V1 Phase A2 — runtime registry and host API — Archive 588 (2026-12-04)

- Added a runtime-owned MQ registry with monotone runtime-local queue IDs and
  host-facing APIs in `include/flat_mq_runtime.h`: create, send/try-send,
  receive/try-receive, count, non-destructive get, READY-only drop, state,
  send-lock/unlock and close.
- Runtime API calls serialize registry access under the scheduler mutex; the
  bounded storage primitive retains its own queue-owned payload pools and
  synchronization. MQ remains separate from Channels, scheduler ready queues
  and `task.spawnFor()` event queues.
- Direct runtime destruction rejects live MQ registry entries; explicitly
  closed queues invalidate their IDs. Scheduled-run teardown reclaims remaining
  MQ entries after task cleanup.
- Added `flvm#180` for runtime registry and lifecycle forwarding.
- Validation: `make -j2` PASS; `bin/run_tests 'flvm[179,180]' -e` PASS (2/2);
  `make docs` PASS (84 sections). Full FLVM suite not run.
- Still pending in Phase A: public `use native mq` module, task-held handle
  references and spawn rollback, terminal producer-lock cleanup, scheduler-aware
  FIFO send/receive waiters, wait-graph edges, Channel transaction guard and
  complete close-busy rules for references/waiters. ACK/NACK and NO_REPLY remain
  Phase B.

## Sync Phase II RWLock poison recovery and wait-graph coverage — Archive 559 (2026-12-03)

- Corrected the recovery lifecycle to match Plan 150: an abandoned writer leaves
  the lock `POISONED`; a subsequent exclusive `rwWriteLock()` obtains recovery
  ownership and reports `RECOVERING`; `rwRecover()` is accepted only from that
  owner; the successful `rwWriteUnlock()` commits recovery and returns the lock
  to `UNLOCKED`. If the recovery owner terminates before unlock, cleanup poisons
  the lock again.
- While poisoned, queued readers are woken without ownership so their retried
  calls report `sync.rw.poisoned`; queued writers can obtain exclusive recovery
  ownership. Readers cannot enter during recovery.
- RWLock writer waits now publish wait-graph edges to every active reader and
  writer, plus all FIFO predecessors. This closes the missing dependency edge
  to non-head readers and queued predecessors.
- Expanded `sync[10]` to verify abandoned writer poisoning, `RECOVERING`,
  successful recovery commit, and abandoned-reader cleanup in both cooperative
  and native worker-pool modes.
- Validation: `make -j2` PASS; `bin/run_tests 'sync[10]' -v -e` PASS
  (cooperative and worker-pool); broader sync regressions and docs are recorded
  below after execution. Full FLVM suite not run.

## Sync Phase II RWLock reference-lifecycle fix and first integration test — Archive 558 (2026-12-03)

- Fixed stale RWLock task references: references registered when child tasks use
  a lock are now released on every terminal/destroy path (completed, failed,
  cancelled and explicit task destruction), matching Mutex/Resource Lock handle
  lifetime behavior. This resolves `sync.rwClose()` incorrectly returning
  `sync.rw.close.busy` after all child users have finished.
- Added `sync[10]`, a focused integration test running in both cooperative and
  native worker-pool modes. It checks concurrent readers, writer-before-later-
  reader FIFO ordering, successful nonblocking TryReadLock, and a failed
  nonblocking TryWriteLock while another task owns a read lock; it also closes
  the handle after child task completion.
- Validation: `make -j2` PASS; `bin/run_tests 'sync[10]' -v -e` PASS;
  `bin/run_tests sync -v -e` PASS (10/10); `make docs` PASS (84 sections).
- Remaining before RWLock closure: dedicated tests for writer poisoning/recovery,
  owner cancellation/terminal cleanup, multiple-reader wait-graph edges,
  explicit queued waiter cancellation, deterministic FIFO/batching without
  timing assumptions, and worker-pool stress/sanitizer coverage. Barrier stays
  deferred until these checks pass.

## Sync Phase II RWLock lifecycle — Archive 557 (2026-12-03)

- Extended task-terminal cleanup beyond queued waiters and pre-resume handoffs:
  every read ownership held by a terminating task is released automatically.
- If a terminating task still owns the exclusive write lock, ownership is
  released and the RWLock is marked `POISONED`. Explicit `sync.rwRecover()` is
  required before new acquisitions can proceed.
- RWLock waiter dependency metadata is cleared on cancellation/termination and
  handoff, preventing stale generic blocker edges from surviving a wait.
- Validation: `make -j2` PASS; `bin/run_tests sync -v -e` PASS (9/9 Phase I
  regressions); `make docs` PASS (84 sections). These existing tests do not
  exercise RWLock directly. Dedicated RWLock lifecycle and multi-owner
  wait-graph tests remain pending; do not treat RWLock as fully validated yet.

## Sync Phase II RWLock scheduler handoff — Archive 556 (2026-12-03)

- Added scheduler-aware contended `rwReadLock` and `rwWriteLock`: tasks are
  placed in `WAITING`, removed from the ready queue and resumed through the
  runtime dispatch wake path; native worker threads are not parked.
- Added one FIFO queue for readers and writers. When the lock becomes idle, a
  writer at the head is granted alone; a consecutive reader batch at the head
  is granted together. Later readers cannot bypass a queued writer.
- Unlock performs direct ownership handoff before waking the task. The resumed
  native call consumes the matching handoff and completes successfully. Try
  operations remain nonblocking and cannot bypass queued waiters.
- Added wait-queue and pre-resume handoff cleanup for task cancellation or
  termination. This is limited to waiters/handoffs; cleanup of ordinary active
  ownership, abandoned-writer poisoning and full wait-graph accounting remain
  for the next step.
- Validation: `make -j2` PASS; `bin/run_tests sync -v -e` PASS (9/9 Phase I
  regression tests). No dedicated RWLock contention test exists yet, so the new
  scheduler path is compiled but not yet covered by a dedicated integration
  test. Worker-pool stress and full lifecycle/poison semantics remain pending.

## Sync Phase II RWLock core — Archive 555 (2026-12-03)

- Connected all ten `sync.rw*` bridge callbacks to the runtime. Implemented
  runtime-owned creation, read/write ownership, unlock, state, recovery and
  close, including handle validation and reader/writer exclusivity.
- Implemented uncontended acquisition and nonblocking busy results. A reader
  cannot acquire recursively or upgrade to a writer; a writer cannot recursively
  acquire or acquire while readers are active. `rwState()` reports `UNLOCKED`,
  `READ`, `WRITE` or `POISONED`.
- Validation: `make -j2` PASS; `bin/run_tests 'sync[1-9]' -v -e` PASS (9/9).
  The existing Phase I sync suite is regression coverage only; dedicated RWLock
  runtime tests are still pending.
- Explicitly incomplete: contended `rwReadLock`/`rwWriteLock` currently return
  the busy result instead of suspending the FlatL task. FIFO batching, scheduler
  handoff, wait-graph integration, task-reference pinning, abandoned-owner
  cleanup/poisoning and worker-pool RWLock tests are assigned to Archive 556/557.
  Do not treat Archive 555 as the completed Phase II RWLock implementation.

## Sync Phase II RWLock foundation — Archive 554 (2026-12-03)

- Added the runtime-owned RWLock data model: reader owners, exclusive writer,
  poison/recovery flags, unified FIFO waiter queue and task references.
- Added task wait/handoff slots and runtime teardown reclamation for RWLock
  records and all nested allocations.

## Sync Phase I closure and Phase II approval — Archive 553 (2026-12-03)

- User confirmed `make rebuild` completed with `fleditor-wasm` and successfully ran `resource_lock.fl` and `sync_lifecycle.fl` in the FLEditor browser. Combined with `sync` 9/9, focused `sync[3]` and `flvm[178]`, stress, sanitizer and no-pthreads shim results, Phase I is closed.
- Phase II design/API is approved in [Plan 150](150_SYNC_PHASE_II_RWLOCK_BARRIER_DESIGN.md). The user confirmed `sync.brGen()` and `sync.brState()`, no `brReset()`, fixed task-ID cohort, participant-only `brWait()`, observer-readable state/generation, automatic successful generation reuse and permanent `BROKEN`.
- Next implementation step: `sync.rw` Read/Write Lock. Barrier follows after RWLock focused lifecycle and worker-pool tests.
- This checkpoint updates design/status only; no `rw` or `br` runtime implementation is claimed.

## Resource Lock key-lifetime and FLVM harness correction — 2026-12-03

- Fixed `sync.rlLock`/`sync.rlTryLock`/`sync.rlUnlock` retaining string-key pointers into the temporary parsed `FlatValue` array. Keys are copied into owned storage for the runtime callback and released on success and failure.
- Fixed `flvm#178` test wiring: its reduced fixture was being run with the expanded `sync#003` C harness. Added a dedicated Makefile target using the matching FLVM harness; `sync#003` continues using its own expanded harness.
- Validation: `make -j2` PASS; `bin/run_tests 'sync[3]' -v -e` PASS; `bin/run_tests 'flvm[178]' -v -e` PASS. Both cases cover cooperative and native worker-pool execution; the FLVM case also checks one-shot, examples and cancellation paths.
- This is not a full-suite result. Full `sync`/FLVM suites were not run.

## Sync Phase I Step 8 checkpoint — Archive 551 (2026-12-03)

- Added `sync#008`: four child tasks contend on Mutex, Resource Lock and Named Lock while sharing WaitGroup, Once and Atomic; each runtime is checked and destroyed. The case repeats five times in cooperative and native worker-pool modes.
- The stress harness accepts `FLAT_SYNC_STRESS_ROUNDS` (1–100). ASan+UBSan run: ten rounds per mode, leak detection enabled, PASS. TSan run: five rounds per mode, PASS with no race report.
- Added `sync#009`: compiles and executes the Phase I integration program through the `__EMSCRIPTEN__` single-thread shim with no pthread linkage; all six primitives pass cooperatively. `make test-emscripten-no-pthreads` also PASS.
- Actual Emscripten WASM linking and FLEditor browser execution remain unverified because `emcc` is not installed in this environment. Phase I is not yet complete. Full `sync` and FLVM suites were not run.
- See [Plan 149](149_SYNC_STRESS_SANITIZER_PORTABILITY.md).

## Sync Phase I checkpoint — Archive 550 (2026-12-03)

- Completed Step 7 cross-primitive lifecycle audit for Mutex, Named Locks, Resource Locks, WaitGroup, Once and Atomic.
- Found that unclosed Once and Atomic registry entries were reclaimed by `flat_runtime_run_scheduled()` rather than by `flat_runtime_destroy()`. Moved their final cleanup into the runtime destructor so direct-host and scheduled-run teardown share one ownership path; WaitGroup cleanup was already in the destructor.
- Added `sync#007`: pairwise unique runtime-local numeric handle IDs, mixed Mutex/Resource/Named Lock use, WaitGroup terminal summary, Once exactly-once initialization, Atomic shared updates and direct runtime destruction with intentionally unclosed WaitGroup/Once/Atomic handles.
- Validation: `make -j2` PASS; `bin/run_tests 'sync[7]' -v -e` PASS (1/1; cooperative and native worker-pool); `make fleditor-examples-smoke` and `make docs` recorded after execution. Full `sync` and FLVM suites were not run by design. ASan/UBSan, TSan and Emscripten/WASM validation remain Step 8.
- Archive ZIPs do not contain `.git`; branch/commit/uncommitted-change checks are unavailable in this source snapshot.

## Networking checkpoint — archive 518 (2026-12-01)

- Added FLEditor Remote Tunnel selected outbound TCP route configuration: a separate enable switch and up to 64 exact host/IP + inclusive port-range rules. DNS names are case-insensitive and ignore one trailing dot; bracketed IPv6 is normalized; invalid/wildcard/suffix entries, reversed port ranges and duplicates are rejected or normalized.
- Added Settings → Networking UI for adding/removing rules and displaying the saved route policy. The rules are stored in the Remote Tunnel profile and do not alter local simulator settings.
- Added deterministic browser-side policy tests for exact DNS/IP/IPv6 matching, port ranges, disabled routing, invalid entries, duplicate entries and the 64-rule bound.
- Validation: `make fleditor-networking-smoke` PASS; `make fleditor-theme-smoke` PASS; `make fleditor-smoke` PASS; `make fleditor-examples-smoke` PASS (35 examples); `bin/run_tests 'flvm[157-169]' -v -e` PASS (13/13); `make -j2 all` PASS; `bin/gen_doc_site` PASS (82 sections). The `make docs` wrapper itself could not execute its `chmod` step in this extracted container (`Operation not permitted`), so the already-built documentation generator was run directly and completed successfully.
- Explicit boundary: this archive persists and tests route selection policy, but it does not yet steer program TCP sockets through FLT1. Existing TCP connects continue to use the local simulator. Plan 127 records the next transport bridge work. The archive has no `.git` metadata, so branch/commit/uncommitted-change checks were unavailable.

## Archive 439 — native sockets TCP documentation and paired examples

- Expanded `doc_src/natives/sockets.md` with the full registered TCP native inventory and individual API reference for all 11 `tcp*` functions.
- Added TCP-specific event payload and byte-stream semantics, DNS/connect deadline behavior, bounded queue/backpressure, half-close, cancellation, runtime task and native-only platform notes.
- Added `examples/raw_tcp_client_echo.fl`, paired with `examples/raw_tcp_server_echo.fl`, for a separate FlatL TCP client/server echo demonstration.
- Both TCP examples compile with `bin/flc`; new `flvm#118` keeps this compile check in the repository test runner. `make all -j2` PASS, `make docs` PASS (55 sections), and `flvm[107-118]` PASS (12/12; 1280 discovered).
- No transport implementation or native signatures changed. Termux validation of the example pair remains pending.

# Task Runtime — stadiul implementării

**Ultima actualizare:** 2026-11-29  
**Arhivă de referință:** `flatL-main-423-websocket-allocation-fault-recovery-and-raw-sockets-roadmap.zip`
**Arhivă curentă:** `flatL-main-476-runtime-virtual-udp-bridge.zip`  
**Baseline de proiect:** `flatL-main(57).zip`

## Networking checkpoint — archive 438 (2026-11-29)

- Added `flvm#117`: 12 repeated runtime lifecycles, each with both DNS resolver workers holding dequeued jobs before `getaddrinfo()`. One peer is closed while its worker owns the job; the test verifies exactly one `close` and no `error`, then destroys the runtime while both workers remain held.
- This exercises repeated stop/broadcast/join with both resolver workers active and peer cleanup racing with worker ownership. Test controls remain exclusive to `FLAT_RUNTIME_TESTING`; no production TCP API or runtime behavior was changed.
- Validation: `make all -j2` PASS; `make docs` PASS (55 sections); `flvm[107-117]` PASS (11/11); `flvm#117` passed 30 additional consecutive direct executions; `flvm#15` PASS; `flvm[071-074]` PASS (4/4); `flvm[085-090]` PASS (6/6); `flvm[091-106]` PASS (16/16). 1279 tests are discovered. The archive was extracted cleanly and `make all -j2`, `make docs`, and `flvm[107-117]` passed again. Termux validation of `flvm#117`, Windows runtime validation, and full-suite validation remain open.

## Networking checkpoint — archive 437 (2026-11-29)

- Added `FLAT_RUNTIME_TESTING`-only controls that pause a resolver worker after it dequeues a DNS job and before `getaddrinfo()`, and expose the count of workers currently owning dequeued jobs. Production builds do not compile these controls.
- Added `flvm#116`: close a peer while its DNS job is owned by a paused worker, then release the worker and verify the peer receives exactly one `close` and no late `error`; the worker must finish without resurrecting the peer.
- Added a second `flvm#116` scenario that destroys the runtime while a worker owns a dequeued job. Teardown wakes the worker, joins it, and only then releases resolver state.
- Validation: `make -j2 all` PASS; `make docs` PASS (55 sections); `flvm[107-116]` PASS (10/10); `flvm#116` passed 10 additional consecutive executions; `flvm#15` PASS; `flvm[071-074]` PASS (4/4); `flvm[085-090]` PASS (6/6); `flvm[091-106]` PASS (16/16). 1278 tests are discovered. Termux execution of `flvm#116`, Windows runtime validation, full-suite validation, and an actual OS-blocked `getaddrinfo()` teardown test remain pending.

## Networking checkpoint — archive 435 (2026-11-29)

- Added a test-only resolver pause gate under `FLAT_RUNTIME_TESTING`; production builds do not expose or compile the gate state/API.
- Added `flvm#114`: hold both resolver workers, enqueue exactly 32 `localhost` connects, verify the 33rd request is rejected synchronously and both output IDs remain zero, then release the workers and verify every admitted request publishes exactly one terminal error and close event.
- This exercises the queue's actual 32-waiting-job boundary deterministically without relying on DNS scheduling races. The test uses a recently released loopback port so successful resolution leads to a refused connection and a terminal event.
- Validation: `make all -j2` PASS; `make docs` PASS (55 sections); `flvm[107-114]` PASS (8/8); `flvm#114` passed five additional consecutive executions; `flvm#15` PASS; `flvm[071-074]` PASS (4/4); `flvm[085-090]` PASS (6/6); `flvm[091-106]` PASS (16/16). 1276 tests are discovered. Clean archive extraction validation and Termux execution of `flvm#114`, Windows runtime validation, cancellation/teardown race injection and the full suite remain pending.

## Networking checkpoint — archive 434 (2026-11-29)

- Made `flvm#112` portable to Termux by binding its local listener to `127.0.0.1` while retaining `localhost` for the client hostname-resolution path. Kept a line-number diagnostic on assertion failures and removed the unused helper/variable warnings.
- Added `flvm#113`: 16 simultaneous `localhost` client connects exercise both resolver workers and the bounded queue; the test verifies unique client/accepted-peer IDs and source IDs, maps accepted peers by distinct payload bytes rather than relying on resolver completion order, and checks bidirectional delivery.
- Updated raw TCP docs, implementation status and roadmap to record the fallback/deadline state, Termux loopback constraint and concurrent-client coverage.
- Validation in this checkpoint: `make all -j2` PASS; `make docs` PASS (55 sections); `flvm[107-113]` PASS (7/7); `flvm#15` PASS; `flvm[071-074]` PASS (4/4); `flvm[085-090]` PASS (6/6); `flvm[091-106]` PASS (16/16); `flvm#113` passed six consecutive executions locally. 1275 tests are discovered. The full suite, Termux execution of `flvm#113`, Windows runtime validation and deterministic transport fault injection remain pending.

## Networking checkpoint — archive 433 (2026-11-29)

- DNS results are copied into a bounded list of up to 16 unique IPv4/IPv6 candidates owned by the TCP peer. Resolver list memory is released after copying; peer candidate storage is released on close, timeout, failure, or runtime teardown.
- Candidate attempts are nonblocking. Immediate failures advance synchronously to the next candidate; asynchronous connect errors remove and close the failed descriptor, then register the next candidate with the same peer ID/source ID. The original monotonic connect deadline is preserved across every attempt.
- `open` is published only when one candidate connects. If all candidates fail, the peer is removed and receives one `error` (`operation='connect'`) followed by `close`. Timeout still terminates the entire operation with `category='timeout'`.
- Added deterministic two-address loopback fallback coverage to `flvm#112`: the first candidate targets a recently released local port and the second targets an active local listener.
- Validation: `make all -j2` PASS; `make docs` PASS (55 sections); `flvm#15` PASS; `flvm[107-112]` PASS (6/6); `flvm[071-074]` PASS (4/4); `flvm[085-090]` PASS (6/6); `flvm[091-106]` PASS (16/16); `flvm#112` passed five additional consecutive repetitions. 1274 tests are discovered; the full suite, full Emscripten link, and Windows runtime validation were not run.

## Networking checkpoint — archive 432 (2026-11-29)

- Added optional `timeoutMs` to `sockets.tcpConnect(host, port, timeoutMs?)`; default is 10,000 ms and the accepted maximum is 300,000 ms. The same monotonic deadline covers asynchronous DNS resolution and the nonblocking TCP handshake.
- Added a runtime-owned connect timer worker. Expired resolving/connecting peers are removed under the TCP registry mutex, any registered descriptor is removed and closed, and the source receives one `error` (`operation='connect'`, `category='timeout'`) followed by `close`.
- `tcpClose()` continues to cancel pending work by runtime-scoped peer ID. Resolver workers only re-find peers by ID after `getaddrinfo()`, so a timeout/close cannot resurrect a removed peer. Runtime destruction stops/joins the timer and resolver workers before tearing down the I/O service and registry.
- Added a `FLAT_RUNTIME_TESTING`-only pending-connect fixture and extended `flvm#112` to verify timeout error payload and `error`-then-`close` order deterministically. The test-only hook is not part of the production FlatL API.
- Validation: `make all -j2` PASS; `make docs` PASS (55 sections); `flvm#15` PASS; `flvm[107-112]` PASS (6/6); `flvm[071-074]` PASS (4/4). `flvm#112` includes actual `localhost` DNS/loopback exchange and deterministic deadline-expiry coverage. Full default suite, full Emscripten link and Windows runtime validation remain open.
- Retrying alternate DNS addresses after asynchronous connect failure remains pending.

## Networking checkpoint — archive 431 (2026-11-29)

- Added a runtime-owned bounded asynchronous DNS queue for TCP clients: two resolver workers and at most 32 queued jobs. Numeric IPv4/IPv6 addresses still use the direct nonblocking connect path. Hostnames resolve with `getaddrinfo()` off the VM and I/O callback threads.
- Resolver jobs own a bounded hostname copy and retain only the runtime peer ID. `tcpClose()` removes the peer; queued jobs are skipped and an in-flight OS resolver result is discarded after rechecking the registry. `getaddrinfo()` itself cannot be interrupted. Runtime teardown signals and joins resolver workers before destroying the I/O service and peer registry.
- Added `flvm#112` for `localhost` resolution over IPv6 loopback and bidirectional binary delivery; it also closes a second resolving peer before teardown.
- Validation: `make rebuild-native -j2` PASS; `make all -j2 http=0` PASS; restored default `make all -j2` PASS; `make docs` PASS (55 sections); `flvm#15` PASS; `flvm[107-112]` PASS (6/6); `flvm[071-074]` PASS (4/4); `flvm[091-106]` PASS (16/16); `flvm#112` passed five additional consecutive executions. Full 1274-test suite, full Emscripten link, and Windows runtime validation remain open.
- Connect deadlines/timeouts and fallback across multiple resolved addresses remain pending.


## Networking checkpoint — archive 429 (2026-11-29)

- Fixed the `flvm#15` link regression introduced by the TCP runtime lifecycle reference. Its focused lifecycle build now explicitly defines `FLAT_RUNTIME_DISABLE_TCP`, because that test intentionally links `flat_runtime.c` without the TCP transport implementation. Production and full VM builds retain normal TCP teardown.
- Completed bounded TCP inbound `WAIT` backpressure. When the event broker returns `-2`, the peer retains the exact read chunk (maximum 16 KiB), pauses READ readiness, and keeps any already-queued WRITE readiness active. The event broker's `flat_runtime_event_next()` notifies the existing TCP registry after a receive event is consumed; the registry retries the retained chunk and restores READ readiness only after successful publication. Remaining bytes stay in the OS receive buffer while reads are paused.
- `ERROR` overflow (`-3`) remains a hard error and closes the peer; allocation or readiness re-registration failures also close with an explicit error. No TCP stream bytes are silently discarded on normal `WAIT` backpressure.
- Extended `flvm#108` to fill the default 256-event receive queue, send a binary chunk while full, drain the queue, and verify that the retained chunk arrives byte-exactly after the queue frees capacity. The test exercises the actual TCP loopback path and the event broker consumer notification.
- Restored executable mode for shell scripts invoked directly by test cases, including `flvm#84`'s WASM capability gate. This prevents false failures after extracting an archive whose mode metadata was not preserved.
- Validation: `make all -j2` PASS; `make docs` PASS (55 sections); `flvm#15` PASS; `flvm[107-110]` PASS (4/4); `flvm[071-090]` PASS after restoring executable mode for `flvm#84` (20/20); `flvm[091-110]` PASS (20/20); `flvm#108` passed 10 additional consecutive repetitions. Full default suite was not completed in this environment. Full `emcc` WASM link and Windows runtime validation remain unavailable here.

## Networking checkpoint — archive 428 (2026-11-29)

- Fixed the browser-WASM link failure introduced by the native-host TCP bridge. `flat_runtime.c` now compiles the raw-TCP task-bridge callback declarations, implementations, bridge assignments, and runtime TCP destruction only for non-WASM builds. In browser WASM the task bridge leaves these optional callbacks unset, so `sockets.tcp*` reports the existing runtime-capability error rather than requiring native TCP symbols.
- Moved the `FlatRuntimeTcp *tcp` local declaration into the native-only branch of `flat_runtime_tcp_get()`, removing the unused-variable warning under `FLAT_WASM_BUILD`.
- Validation: `make all -j2` PASS; `bin/run_tests 'flvm[107-110]' -v -e` PASS (4/4); `make docs` PASS (55 sections). A compile-only `FLAT_WASM_BUILD` compile of `src/common/flat_runtime.c` using Emscripten API stubs PASS, and `nm -u` confirms the resulting object has no unresolved `flat_runtime_tcp_*` symbols. `emcc` is not installed in this environment, so a full `make fleditor-wasm` link has not been run here; the original linker failure path is specifically removed.
- No native TCP behavior or native-host API semantics changed. Browser WASM still does not support arbitrary TCP sockets. Full default suite and Windows runtime validation were not run.

## Networking checkpoint — archive 427 (2026-11-29)

- Archive 427 exposes the runtime-owned TCP server path through the native `sockets` module: `tcpListen`, `tcpSource`, `tcpBoundPort`, `tcpStop`, `tcpSend`, `tcpShutdownWrite`, `tcpClose`, `tcpPeerState`, and `tcpListenerState`. `tcpSend` accepts binary-safe FlatL strings and reports bounded backpressure as `false`.
- Added `examples/raw_tcp_server_echo.fl`. `flvm#109` tests listener/source/ephemeral-port/state calls through a FlatL VM; `flvm#110` connects a real loopback TCP client and verifies an echo containing NUL and `0xff`, with connection and receive callbacks dispatched through `task.spawnFor`.
- The `sockets` module is now built independently of optional HTTP: raw TCP natives remain available with `http=0`, while WebSocket handlers remain conditional. `make rebuild-native -j2 http=0` PASS and `flvm[109-110]` PASS (2/2) in that configuration; default `make rebuild-native -j2` PASS as well.
- Default-build validation: `flvm[107-110]` PASS (4/4); `flvm[075-076]` PASS (2/2); WebSocket/runtime regressions `flvm[091-096]` PASS (6/6), `flvm[097-102]` PASS (6/6), and `flvm[103-110]` PASS (8/8). `flvm#110` passed 10 additional consecutive repetitions before the final build split. `make docs` PASS (55 sections), and `examples/raw_tcp_server_echo.fl` compiles.
- Full default suite (1272 discovered) was not run. Windows runtime validation, TCP client connect/async DNS, inbound event pause/retry and UDP remain pending.

## Networking checkpoint — archive 426 (2026-11-29)

- Archive 424 defined the raw TCP/UDP API/lifecycle contract and deferred Sync Primitives design. Archive 425 added the low-level nonblocking TCP transport and bounded ring buffer.
- Archive 426 adds `FlatRuntimeTcp`, a lazily created runtime-owned raw TCP listener/accepted-peer registry with its own `FlatIoService`, separate from the WebSocket registry. Socket event source IDs use the existing runtime-wide allocator. The raw TCP sources are part of the core build and do not depend on optional HTTP.
- The C runtime API now supports listener creation/source lookup/stop, accepted-peer IDs, binary-safe receive events, bounded queued sends, partial-write flushing, write-half shutdown, peer close and state inspection.
- Event flow uses `sourceKind='socket'`: listener `connection` payloads include listener/socket/source IDs and local/remote address metadata; peer sources publish `open` (the existing one-shot null notification), `receive` (including EOF), `close`, and an overflow `error` when event publication is refused. The peer's metadata is in the listener `connection` event. No FlatL native API or TCP client-connect path is exposed yet.
- Outbound limits are 1 MiB per peer and 16 MiB runtime-wide. Inbound event publication is bounded by the existing event broker; if publication fails, the peer is closed with an overflow diagnostic instead of silently losing stream bytes. A pause/retry mechanism remains future work.
- `flvm#108` validates listener registration, connection event, binary receive including embedded NUL/0xff, queued server reply, remote EOF, explicit close, and runtime teardown of a second accepted peer that is deliberately left open.
- Focused validation: `make rebuild-native -j2` PASS; `make rebuild-native -j2 http=0` PASS (followed by restoring the default build); `bin/run_tests 'flvm[107-108]' -v -e` PASS (2/2) both with HTTP disabled and default; `flvm[058-074]` PASS (17/17); WebSocket/runtime regression tests `flvm[085-099]` PASS (15/15), `flvm[100]` PASS (1/1), `flvm[101]` PASS (1/1), and `flvm[102-108]` PASS (7/7); `flvm#108` passed 10 additional consecutive runs; `make docs` PASS (55 sections). The full default suite (1270 discovered) was not run.
- Windows Winsock runtime validation, asynchronous DNS, TCP client connect, FlatL `sockets.tcp*` natives, and UDP remain pending.

## Current checkpoint — archive 352 (2026-11-28)

- Archive 351 FLEditor WASM Task/Channel integration is validated by the user: `make fleditor-wasm-test` passed on Termux, including the Node.js WASM Task/Channel smoke for inventory, rollback and task results; the user also ran all three examples successfully in the FLEditor browser UI.
- Archive 352 implements general block-scoped panic wildcard handlers (`#panic.#target.any`). Resolution order is exact fault-site handler, faulting block `.any`, caller-block `.any` handlers from nearest outward, then global `#panic.any`.
- Added `panic[7-9]` for current-block native panic, nested-call caller recovery and explicit `PANIC`; added `flvm[57]` to validate recovery inside a spawned task VM.
- Focused validation: `make all -j2` PASS; `bin/run_tests 'panic[1-9]' -v -e` PASS (9/9); `bin/run_tests 'flvm[57]' -v -e` PASS (1/1). Full default suite is not claimed.
- Planned work is paused after stage B as requested. No UI Runtime or further worker-pool expansion is started in this checkpoint.

## Current checkpoint — archive 356 (2026-11-28)

- Archives 353–356 extend the Lexbor-backed DOM API with node creation/mutation, contextual `dom.setHtml`, `dom.createFrag`, and shallow/deep `dom.clone`; see plans 63–65.
- The user reports the full default test suite completed on archive 356: `Passed: 1176 Failed: 0 Total: 1176`.
- Existing Task/Channel runtime and FLEditor WASM one-shot Task/Channel runner remain as documented. The one-shot WASM runner is not a persistent event-driven session.
- Plan 66 now defines the agreed numeric source contract for event-driven dispatch: `task.spawnFor(sourceId, sourceKind, eventName, #handler, ...)`. `sourceId` is a NUMBER, `sourceKind` is explicit, and every sockets transport uses the shared kind `'socket'`. No OO resource objects are introduced. Implementation is starting with generic runtime event registration/delivery; `spawnFor` and socket event delivery are not implemented yet in this checkpoint.
- Test policy remains unchanged: use `bin/run_tests` and the repository's `test/cases/` format. Do not add Python tests or standalone Python test runners.

## Current checkpoint — archive 364 (2026-11-28)

- Archives 357–363 introduced the event-driven Task plan, numeric source-kind contract, runtime event broker, queue wakeup, event-to-task dispatch, parallel dispatch coverage, and persistent C-level handler registration.
- Archive 364 exposes `task.spawnFor(sourceId, sourceKind, eventName, #handler, ...args)` and `task.stopFor(subscriptionId)` as FlatL natives. Source IDs remain NUMBER values; socket transports use the shared `socket` kind. Subscription IDs are distinct from per-event task IDs.
- Persistent subscriptions own a bytecode snapshot and deep-copied bound arguments, so the registering task VM can be destroyed while the subscription remains active. Events create ordinary isolated tasks through the scheduler; the event payload is parameter 0.
- `flvm[58-62]` passed (5/5). `make all` passed. Full suite and ASan/UBSan were not run for this checkpoint.
- Archive 365 adds C runtime dispatch modes `FLAT_EVENT_DISPATCH_PARALLEL` (default) and `FLAT_EVENT_DISPATCH_SERIAL`; serial waits for each handler task to become terminal before dispatching the next FIFO event. `flvm[63]` covers the serial behavior.
- Archive 366 exposes `task.spawnForMode(..., mode, ...)` for explicit `parallel`/`serial` selection.
- Archive 367 adds `task.spawnForLimit(..., mode, maxActive, ...)` and the C API `flat_runtime_event_subscribe_handler_options()`. Parallel dispatch now respects a per-subscription active-handler ceiling; serial always remains capped at one. `flvm[65-66]` cover the C and FlatL surfaces. Configurable queue capacity/overflow policies, source-close/failure semantics, native socket adapters and persistent FLEditor WASM sessions remain open.

## Ce este prezent în arhiva 252 (bază)

- `include/flat_runtime_log.h`
- `src/common/flat_runtime_log.c`
- opțiunile CLI de logging task/channel și buffering limitat;
- documentul `doc_src/TASK_RUNTIME_AUDIT.md`;
- teste flvm pentru opțiunile de logging, validarea bufferului și filtrare/output/buffering.

Logger-ul este central și opt-in. Logging-ul dezactivat nu trebuie să formateze sau să aloce evenimente. Categoriile task/channel sunt independente. Output-ul este live în stdout; bufferul opțional este limitat și raportează evenimentele eliminate când se umple.

**Important:** în această etapă nu există încă task-uri sau Channel-uri și, prin urmare, nu există producători reali de evenimente lifecycle/Channel. Logger-ul este infrastructură pregătită pentru fazele următoare.

## Verificări raportate pentru arhiva 251

- `make all` — PASS.
- `make docs` — PASS.
- `bin/run_tests flvm -v` — 7/7 PASS (include testul nou `007_executor_context_isolation`).
- `make test` — a fost întrerupt prin timeout după aproximativ 160 din 1097 teste selectate; nu s-a raportat un eșec înainte de întrerupere, dar suita completă NU este declarată PASS.

Verificările cross-platform (Termux, MSYS2 UCRT64, WSL Ubuntu) menționate anterior de utilizator se referă la arhiva de bază 57, nu constituie o validare a arhivei 251.

## F0.3 — progres curent în arhiva 254

Refactorul structural F0.3 este implementat: **execution context per VM**.

- `FlatExecutorContext` deține binding-ul VM, frame stack-ul executor, stack-ul call-instruction, push-call positions și `last_call_function_sp`.
- `VmState` deține propriul `FlatExecutorContext`; resolver-ul call-instruction primește explicit `VmState` și nu folosește un pointer global către VM.
- `FlatNativeCtx` primește pointer-ul către executorul VM curent, VCX-ul curent și `call_instr_id` rezolvat pentru acel apel.
- Native executor operations (`unique` / `global`, begin / end) folosesc contextul explicit.
- VCX native operations folosesc `FlatNativeCtx.vcx`; fallback-ul către un runtime VCX global activ a fost eliminat.
- Panic drain, pop și teardown pentru stack-ul call-instruction sunt scoped la contextul VM curent.
- Au fost eliminate globalele `g_bind`, `g_bind_ok`, `g_frames`, `g_frame_sp`, `g_vm_call_instr`, `g_instr_stack`, `g_instr_push_call_sp`, `g_last_call_function_sp`, `g_vcx_active` și `g_call_instr_resolver`.

**Limitare importantă:** F0.3 elimină aceste globale și clarifică ownership-ul contextului, dar NU declară VM-ul reentrant, task-safe sau thread-safe. Mai există alte stări globale în runtime (de exemplu reset-ul native runtime, RNG, locale și alte subsisteme), care trebuie auditate înainte de worker pool sau execuție concurentă.

### Verificări pentru arhiva 254

- `make all -j2` — PASS.
- `bin/run_tests flvm -v -e` — 7/7 PASS.
- `bin/run_tests func[1-37] -v -e` și `func[101-106] -v -e` — 37/37 PASS cumulat.
- `bin/run_tests fmod -v -e` — 18/18 PASS.
- `bin/run_tests vcx -v -e` — 30/30 PASS.
- Suita completă (1141 teste default descoperite) nu a fost rulată în această etapă.

## Ce NU este implementat încă (după arhiva 352)

- Helper-ele de diagnostic `task.log()` / `channel.log()`; logger-ul lifecycle și opțiunile de afișare există deja.
- Validarea reală a worker pool-ului pe Windows.
- O certificare generală de thread-safety pentru toate modulele native și dependențele externe; modulele cu statut pending rămân protejate prin politica SERIALIZED.
- v2.5 UI Runtime: ownership UI thread și bridge UI ↔ task prin Channel.

Task/Channel cooperative, Channel transactions, POSIX worker pool, DRAIN/CANCEL și block-scoped panic `.any` sunt implementate. Execuția FLEditor WASM rămâne cooperativă și single-threaded.

## Stadiul curent

F0.4 — Global State Audit & Isolation rămâne închisă structural, cu limitele process-owned documentate în audit. `FlatVm` oferă stepping/yield/resume cooperativ la limite de instrucțiune. Arhivele 276–277 adaugă `FlatTask`, scheduler round-robin, wait/wakeup și cancellation. Arhiva 278 adaugă integrarea nativă inițială `task.spawn()`, `task.wait()` și `task.state()`, iar arhiva 279 adaugă transmiterea argumentelor către parametrii numiți ai block-urilor și formatul `.fb` v14. Arhiva 280 adaugă Channel registry runtime-owned, deep-copy între pool-uri, sincronizare C1, tranzacții C2 și rollback automat la terminarea task-ului. Arhiva 281 adaugă natives `channel.create/set/var/lock/unlock/revert/destroy`, transmiterea numerică a handle-urilor prin `task.spawn()`, prioritate scheduler pentru owner-ul tranzacției și testarea partajării efective între VM-uri.

**Istoricul F0.4 — Global State Audit & Isolation**:

1. [x] Inventarierea globalelor mutabile relevante pentru VM/runtime.
2. [x] Mutarea RNG-ului în `VmState` și transmiterea prin `FlatNativeCtx.rng`.
3. [x] Test de izolare pentru două instanțe RNG.
4. [ ] Clasificarea globalelor rămase după ownership: process / VM / task.
5. [x] Separarea date run state per VM.
6. [x] Separarea manifestului per VM și inițializarea registry-ului embedded la nivel de proces (lazy loading rămâne nesincronizat).
7. [x] Eliminarea modificării localei procesului și mutarea setup-ului stdio la inițializarea CLI.
8. [x] Snapshot per-VM pentru path/env și extinderea registry-ului fallback memory streams; logger-ul rămâne process-owned și necesită audit de sincronizare.

F0.3 este închis structural. F0.4 a fost continuată în arhivele 255–263; limitele process-owned rămase sunt păstrate în audit. Nu declara general reentrancy sau thread-safety.


## F0.4 — progres în arhiva 255

A fost eliminată starea RNG globală. `FlatRngState` este deținut de `VmState`, iar `FlatNativeCtx.rng` transmite pointer-ul către native calls. `math.seed`, `math.random` și `hash.randomBytes` păstrează RNG comun în interiorul aceluiași VM, dar contexte RNG diferite nu se influențează reciproc. RNG-ul nu este criptografic.

Teste adăugate: `test/cases/flvm/008_rng_context_isolation` verifică izolarea între două instanțe RNG.

Verificări pentru arhiva 255:
- `make all -j2` — PASS.
- `bin/run_tests flvm -v -e` — 8/8 PASS.
- `bin/run_tests math -v -e` — 34/34 PASS.
- `bin/run_tests hash -v -e` — 4/4 PASS.
- `bin/run_tests bytes -v -e` — a depășit limita de execuție după afișarea testului 11; nu este declarat PASS.

Auditul globalelor a identificat în plus registry/reset plugin native, date run state, path separator, environment state, memory-stream slots, runtime logger, compile panic-site emission state și WASM last-result state. Acestea nu au fost mutate în această etapă.


## F0.4 — progres în arhiva 256

Starea de configurare date/time a fost mutată din `g_date_state` într-un `FlatDateRunState` deținut de fiecare `VmState`. `FlatNativeCtx.date` transmite pointer-ul către handler-ele native. `flat_date_global_state()` a fost eliminată; `flat_date_run_begin()` inițializează acum starea VM-ului curent, inclusiv snapshot-ul valorilor `FLAT_DATE_RUN_OFFSET` și `FLAT_DATE_NOW_SEC`. `date.run_offset()` modifică doar configurația VM-ului apelant.

Test nou: `test/cases/date/082_run_state_isolation` verifică două structuri inițializate cu configurații diferite și faptul că modificarea uneia nu o afectează pe cealaltă.

Verificări pentru arhiva 256 (1143 teste default descoperite):
- `make all -j2` — PASS.
- `bin/run_tests date[1-48] -e` — 48/48 PASS.
- `bin/run_tests date[49-81] -v -e --time` — 33/33 PASS.
- `bin/run_tests date[82] -v -e` — 1/1 PASS.
- Încercarea combinată `date[1-82]` a atins limita de execuție după testul 50; toate cele 82 au fost confirmate prin cele trei rulări separate de mai sus.

### Native plugin registry — clasificare

Auditul a confirmat că `native_plugin_host.c` combină stări cu ownership diferit: `g_handlers`, flag-urile `g_loaded_*` și `g_search_dir` sunt registry/configurație de proces (cu mutații la înregistrare și încărcare), în timp ce `g_manifest` / `g_manifest_count` reprezintă permisiunile unui program/VM și nu trebuie să fie globale. `flat_native_runtime_reset()` șterge și reconstruiește handlers, resetează flag-urile de module și golește manifestul la fiecare `flat_vm_run_opts()`. Acest reset nu este compatibil cu două VM-uri suprapuse și poate invalida registry-ul altui apel.

Nu am schimbat încă lifecycle-ul registry-ului: încărcarea dinamică și înregistrarea handler-elor trebuie proiectate separat de manifestul fiecărui VM. Până atunci, execuțiile VM suprapuse/concurente rămân nesuportate. Nu declara reentrancy sau thread-safety.

## F0.4 — progress in archive 257: native plugin host

The native plugin host now separates process-wide plugin availability from per-VM authorization:

- Removed process-global `g_manifest` and `g_manifest_count`.
- Added `FlatNativeRuntimeContext` with a manifest pointer/count, owned by `VmState` and passed through `FlatNativeCtx.native_runtime`.
- Replaced per-run `flat_native_runtime_reset()` with one-time process initialization `flat_native_runtime_init()`.
- Embedded core handlers are registered once and tracked separately from optional plugin handlers.
- Optional plugin authorization is checked against the current VM manifest even when another execution has already loaded the handler into the process registry.
- The process-wide handler table, loaded-module flags, and search directory remain process-owned.

Regression test: `test/cases/flvm/009_native_manifest_context` verifies that two VM runtime contexts retain independent manifests. An initial regression run exposed that embedded core `mem` handlers must not be treated as optional plugins; the registry now tracks embedded handlers separately, and `native_use[5]` passes.

Validation on archive 257:
- `make all -j2` — PASS.
- `make docs` — PASS (45 sections).
- `flvm` — 9/9 PASS.
- `native` — 22/22 PASS.
- `native_use` — 6/6 PASS.
- `fmod` — 18/18 PASS in two bounded runs (1–14 and 15–18; the first combined command timed out after test 14, which was not counted as a completed suite).
- `math` — 34/34 PASS.
- `list` — 5/5 PASS.
- `obj` — 17/17 PASS in two bounded runs (1–13 and 14–17).
- `csv` — 36/36 PASS.

**Not claimed:** the full default suite (1144 discovered tests) was not run. The registry still has unsynchronized process-wide initialization and lazy loading, so this does not make the VM thread-safe or ready for a worker pool.

## F0.4 progress in archive 258 — locale and stdio

- Removed process-global `setlocale(LC_ALL, "C")` from VM startup.
- Added `flat_strtod()` / `flat_snprintf()` with thread-scoped C numeric locale handling on POSIX (shared immutable locale object, atomic one-time initialization) and locale-specific conversion APIs on Windows; WASM uses its C-locale runtime behavior.
- Routed FlatL numeric parsing and numeric formatting/serialization through those helpers.
- Moved `flat_port_stdio_setup()` from every VM run to one-time `flvm` / `flatl` CLI process initialization. Embedders must call it themselves when Windows text-mode stdio is required.
- `make all -j2` — PASS; `make docs` — PASS (45 sections).
- Tests: `flvm` 9/9, `math` 34/34, `json` 50/50, `date` 82/82, `io` 53/53, `io_ctx` 13/13, `values` 9/9, `str` 16/16, `http` 32/32, `port` 1/1, selected `types` 82/82. Runs were bounded; combined JSON/date/IO attempts hit the execution limit and remaining cases were rerun separately. `env` had 3 failures/14 and `path` had 1 failure/9; the same failures were reproduced against the unmodified archive 257 (e.g. env cases 004/008/009 report `io.outln.args` instead of their expected native panic, and path case 006 misses `path.normalize.empty`). These are pre-existing test failures, not regressions from archive 258. The full 1144-case default suite was not run.
- Non-C locale integration was not directly exercised; requires a host with a suitable installed locale.

### Remaining F0.4 work

- [x] Remove process-global locale mutation and move stdio setup to CLI process initialization.
- [x] Snapshot environment overrides/argv and path separator into per-VM contexts.
- [x] Replace the fallback memory-stream fixed slot table with a dynamically sized synchronized registry.
- [ ] Define runtime logger lifecycle and synchronization; it remains process-owned.
- [ ] Audit compiler panic-site state and WASM last-result state.
- [ ] Define a single-thread cooperative runtime contract and the process-global freeze/synchronization boundary for any later worker pool.


## F0.4 progress — per-VM environment/path snapshots and memory-stream registry (archive 259)

The process-level environment override/argv staging API remains available to CLI and WASM entry points, but each `flat_vm_run_opts()` now snapshots it into `FlatEnvContext` owned by `VmState`. `FlatNativeCtx.env` passes that context to `env.has`, `env.get`, `env.argc`, and `env.args`. The snapshot deep-copies override keys/values and program arguments, so later changes to process staging do not alter an already-running VM. The host process environment (`getenv`) remains process-owned and is treated as immutable for the duration of a VM run; hosts must not mutate it while a VM is executing.

Path separator configuration is now snapshotted into `FlatPathContext` per VM and passed through `FlatNativeCtx.path`. Native `path.*` and `file.sep` operations use that context instead of reading the process staging separator during execution. The legacy process-level path setter is retained only as CLI/WASM staging and for compatibility wrappers; the VM copies its selected separator at run start.

The non-GNU fallback implementation of `flat_open_memstream()` no longer has a fixed 16-slot registry. It now allocates registry nodes dynamically and protects registry insertion/removal with a C11 atomic-flag lock. Stream I/O and output-buffer ownership remain with the caller; the lock protects only the process-wide FILE-to-output-target registry. A forced-fallback regression test opens 40 simultaneous streams and verifies their independent outputs.

New regression test `test/cases/flvm/010_env_path_context_isolation` verifies deep snapshots of overrides/argv and independent path separators. New test `test/cases/flvm/011_memstream_registry_capacity` forces the fallback implementation, opens 40 streams (more than the previous 16-slot cap), and checks all output buffers.

Validation on archive 259:
- `make all -j2` — PASS.
- `bin/run_tests flvm -v -e` — 10/10 PASS before adding case 011; cases 010–011 — 2/2 PASS after addition.
- `bin/run_tests env -v -e` — 11/14 PASS; cases 004, 008, and 009 still fail with missing expected panic text, matching the known failures recorded for archive 258.
- `bin/run_tests path -v -e` — 8/9 PASS; case 006 still fails with missing expected `path.normalize.empty`, matching the known failure recorded for archive 258.
- Full default suite (1147 discovered tests) not run.

Remaining process-owned state: environment/path staging APIs (must be configured before VM start and not mutated concurrently), process environment itself, native plugin registry lazy loading, runtime logger configuration/counters/output, compiler panic-site emission state, and WASM last-result state. The fallback memory-stream registry is now dynamically sized and its registry operations are synchronized. This does not establish general VM reentrancy or thread safety.


## F0.4 — progres în arhiva 260

- [x] Corectate testele `env[4]`, `env[8]`, `env[9]` și `path[6]`: apelurile native care trebuie să producă panic sunt acum instrucțiuni standalone cu binding explicit `-> p`, astfel încât panic detail-ul nativ ajunge la harness. Semantica runtime nu a fost modificată.
- [x] Sincronizată starea logger-ului process-owned cu `atomic_flag`: configure, emit/sequence, buffer, dropped counter, flush și shutdown sunt serializate.
- [x] Eliminată starea globală mutabilă din compiler emission: `FlatCompileContext` local fiecărei compilări deține schema catalog, panic-site collection și locația/IP-ul instrucțiunii emise.
- [x] Documentat contractul WASM last-result getters ca singleton pentru bridge-ul FLEditor curent; o API multi-instance va trebui să returneze rezultat per apel.
- [ ] Native plugin lazy loading și staging process-level env/path necesită contract freeze/sincronizare înainte de worker pool.

Validare arhiva 260: `make all -j2` PASS; `env path flvm flc panic` 44/44 PASS (env 14/14, path 9/9, flvm 12/12, flc 3/3, panic 6/6). `make docs` PASS (45 secțiuni). Suita default completă (1147 teste descoperite) nu a fost rulată. Nu se declară reentrancy sau thread-safety generală.

## Archive 261 — native plugin registry synchronization

- [x] Added a process lifecycle lock for one-time embedded registration, search-directory updates, and optional plugin lazy loading.
- [x] Added a separate handler-registry lock for registration and lookup; native handlers are invoked only after releasing both locks.
- [x] Made dynamic plugin initialization transactional with thread-local staged registrations. Failed initializers discard staged handler pointers before `dlclose()`.
- [x] Made embedded-registration marking thread-local to prevent unrelated registrations from being marked as core handlers.
- [x] Snapshotted `FLAT_NATIVE_PATH` on first optional plugin load. Hosts must set it before the first optional load; later environment changes are ignored.
- [x] Added `flvm[13]` concurrent initialization/lazy-load coverage with eight threads and a post-load manifest-denial check.

Validation: `make all -j2` PASS; `make docs` PASS (45 sections); `flvm` 13/13; `native` 22/22; `native_use` 6/6; `env` 14/14; `path` 9/9; `fmod` 18/18; `math` 34/34; `list` 5/5; `obj` 17/17; `csv` 36/36 — all PASS. The full 1148-test default suite was not run. This closes the plugin registry initialization/lazy-load synchronization item, but does not establish general VM thread safety or worker-pool readiness.

## Archive 262 — transversal audit and initialization-race fixes

- [x] Inventory file-scope and function-local mutable statics beyond `g_*` names.
- [x] Serialize environment staging mutation/lookup with per-VM snapshot creation; fix partial-allocation cleanup in `flat_env_context_init()`.
- [x] Make path separator staging atomic and VM snapshot reads atomic.
- [x] Serialize libcurl global initialization and latch its result.
- [x] Replace Windows QPC lazy-init flag with `INIT_ONCE`.
- [x] Make math multidimensional debug-flag first-use initialization atomic.
- [x] Make native signature fallback and WASM module-list buffers thread-local.
- [x] Make Windows temporary shell-script sequence allocation atomic.
- [x] Add `flvm[14]` host environment/path staging concurrency regression.
- [x] Update the ownership matrix and document WASM singleton/fixed-file limitations.

Validation: `make all -j2` PASS; `make docs` PASS (45 sections); `flvm` 14/14; `env` 14/14; `path[1-4]` + `path[5-9]` 9/9; `http[1-8]` + `[9-16]` + `[17-24]` + `[25-32]` 32/32; `math_mdim` 51/51; `port` 1/1. Full default suite (1149 discovered) not run. Windows-specific changes were not compiled or exercised in this Linux environment. General VM reentrancy/thread safety and worker-pool readiness are not claimed.

## Archive 263 — parser/linker and host configuration

- [x] Audited parser, linker, and compiler for mutable file-scope/function-local static state; none was found in the parser/linker path, and compiler emission state remains invocation-local.
- [x] Replaced locale-sensitive C `ctype` classification in FlatL syntax code with ASCII-defined helpers (`flat_ascii.h`) across parser, linker, function, schema, native-use, labels, slots, numbers, and literal parsing.
- [x] Moved large linker module queue/use workspaces and `flat_link_program()` module/fmod workspaces from thread stacks to per-call heap allocations with centralized cleanup.
- [x] Added `FlatHostConfig`, independent initialization and legacy staging capture APIs, and `FlatVmOptions.host_config`.
- [x] Added deep-clone and independent per-context environment override/argv APIs; VM snapshots host configuration before execution.
- [x] Preserved legacy process staging when `host_config` is NULL.
- [x] Extended `flvm[10]` to cover independent host configs, staging capture, and deep snapshot behavior.

Validation: `make all -j2` PASS; `make docs` PASS (45 sections); `flvm[10]` + `flc` + `native_use` 10/10 PASS; selected `types`/`func` parser-related cases 15/15 PASS. Broader `types` and `func` runs reached the execution timeout after printing passing cases and are not counted as complete. Full default suite (1149 discovered tests) not run. No general thread-safety or worker-pool readiness is claimed.

## Archive 264 — FlatRuntime lifecycle foundation

- [x] Added opaque `FlatRuntime` with create/run/destroy API.
- [x] Runtime deep-copies an explicit `FlatHostConfig`, or captures legacy staging when config is NULL.
- [x] `flat_runtime_run()` makes runtime-owned host config authoritative while forwarding other VM options.
- [x] Track active VM calls and reject destruction while a run is active.
- [x] Added `flvm[15]` lifecycle test with a stubbed VM boundary, including active-run destroy rejection and host-config ownership.
- [x] Added `flvm[16]` integration test that executes real bytecode through `flat_runtime_run()`.

Validation: `make all -j2` PASS; `make docs` PASS; `flvm` 16/16 PASS. Full default suite (1151 discovered tests) not run. Actual concurrent VM execution, Windows, and WASM are not validated. The host must prevent new API calls from starting concurrently with `flat_runtime_destroy()`. This does not establish general VM thread safety or scheduler readiness.

## Archive 265 — FlatRuntime resource ownership audit

- [x] Classified runtime-lifetime, VM-invocation, caller-owned, compile/link invocation, and process-owned resources.
- [x] Kept CSV/DOM/VCX/HTTP/IO/file/pool/executor/RNG/date state per VM invocation; these resources contain mutable state and cross-references that are not safe to share between runs.
- [x] Confirmed `FlatRuntime` currently owns only its immutable `FlatHostConfig` snapshot; native registry, plugin libraries, logger, locale, libcurl initialization, and memory-stream registry remain process-owned.
- [x] Added `flvm[17]` to force a real VM execution error after setup, then run successfully again through the same runtime, checking diagnostic reset and teardown/reuse.
- [x] Documented caller ownership of bytecode and `FlatVmOptions` output buffers, including distinct buffers for concurrent runs.

Validation: `flvm[15-17]` 3/3 PASS; `make all -j2` PASS; `make docs` PASS (45 sections). Full default suite (1152 discovered tests) not run. This does not establish general VM thread safety, persistent VM semantics, scheduler readiness, or worker-pool safety.

## Archive 266 — persistent VM and cooperative task lifecycle specification

- [x] Defined separate ownership/lifecycle boundaries for `FlatRuntime`, `FlatTask`, and persistent `FlatVm`.
- [x] Defined task states and allowed transitions, including terminal-state invariants.
- [x] Defined instruction-boundary yield/resume and the saved-next-IP invariant.
- [x] Defined bytecode ownership, copied scalar options, and prohibition on retaining caller output pointers across yields.
- [x] Defined panic/failure isolation, cooperative cancellation, cleanup, and runtime-destroy busy semantics.
- [x] Defined scheduler-level `task.wait` behavior and documented initial wait-cycle limitation.
- [x] Added normative `doc_src/TASK_RUNTIME_MODEL.md` and indexed it for generated documentation.
- [ ] Heap-stable persistent `FlatVm` implementation and opcode-budget stepping.
- [ ] `FlatTask` registry, cooperative scheduler, spawn/wait natives, and Channels.

Validation on archive 266: baseline `make all -j2` PASS; baseline `bin/run_tests flvm -v -e` 17/17 PASS. This archive is a specification/documentation milestone; no persistent VM, task scheduler, or yield/resume code is introduced. Full default suite (1152 discovered tests) not run.


## Archive 267 — FlatVm ownership API foundation

- [x] Added opaque heap-allocated `FlatVm` handle and public lifecycle API (`flat_vm_create`, `flat_vm_execute`, `flat_vm_destroy`, `flat_vm_state`).
- [x] `flat_vm_create()` deep-copies the FlatBytecode through `flat_fb_load_buffer()`, copies scalar execution options, and deep-snapshots `FlatHostConfig` (or captures process staging).
- [x] `flat_vm_execute()` uses VM-owned bytecode/configuration and returns a value result with termination and diagnostic; it does not retain caller output pointers. Execution is one-shot and transitions READY → RUNNING → TERMINAL.
- [x] Added `flvm[18]` proving caller bytecode and host config can be destroyed after VM creation, successful execution, and rejection of a second execute.

**Explicit limitation:** the current `FlatVm` is an ownership shell, not yet a resumable VM. `VmState`, IP, guard scratch, and the opcode loop still live in `flat_vm_run_opts()` and are torn down at the end of execution. No bounded step/yield/resume, `FlatTask`, scheduler, task natives, Channels, or pthread workers are implemented.

Validation for archive 267 so far: `make all -j2` PASS; `bin/run_tests 'flvm[18]' -v -e` PASS (1/1). A full `bin/run_tests flvm -v -e` attempt stalled at the new case under the runner's suite invocation; the same case passed independently. The full default suite (1153 discovered tests) was not run.

Next step: extract the current VM initialization/continuation state into the stable handle, then implement an internal bounded-step function and resume equivalence tests before adding scheduler/task abstractions.


## Archive 268 — stable heap allocation for VM invocation state

- [x] Changed `flat_vm_run_opts()` to allocate `VmState` on the heap instead of the C stack.
- [x] Kept the `VmState` address stable for the entire invocation, before VCX and executor bindings retain pointers into it.
- [x] Routed normal completion and setup-failure cleanup through the existing teardown path and then freed the heap state.
- [x] Kept invalid-bytecode validation before allocation, avoiding an allocation leak on early rejection.
- [x] Updated the task-runtime model to distinguish stable per-invocation allocation from persistent cross-call continuation ownership.

**Explicit limitation:** this does not yet make `FlatVm` resumable. The IP, guard scratch arrays, and opcode loop remain local to `flat_vm_run_opts()`; `VmState` is still destroyed at the end of each invocation. No stepping/yield/resume, task scheduler, task natives, Channels, or pthread workers are implemented.

Validation for archive 268: `make all -j2` PASS; `bin/run_tests 'flvm[1-17]' -e` PASS (17/17); `bin/run_tests 'flvm[18]' -v -e` PASS (1/1). The combined `flvm` invocation was interrupted while building test 18, but the same case was built and passed independently. Full default suite (1153 discovered tests) not run.


## Archive 269 — continuation scratch consolidation

- [x] Moved the instruction pointer and entry-block index into `VmState`.
- [x] Moved guard-name and guard-value scratch arrays into `VmState`.
- [x] Kept the existing step/jump counters and call/loop frames in the same state object.
- [x] Removed the unused borrowed `FlatVmOptions *` member from `VmState`; options remain call-scoped in the run-to-completion interpreter.
- [x] Preserved existing `flat_vm_run_opts()` behavior and cleanup paths.

**Explicit limitation:** `VmState` is still allocated, initialized, executed, torn down, and freed inside one `flat_vm_run_opts()` call. The `FlatVm` handle does not yet own the initialized state across calls. No bounded stepping, yield/resume, `FlatTask`, scheduler, task natives, Channels, or pthread workers are implemented.

Validation for archive 269: `make all -j2` PASS; `bin/run_tests 'flvm[1-17]' -e` PASS (17/17); `bin/run_tests 'flvm[18]' -v -e` PASS (1/1). Full default suite (1153 discovered tests) not run.


## Archive 270 — explicit FlatVm terminal outcomes

- [x] Distinguished `FLAT_VM_COMPLETED` from `FLAT_VM_FAILED` in the public VM lifecycle state.
- [x] Kept `FLAT_VM_TERMINAL` as a compatibility alias for successful completion.
- [x] Added `flat_vm_is_terminal()` so callers can recognize either completed or failed handles without duplicating enum checks.
- [x] Updated `flvm[18]` to assert successful completion state and terminal query behavior.
- [x] Updated the task-runtime model and generated documentation source.

**Explicit limitation:** this is a lifecycle/API clarification, not persistent execution. `flat_vm_execute()` still runs to completion in one call; no yield/resume or opcode-budget stepping is available. The handle still delegates to `flat_vm_run_opts()`, which creates and destroys `VmState` during that call. No `FlatTask`, scheduler, task natives, Channels, or pthread workers are implemented.

Validation for archive 270: `make all -j2` PASS; `make docs` PASS (46 sections); `bin/run_tests 'flvm[1-17]' -v -e` PASS (17/17); `bin/run_tests 'flvm[18]' -v -e` PASS (1/1). A combined `bin/run_tests flvm -v -e` run passed tests 1–17 but hit the command timeout while compiling test 18; test 18 passed separately. Full default suite (1153 discovered tests) not run. The source snapshot contains no `.git` metadata, so no branch/commit status was available.


## Archive 271 — VM initialization separation

- [x] Extracted VM-owned runtime/resource initialization from `flat_vm_run_opts()` into `vm_state_initialize()`.
- [x] The helper initializes the VM state, binds VCX/executor pointers only after the heap allocation is stable, allocates guard scratch and jump counters, and selects the main entry block/IP.
- [x] Centralized partial-initialization failure cleanup; guard scratch is released before the remaining VM resources are torn down.
- [x] Kept the opcode loop and the public one-shot API behavior unchanged.

**Explicit limitation:** `vm_state_initialize()` is currently called by `flat_vm_run_opts()` and its `VmState` is still destroyed before that function returns. The new helper is not yet a persistent `FlatVm` initializer. No bounded stepping, yield/resume, `FlatTask`, scheduler, task natives, Channels, or pthread workers are implemented.

Validation for archive 271: `make all -j2` PASS; `bin/run_tests 'flvm[1-17]' -v -e` and `bin/run_tests 'flvm[18]' -v -e` are run separately (results recorded after final validation); `make docs` result recorded after final validation. Full default suite (1153 discovered tests) not run. Combined `bin/run_tests flvm -v -e` reached test 17 but timed out while building test 18; test 18 passed independently.


## F0.5 — persistent VM ownership progress (archive 272)

`FlatVm` now owns the initialized `VmState` from `flat_vm_create()` through `flat_vm_destroy()`. The internal bridge in `src/common/flat_vm_internal.h` provides state create/execute/destroy operations without exposing `VmState` publicly. `flat_vm_execute()` runs the owned state; the compatibility `flat_vm_run_opts()` uses the same bridge and preserves its run-to-completion behavior. `VmState` records whether runtime resources are active so destroying a never-executed READY handle tears them down exactly once, while terminal execution does not trigger duplicate teardown.

The flvm[18] lifecycle test now also creates and destroys a READY VM without executing it. This confirms the newly moved initialization/ownership path has a cleanup path before execution.

Validation for archive 272:
- `make all -j2` — PASS.
- `bin/run_tests flvm -v -e` — tests 1–17 PASS; command hit its execution timeout while compiling test 18.
- `bin/run_tests 'flvm[18]' -v -e` — 1/1 PASS (including READY-state destroy).
- Combined flvm coverage: 18/18 confirmed across the two runs above; the full default suite (1153 discovered tests) was not run.

**Not implemented yet:** bounded stepping, `YIELDED`, resume across calls, `FlatTask`, scheduler, task natives, or Channels.


## Archive 273 — cooperative FlatVm stepping and resume

- [x] Added public `flat_vm_step(vm, instruction_budget, result)`; a zero budget runs until terminal state.
- [x] Added `FLAT_VM_YIELDED` to the public VM lifecycle states.
- [x] Refactored the interpreter dispatch loop to yield at the top of the next dispatch iteration, only after the preceding opcode has completed and updated `VmState.ip`.
- [x] Kept the `VmState`, VCX/executor bindings, call/loop frames, pools, IO/file state, and counters alive across yielded calls.
- [x] Kept `flat_vm_execute()` and `flat_vm_run_opts()` as run-to-completion compatibility paths.
- [x] Added `flvm[19]`, compiling a multi-opcode program and resuming it with a one-opcode budget until completion.

The per-call instruction budget is distinct from the cumulative `FlatVmOptions.max_steps` execution limit. Yield cannot preempt an opcode or native call; long-running native work remains cooperative and non-preemptible.

**Not implemented:** exhaustive resume equivalence tests for nested calls, loops, executor scopes, and panic handlers; `FlatTask`, scheduler, task natives, Channels, cancellation, and pthread workers.

Validation for archive 273: `make all -j2` PASS; `make docs` PASS (46 sections); `bin/run_tests 'flvm[1-17]' -v -e` PASS (17/17); `bin/run_tests 'flvm[18]' -v -e` PASS (1/1); `bin/run_tests 'flvm[19]' -v -e` PASS (1/1). A combined `bin/run_tests flvm -v -e` run passed tests 1–17 but timed out while compiling test 18; tests 18 and 19 passed separately. The full default suite (1154 discovered tests) was not run. The source snapshot has no `.git` metadata, so branch/commit status could not be inspected.


## F0.6 — archive 274: control-flow continuation regression

The persistent VM stepping test now covers more than straight-line bytecode. `flvm[20]` exercises nested block `call`/`return`, `for`, `foreach`, nested unique executor scopes with `func:callVM 1`, and panic-handler control transfer through `#panic.any`. The test compares `flat_vm_run_opts()` against a stepped run of the same bytecode using rotating instruction budgets (1, 2, 3), and verifies equal terminal exit code/termination plus at least one yield.

The test deliberately uses one compiled program so that all continuation features coexist in the same `VmState`. It also frees the caller's loaded bytecode after `flat_vm_create()`, continuing to verify the VM-owned bytecode snapshot. The harness supplies `out_termination` and `out_panic_msg` pointers at creation, changes both caller buffers immediately after creation, and confirms that repeated steps never mutate them.

**Still outstanding after archive 274:** exact output side-effect comparison, failure lifecycle tests, and all `FlatTask`/scheduler/Channel APIs. Archive 275 closes the first two test gaps. No thread-safety or worker-pool guarantee is implied.

## Archive 275 — stepping side effects and failure lifecycle

`flvm[20]` now captures stdout from both the compatibility `flat_vm_run_opts()` execution and the repeated `flat_vm_step()` execution of the same bytecode, then compares the output byte-for-byte. This extends the existing nested call/loop/executor/panic-handler continuation test from result equivalence to observable side-effect equivalence.

New `flvm[21]` covers three lifecycle paths: (1) yield after an output instruction, then execute logical `FAIL` and verify `FLAT_VM_FAILED` / `FLAT_TERM_FAIL`; (2) execute an unhandled `math.calc('1 / 0')` panic and verify `FLAT_VM_FAILED` / `FLAT_TERM_PANIC` plus a diagnostic; and (3) destroy a VM immediately after yield and verify later instructions never run. Both failure cases reject further stepping, while destruction remains permitted for terminal and yielded handles.

Validation for archive 275:
- `make all -j2` — PASS.
- `make docs` — PASS (46 sections).
- `bin/run_tests 'flvm[1-17]' -v -e` — 17/17 PASS.
- `bin/run_tests 'flvm[18]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[19]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[20]' -v -e` — 1/1 PASS (including stdout equivalence).
- `bin/run_tests 'flvm[21]' -v -e` — 1/1 PASS (failure and destroy-after-yield lifecycle).
- `bin/run_tests 'func[1-37]' -v -e` — 31/31 PASS.
- The default suite has 1156 discovered tests and was not run in full.

No `FlatTask`, scheduler, task natives, Channels, cancellation API, or pthread worker pool is introduced. The source snapshot has no `.git` metadata, so branch/commit status is unavailable.


## Archive 276 — first cooperative FlatTask scheduler

- [x] Added public task IDs and lifecycle enum in `include/flat_task.h`.
- [x] Added runtime-owned task registry; each record owns one persistent `FlatVm`.
- [x] Added monotonic runtime-local task IDs that are not reused after task destruction.
- [x] Added explicit `CREATED -> RUNNABLE` start transition.
- [x] Added synchronous round-robin scheduler using `flat_vm_step()` with a per-turn instruction quantum and bounded/unbounded scheduler turns.
- [x] Mapped VM yield/completion/failure to task lifecycle states; one failed task does not stop other runnable tasks.
- [x] Added task state/result queries and explicit destruction of CREATED or terminal tasks.
- [x] Made runtime destruction return busy while any task record remains.
- [x] Added `flvm[22]` with two interleaving successful tasks, one failing task, result/state checks, runtime busy checks, and ID non-reuse.

Validation for archive 276: `make all -j2` PASS; direct `test-cooperative-task-scheduler` integration executable PASS; `flvm[22]` test case pending final runner validation; full default suite not run. Task registry/scheduler APIs are single-host-thread only. `WAITING`, wakeup, cancellation, task natives, Channels, and pthread workers are not implemented. The source snapshot has no `.git` metadata, so branch/commit status is unavailable.


**Arhivă curentă 276:** `flatL-main-276-cooperative-flat-task-scheduler.zip`. `make all -j2`, `make docs`, `flvm[15-17]`, `flvm[18-21]` și `flvm[22]` PASS. Testul 22 verifică alternarea a două task-uri cu quantum 1, eșec izolat al unui al treilea task, query de state/result, runtime busy cât timp task-urile există și ne-reutilizarea ID-urilor. Suita generală are 1157 teste descoperite și nu a fost rulată integral. Task APIs sunt single-host-thread; `WAITING`, wakeup, cancellation, task natives, Channels și pthread workers nu sunt implementate. Snapshot-ul nu conține `.git`, deci branch/commit nu au putut fi verificate.


## Archive 277 — task wait/wakeup and safe-point cancellation

- [x] Added `flat_runtime_task_wait()` with self/unknown ID validation, a single wait dependency per waiter, immediate continuation for an already-terminal target, and `RUNNABLE` → `WAITING` transition.
- [x] Wake all dependent waiters when a target completes, fails, or is cancelled.
- [x] Prevent destruction of a target while tasks still wait on it.
- [x] Added `flat_runtime_task_cancel()` for CREATED/RUNNABLE/WAITING tasks; cancellation is applied between scheduler turns and releases VM execution resources.
- [x] Added `FLAT_VM_CANCELLED` and `FLAT_TERM_CANCELLED`; cancelled tasks expose terminal results and wake their dependants.
- [x] Added `flvm[23]` coverage for wait/wakeup, immediate terminal waits, dependency-safe destruction, cancellation before start and after yield, and wakeup after cancellation.

Validation on archive 277: `make all -j2` PASS; `make docs` and the focused/full flvm regression runs are recorded in the archive summary. Waiting-cycle detection, FlatL task natives, Channels, and pthread workers remain unimplemented. C-level task/scheduler APIs remain confined to the scheduler-driving host thread.

Validation on archive 277:
- `make all -j2` — PASS.
- `make docs` — PASS (46 sections).
- `flvm[1-18]` — 18/18 PASS in the first broad run; the run timed out while compiling test 19.
- `flvm[19-21]` — 3/3 PASS.
- `flvm[22]` — 1/1 PASS.
- `flvm[23]` — 1/1 PASS after the final wait/failure/cancellation coverage additions.
- `func[1-37]` — 31/31 discovered tests PASS.
- Full default suite (1158 discovered tests) not run.


## Archive 278 — FlatL task natives

- [x] Registered built-in `task` native module and documented it in `doc_src/natives/task.md`.
- [x] Added `task.spawn(#block)` to create a runtime-owned child VM starting at a named block in the same bytecode. The initial form accepts no arguments.
- [x] Added `task.wait(taskId)` as a scheduler-aware native suspension; the VM advances past the native call before yielding and does not replay it after wakeup.
- [x] Added `task.state(taskId)` for numeric lifecycle-state inspection.
- [x] Connected task-native callbacks through a per-VM bridge; non-task VMs do not receive a bridge.
- [x] Added `flvm[24]` coverage for successful child completion, native wait/resume, and wakeup after child FAIL.

Argument passing, Channel handles, wait-cycle detection, and pthread workers remain future work. The scheduler remains single-threaded and task APIs remain host-thread confined.


## Archive 279 — task.spawn named argument binding and bytecode v14

- [x] Extended `.fb` format to v14 with the `BPAR` section after `JBMX`; each block's declared parameter names are serialized in block order.
- [x] Kept the loader compatible with v3–v13 bytecode. A v13 compatibility image derived from the minimal fixture was loaded successfully.
- [x] Included block parameter names in compiler `var_slots` accounting and rejected invalid/duplicate parameter names during compilation.
- [x] Extended `task.spawn(#block, arg1, ...)` to parse nested/quoted argument expressions, including commas inside strings, lists, and objects. Argument count must exactly match the target block's declared parameters.
- [x] Bound values to the child's named parameters in its initial private VCX context. Scalars and strings are copied; LIST/OBJECT values are recursively deep-copied across independent VM pools. File handles are rejected because their table ownership is VM-local.
- [x] Added `flvm[25]`, which transfers NUMBER, STRING, LIST, and OBJECT values, mutates the child copies, and verifies the parent retains its original LIST/OBJECT values.

Validation on archive 279:
- `make all -j2` — PASS.
- `make docs` — PASS (47 sections).
- `flvm[1-10]` — 10/10 PASS; `flvm[11-18]` — 8/8 PASS; `flvm[19-21]` — 3/3 PASS; `flvm[22]`, `[23]`, `[24]`, `[25]` — each 1/1 PASS. All 25 flvm cases were validated in bounded runs.
- `native[1-8]` — 8/8 PASS; `native[9-22]` — 13/13 selected tests PASS (case 17 is not present in this range's discovered set); `native_use[1-6]` — 6/6 PASS.
- `func[1-37]` — 31/31 discovered tests PASS.
- `flvm[25]` also constructs a v13-compatible bytecode image by removing BPAR and verifies that the loader accepts it; it checks the v14 BPAR names, nested LIST/OBJECT deep-copy isolation, comma-containing string parsing, and exact-arity failure.

A combined `flvm[1-25]` run exceeded the command time limit after tests 1–18 while compiling the next target; the cases were then run in smaller groups or individually. The full default suite (1160 discovered tests) was not run. Source snapshot has no `.git` metadata, so branch/commit status is unavailable.

Channels, wait-cycle detection, result transfer/await return values, file-handle transfer, and pthread workers remain future work.


## Arhiva 280 — Runtime Channels C API

- `include/flat_channel.h` / `src/common/flat_channel.c` definesc Channel handles și operațiile create/set/var/lock/unlock/revert/destroy.
- `FlatRuntime` deține registry-ul și allocatorul monotonic de Channel ID-uri; runtime destroy rămâne busy cât timp există Channels.
- Fiecare Channel deține pool-uri independente de string/collection; primitivele, string-urile, LIST și OBJECT sunt copiate recursiv. VAL_FILE este respins.
- Fiecare operație C1 este serializată printr-un gate C11 atomic per Channel. Acesta este locking portabil pentru milestone-ul cooperativ, nu o declarație de thread-safety generală și nu un mutex pthread.
- Tranzacțiile C2 păstrează un snapshot deep-copy și sunt deținute de un task ID. `unlock` comite, `revert` restaurează snapshot-ul fără a elibera lock-ul, iar non-owner access întoarce busy.
- Tranzacțiile active sunt automat rollback + unlock la completion, failure, cancellation sau destroy al task-ului.
- `flvm[26]` verifică ownership, copiere, file-handle rejection, tranzacții, busy destroy și rollback la cancellation.

Nu există încă integrare FlatL native pentru Channels, transfer de Channel handles prin `task.spawn`, evenimente Channel în logger sau worker pool pthread.

Validare pentru arhiva 280:
- `make all -j2` — PASS.
- `make docs` — PASS (48 sections).
- `flvm[1-17]` — 17/17 PASS.
- `flvm[18-21]` — 4/4 PASS.
- `flvm[22-23]` — PASS; rularea grupată `flvm[22-24]` a expirat în timpul compilării targetului 24, care a trecut separat.
- `flvm[24]`, `flvm[25]`, `flvm[26]` — fiecare 1/1 PASS separat.
- `func[1-37]` — 31/31 discovered tests PASS.
- `native` — 22/22 PASS; `native_use` — 6/6 PASS.
- Toate cele 26 de cazuri `flvm` au fost confirmate prin rulări bounded sau individuale. Suita generală (1161 discovered tests) nu a fost rulată integral.
- Snapshot-ul de bază nu conține metadata `.git`; branch/commit nu pot fi verificate.


## Arhiva 281 — FlatL Channel native integration

- [x] Registered the built-in `channel` native module and added `doc_src/natives/channel.md`.
- [x] Added `channel.create()` for runtime-owned Channel creation from a running task.
- [x] Added `channel.set(channelId, name, value)` and `channel.var(channelId, name)` with deep-copy semantics between VM and Channel pools.
- [x] Added `channel.lock`, `channel.unlock`, and `channel.revert` for explicit C2 transactions.
- [x] Added `channel.destroy(channelId)` for explicit destruction of an unlocked Channel; handles are not reference-counted.
- [x] Reused the existing numeric `task.spawn(#block, channelId)` argument transfer; the handle is copied while the runtime-owned Channel remains shared.
- [x] Added scheduler priority for runnable transaction owners so a small instruction quantum does not interleave other tasks into an active multi-instruction transaction.
- [x] Rejected `task.wait()` while the current task owns a Channel transaction; terminal cleanup still rolls back on failure/cancellation.
- [x] Added `flvm[27]` with two workers sharing one Channel, transaction commit/revert, LIST/OBJECT values, one-instruction quantum, explicit destruction, and failure/rollback for wait-inside-transaction.

Validation for archive 281:
- `make all -j2` — PASS.
- `make docs` — PASS (49 sections).
- `flvm[1-17]` — 17/17 PASS.
- `flvm[22]` — 1/1 PASS separately.
- `flvm[22-25]` — 4/4 PASS; `flvm[26-27]` — 2/2 PASS. The expanded `flvm[26]` also verifies that the C-level `flat_runtime_task_wait()` rejects a waiter that owns a Channel transaction. `flvm[27]` verifies the same restriction through the FlatL native. A larger combined `flvm[22-27]` invocation timed out after test 25; tests 26–27 passed in a separate bounded run.
- `native` — 22/22 PASS; `native_use` — 6/6 PASS.
- Full default suite (1162 discovered tests) not run.
- Source snapshot has no `.git` metadata; branch/commit status is unavailable.

Remaining: Channel logger event producers/`channel.log()`, wait-cycle detection, automatic/reference-counted Channel handle lifetime, non-owner Channel-lock waiting, pthread worker pool and cross-thread runtime/VM safety.


## Archive 282 — wait cycles, Channel references, and event logging

- [x] Reject a new wait dependency if following the target's wait chain reaches the waiter; added three-task cycle coverage to `flvm[23]`.
- [x] Register direct numeric `task.spawn()` arguments that match live Channel IDs as task-held Channel references.
- [x] Release task-held Channel references on completion, failure, cancellation, and task destruction.
- [x] Reject Channel destruction while another task holds a reference; allow the sole remaining task holder to destroy its Channel.
- [x] Emit `--show-channel-log` events for create/set/var/lock/unlock/revert/destroy, including outcomes and safe metadata but never stored values.
- [x] Added `flvm[28]` for Channel event logging and task-held lifetime protection.

Validation for archive 282:
- `make all -j2` — PASS.
- `make docs` — PASS (49 sections).
- `flvm[1-18]` — 18/18 PASS in the first bounded run.
- `flvm[19-21]` — 3/3 PASS; the combined `flvm[19-22]` invocation timed out while compiling test 22, which passed separately.
- `flvm[22]`, `flvm[23]`, `flvm[24-25]`, `flvm[26]`, `flvm[27]`, and `flvm[28]` — all PASS in bounded runs (1/1, 1/1, 2/2, 1/1, 1/1, 1/1 respectively).
- `native` — 22/22 PASS; `native_use` — 6/6 PASS.
- `func[1-37]` was attempted but timed out after the first 3 tests, all of which passed. The complete function suite is not claimed as passing in this archive.
- Full default suite (1163 discovered tests) not run.

Limitations: Channel references are recognized for direct numeric spawn arguments and task-level Channel operations only; nested LIST/OBJECT values are not scanned. Because Channel IDs remain ordinary NUMBER values, a numeric argument coincidentally equal to a live Channel ID is conservatively treated as a reference. Non-owner transaction waiting and pthread worker safety remain future work.

## Cooperative Channel contention and task result summary — archive 283

- [x] Add a native retry continuation flag distinct from completed-native `task.wait()` suspension.
- [x] Make task-native `channel.lock`, `channel.set`, and `channel.var` wait on a transaction owner instead of failing with busy.
- [x] Preserve the VM IP on a contended native instruction and retry it after Channel unlock or owner transaction abort.
- [x] Register a Channel reference for a task waiting on that Channel so the handle cannot be destroyed while the task is suspended.
- [x] Wake Channel waiters on commit/unlock and on transaction-owner terminal cleanup; keep waiters suspended across `revert`.
- [x] Add `task.result(taskId)` returning terminal state, exit code, termination, and diagnostic metadata.
- [x] Add `flvm[29]` for lock/set/var contention and retry; add `flvm[30]` for 48-task / 24-Channel runtime stress.
- [x] Extend `flvm[24]` to verify success/failure result objects.

Validation for archive 283:
- `make all -j2` — PASS.
- `make docs` — PASS (49 sections).
- `flvm[1-18]` — 18/18 PASS.
- `flvm[19-22]` — 4/4 PASS before the larger `flvm[19-30]` batch timed out after #22.
- `flvm[23]`, `flvm[24]`, `flvm[25]`, `flvm[26]`, `flvm[27]`, `flvm[28]`, `flvm[29]`, and `flvm[30]` — each PASS in separate bounded runs.
- `native` — 22/22 PASS; `native_use` — 6/6 PASS; `func[1-37]` — 31/31 PASS.
- Full default suite — not run.

The scheduler and Channel semantics remain cooperative and single-threaded. The C Channel API still reports busy rather than suspending because host calls have no current task continuation. No pthread or general thread-safety claim is made.


## Archive 284 — cooperative scheduler correctness audit

**Arhivă de bază:** `flatL-main-283-cooperative-channel-wait-and-task-results.zip`
**Arhivă curentă:** `flatL-main-288-cooperative-chained-wait-graph-audit.zip`

### Schimbări

- Extins testul existent `test/cases/flvm/029_channel_lock_contention` pentru două scenarii suplimentare: owner-ul este anulat sau eșuează VM-ul său în timp ce waiter-ul este WAITING. Ambele verifică rollback/release, wakeup-ul waiter-ului, retry al aceleiași instrucțiuni `channel.lock` și terminarea cu succes a waiter-ului.
- Nu s-a schimbat implementarea runtime; testul adaugă acoperire pentru calea de cancellation care exista deja în cleanup-ul task-ului.
- `01_DECISIONS.md` documentează contractul retry/yield, ownership-ul waiter-ului, referința Channel, wakeup rules și `task.result`.
- `02_ROADMAP.md` actualizează milestone-urile și checkpoint-ul următor.
- `03_RUNTIME_AUDIT.md` înregistrează traseele confirmate și limitele care blochează pthread.

### Validare

- `make all -j2` — PASS.
- `make docs` — PASS (49 sections).
- `bin/run_tests 'flvm[23]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[24]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[28]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[29]' -v -e` — 1/1 PASS după extinderea testului cu owner cancellation și owner failure.
- `bin/run_tests 'flvm[30]' -v -e` — 1/1 PASS într-o rulare individuală; o comandă grupată a atins limita de timp înainte de finalizarea compilării acestui target.

**Nu este declarat:** full default suite; întregul `flvm[1-30]` într-o singură rulare; thread safety sau readiness pentru worker pool.

### Următorul pas

Verificări pentru task destruction în prezența dependențelor wait și a referințelor Channel, inclusiv ordinea destroy/wakeup/retry. Abia după acestea continuăm regresia wait graph / cleanup. Nu introducem pthread în această etapă.


## Arhiva 285 — cooperative task destruction audit

### Modificări

- Extins `test/cases/flvm/029_channel_lock_contention/channel_lock_contention_test.c` cu două secvențe de lifecycle pentru task destruction și Channel references.
- Verificat că owner-ul cu waiter activ nu poate fi distrus; după anularea waiter-ului, destroy-ul owner-ului CREATED face abort/rollback al tranzacției și eliberează Channel-ul.
- Verificat că waiter-ul trezit de commit este RUNNABLE și nu poate fi distrus direct; cancellation înainte de retry eliberează referința, apoi waiter/owner/Channel pot fi distruse.
- Actualizate `plans/01_DECISIONS.md`, `02_ROADMAP.md`, `03_RUNTIME_AUDIT.md`, acest status și `doc_src/TASK_RUNTIME_MODEL.md`.
- Nu a fost necesară schimbare în runtime: auditul a confirmat că guard-urile și cleanup-ul existente respectă contractul testat.

### Validare

- `make all -j2` — PASS.
- `make docs` — PASS (49 sections).
- `bin/run_tests 'flvm[23]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[24]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[26-27]' -v -e` — 2/2 PASS.
- `bin/run_tests 'flvm[28]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[29]' -v -e` — 1/1 PASS cu noile secvențe de task destruction.
- `bin/run_tests 'flvm[30]' -v -e` — 1/1 PASS.
- `bin/run_tests native -v -e` — 22/22 PASS.
- `bin/run_tests native_use -v -e` — 6/6 PASS.

Full default suite (1165 discovered tests) — NOT RUN. Nu se declară full-suite PASS, thread safety sau readiness pentru worker pool. Snapshot-ul sursă nu conține metadata `.git`; branch/commit nu pot fi verificate.


## Archive 286 — multi-Channel suspension guard

### Finding and implementation

- Found a gap in the archive 285 invariant: `task.wait()` was rejected while a task owned a Channel transaction, but a Channel retry on a second Channel could still suspend that same task while it retained the first transaction.
- Updated `flat_runtime_channel_lock()` to reject contention-based waiting when the caller owns any Channel transaction.
- Updated `runtime_task_wait_channel()` with the same ownership guard, covering contended `channel.set()` and `channel.var()`.
- The ownership scan is executed before taking runtime/Channel gates, avoiding recursive acquisition of the target Channel gate.
- Added `lock_while_holding.fl`, `set_while_holding.fl`, and `var_while_holding.fl` to `flvm[29]`. Each test acquires Channel 1, contends on Channel 2, and verifies task failure plus rollback of Channel 1.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (49 sections).
- `bin/run_tests 'flvm[23]' -v -e` — 1/1 PASS (within the first bounded `flvm[23-30]` attempt).
- `bin/run_tests 'flvm[24]' -v -e` — 1/1 PASS (within the first bounded `flvm[23-30]` attempt).
- `bin/run_tests 'flvm[25]' -v -e` — 1/1 PASS (individual rerun after the grouped command timed out during this case's build).
- `bin/run_tests 'flvm[26]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[27]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[28]' -v -e` — 1/1 PASS (individual rerun after a grouped invocation timed out during build).
- `bin/run_tests 'flvm[29]' -v -e` — 1/1 PASS, including lock/set/var while holding a different Channel transaction.
- `bin/run_tests 'flvm[30]' -v -e` — 1/1 PASS.
- `bin/run_tests native -v -e` — 22/22 PASS.
- `bin/run_tests native_use -v -e` — 6/6 PASS.

A grouped `flvm[23-30]` run timed out during build steps; all eight cases subsequently passed in bounded runs (23–24 in the first grouped attempt, 25 and 28 individually, and 26–27 / 29–30 in bounded invocations). The full default suite (1165 discovered tests) is not claimed as passing. No pthread or general thread-safety guarantee is introduced. The source archive has no `.git` metadata, so branch/commit state cannot be verified from this snapshot.


## Archive 287 — cooperative multi-Channel wait graph audit

### Modificări

- Extins `test/cases/flvm/029_channel_lock_contention` cu un owner care deține simultan două Channel-uri și două waiter-e care așteaptă același owner prin Channel-uri diferite.
- Verificat wakeup separat la commit pentru primul Channel și wakeup ulterior al celui de-al doilea waiter prin abort-ul tranzacției rămase în cleanup-ul terminal al owner-ului.
- Verificat că ambele waiter-e sunt RUNNABLE după cleanup-ul owner-ului și apoi reiau operațiile originale până la COMPLETED.
- Corectate programele no-suspend din testul `flvm[29]`: folosesc acum Channel-urile live 3 și 4. Auditul a descoperit că versiunile din arhiva 286 foloseau Channel 1 după ce acesta fusese distrus, deci testele eșuau prea devreme și nu verificau efectiv suspendarea cu tranzacție activă.
- Nu a fost necesară modificarea runtime-ului; corectitudinea căilor de cleanup/wakeup existente a fost confirmată prin teste care ating acum scenariile intenționate.
- Actualizate deciziile, roadmap-ul, auditul runtime, acest status și documentația normativă `doc_src/TASK_RUNTIME_MODEL.md`.

### Validare

- `make all -j2` — PASS.
- `make docs` — PASS (49 sections).
- `bin/run_tests 'flvm[23]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[24]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[25]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[26]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[27]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[28]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[29]' -v -e --time` — 1/1 PASS, inclusiv owner multi-Channel, wakeup diferențiat și testele no-suspend corectate.
- `bin/run_tests 'flvm[30]' -v -e --time` — 1/1 PASS.

O comandă grupată pentru mai multe cazuri a fost întreruptă în timpul build-ului la `flvm[26]`; cazurile 23–30 au fost apoi rulate individual și fiecare a trecut. Full default suite (1165 discovered tests) — NOT RUN. `native` și `native_use` nu au fost rerulate în această arhivă. Nu se declară pthread readiness sau thread safety. Snapshot-ul nu conține `.git`; branch/commit nu pot fi verificate.


## Archive 288 — cooperative chained task.wait + Channel wait graph audit

### Modificări

- Extins `test/cases/flvm/029_channel_lock_contention/channel_lock_contention_test.c` cu un lanț mixt de dependențe: Task C așteaptă un Channel deținut de B; D execută `task.wait(C)`; A execută `task.wait(B)`.
- Verificat că unlock-ul Channel-ului trezește numai C, în timp ce A și D rămân WAITING.
- Verificat că finalizarea lui C trezește D, fără să trezească A; finalizarea ulterioară a lui B trezește A.
- Runtime-ul nu a necesitat modificări. Testul confirmă folosirea comună a `waiting_on` și rolul separat al `waiting_channel_id`.
- Documentat de ce un ciclu mixt printr-un owner activ de tranzacție este exclus de regula cooperativă no-suspend-while-owning, fără a pretinde deadlock freedom generală.
- Actualizate `plans/01_DECISIONS.md`, `02_ROADMAP.md`, `03_RUNTIME_AUDIT.md`, acest status, `plans/README.md` și `doc_src/TASK_RUNTIME_MODEL.md`.

### Validare

- `make all -j2` — PASS.
- `bin/run_tests 'flvm[23]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[24]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[25]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[26]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[27]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[28]' -v -e` — 1/1 PASS.
- `bin/run_tests 'flvm[29]' -v -e` — 1/1 PASS, inclusiv lanțul mixt de dependențe.
- `bin/run_tests 'flvm[30]' -v -e` — 1/1 PASS.
- `bin/run_tests native -v -e` — 22/22 PASS.
- `bin/run_tests native_use -v -e` — 6/6 PASS.
- `make docs` — PASS (49 sections).

Comanda grupată `flvm[23-30]` a fost întreruptă în timpul build-ului la `flvm[25]`; toate cazurile 23–30 au fost apoi executate individual și au trecut. Full default suite (1165 discovered tests) — NOT RUN. Nu se declară pthread readiness sau thread safety. Snapshot-ul nu conține `.git`; branch/commit nu pot fi verificate.

### Următorul pas

Testarea cancellation/failure în fiecare poziție a lanțului: owner-ul Channel, waiter-ul Channel și task-ul care așteaptă waiter-ul. Apoi auditul teardown-ului runtime după eliminarea tuturor dependențelor și referințelor Channel.

## Archive 289 — cooperative chained cancellation and failure audit

### Modifications

- Extended `test/cases/flvm/029_channel_lock_contention/channel_lock_contention_test.c` with owner-cancellation propagation through a Channel waiter and two distinct `task.wait()` dependants.
- Added an intermediate-waiter cancellation case. It verifies the downstream dependent is woken immediately, then demonstrates that its own Channel operation can wait on the still-active owner until that owner is cancelled.
- Added `waiter_fail_after_lock.fl`: a Channel waiter wakes, retries and acquires the lock, then deliberately fails. The test verifies terminal failure cleanup releases the transaction and wakes its downstream task waiter.
- Updated `run.sh` to compile and pass the new bytecode program to the C harness.
- Runtime source was not changed; the existing wakeup and cleanup paths passed the expanded regression.
- Updated decisions, roadmap, runtime audit, this status, `plans/README.md`, `doc_src/TASK_RUNTIME_MODEL.md`, and the main README.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (49 sections).
- `bin/run_tests 'flvm[23]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[24]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[25]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[26]' -v -e --time` — 1/1 PASS (individual rerun after a batch interruption).
- `bin/run_tests 'flvm[27]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[28]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[29]' -v -e --time` — 1/1 PASS, including owner cancellation, intermediate waiter cancellation, and failure after Channel retry.
- `bin/run_tests 'flvm[30]' -v -e --time` — 1/1 PASS (individual rerun after a batch interruption).
- `bin/run_tests native -v -e` — 22/22 PASS.
- `bin/run_tests native_use -v -e` — 6/6 PASS.

The full default suite (1165 discovered tests) was not run. No pthread/thread-safety or worker-pool readiness is claimed. The source snapshot has no `.git` metadata, so branch/commit state cannot be verified.


## Archive 290 — cooperative runtime teardown and resource ownership audit

### Modifications

- Extended `test/cases/flvm/029_channel_lock_contention/channel_lock_contention_test.c` with `run_runtime_teardown_audit()`.
- Verified runtime destruction is rejected while a CREATED task and Channel remain registered.
- Verified a RUNNABLE task holding a Channel transaction cannot be destroyed; runtime and Channel destruction are rejected until cancellation rolls back the transaction and explicit task/Channel destruction occurs.
- Verified a WAITING Channel waiter prevents task/runtime destruction. Cancelling its owner wakes it, but the RUNNABLE waiter still pins the Channel and keeps the runtime alive until it is cancelled and destroyed.
- Verified COMPLETED, FAILED, and CANCELLED task records remain in the runtime registry and keep the runtime alive until explicit `flat_runtime_task_destroy()`.
- Verified the successful teardown sequence and that a newly created runtime starts independent task and Channel IDs at one.
- No runtime implementation changes were required; the existing lifecycle guards and ownership cleanup satisfy the covered cooperative cases.
- Updated `plans/01_DECISIONS.md`, `02_ROADMAP.md`, `03_RUNTIME_AUDIT.md`, this status, `plans/README.md`, `doc_src/TASK_RUNTIME_MODEL.md`, and the test case description.

### Validation

- `bin/run_tests 'flvm[29]' -v -e --time` — 1/1 PASS, including CREATED/RUNNABLE/WAITING/terminal teardown guards, Channel pinning, cancellation cleanup, and fresh-runtime reuse.
- `bin/run_tests 'flvm[22]' -v -e --time` — 1/1 PASS (task registry/scheduler lifecycle).
- `bin/run_tests 'flvm[28]' -v -e --time` — 1/1 PASS (Channel references and wait-cycle lifecycle).
- `bin/run_tests 'flvm[30]' -v -e --time` — 1/1 PASS (cooperative runtime stress).
- A combined command that ran `flvm[29]`, `[22]`, `[28]`, and `[30]` was interrupted by the command timeout while building/running `[30]`; `[30]` was rerun separately and passed.
- `make all -j2` — PASS (`done: all`).
- `make docs` — PASS (49 sections).
- `bin/run_tests 'flvm[15]' -v -e --time` — 1/1 PASS (active VM run prevents runtime destruction).
- `bin/run_tests 'flvm[17]' -v -e --time` — 1/1 PASS (runtime reuse after failed VM invocation).
- Full default suite (1165 discovered tests) — NOT RUN. No pthread/thread-safety or worker-pool readiness is claimed. The source snapshot has no `.git` metadata, so branch/commit state cannot be verified.


## Archive 291 — worker-pool architecture specification

### Scope

Specification/audit only. No runtime C implementation, pthread worker, public API, task lifecycle behavior, or Channel semantics were changed.

### Source findings

- Re-read `src/common/flat_runtime.c`, `include/flat_task.h`, `include/flat_channel.h`, `src/common/flat_channel.c`, `src/common/flat_vm_handle.c`, `src/common/vm.c`, native plugin host, logger, environment/path/locale helpers, memory stream fallback and WASM bridge.
- Confirmed that task registry/state/wait graph/scheduler operations are not consistently protected by the existing runtime atomic gate.
- Confirmed that the per-Channel atomic gate is not a pthread mutex and does not protect runtime registry/wakeup operations.
- Confirmed that native plugin registry/lazy preparation has process-wide locks, but native handler internals are not thereby thread-safe.
- Identified the mutable function-static HTTP multipart sequence in `src/lib/mod_http.c::http_ensure_boundary()` as a concrete unsynchronized shared-state item. The public `flat_runtime_run()` header permits concurrent runs on one runtime, but this does not certify every native handler for concurrent invocation.
- Recorded per-task VM ownership, deep-copy spawn arguments, runtime-owned task/Channel registries, logger, env/path/locale, memory stream and WASM constraints.

### Deliverables

- Added `plans/06_WORKER_POOL_SPEC.md` with verified current ownership, blockers, proposed lock hierarchy, worker dispatch and wakeup-race handling, cancellation safe points, Channel transaction semantics, native/plugin policy, output, startup/shutdown, worker failures, platform fallback and acceptance gates.
- Updated `plans/01_DECISIONS.md` with the worker-pool design baseline and explicit open API questions.
- Updated `plans/02_ROADMAP.md` with archive-291 completion and remaining gates.
- Updated `plans/03_RUNTIME_AUDIT.md` with source-level findings and the proposed synchronization baseline.
- Updated `plans/README.md` and the main README checkpoint.

### Validation

- `make all -j2` — PASS (`done: all`).
- `make docs` — PASS (49 sections).
- `bin/run_tests 'flvm[22]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[28]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[29]' -v -e --time` — 1/1 PASS.
- `bin/run_tests 'flvm[30]' -v -e --time` — 1/1 PASS (individual rerun).
- `bin/run_tests native -v -e --time` — 22/22 PASS.
- `bin/run_tests native_use -v -e --time` — 6/6 PASS.

A later combined selected run passed DOM, FLVM, HTTP and regex regressions, then timed out during the native suite after 19/22 cases; the full `native` suite and `native_use` suite were rerun individually and passed. The full default suite was not run. No complete-VM worker test exists in this checkpoint and none is claimed as passing. No pthread worker pool or general thread-safety guarantee is introduced.

### Next

Complete the static mutable-state audit across embedded native modules and supported optional plugins; fix or serialize the HTTP multipart sequence; then settle plugin concurrency and cancellation/shutdown API contracts before implementing workers.


## Archive 292 — native module thread-safety audit and HTTP boundary race fix

### Modifications

- Added `plans/07_NATIVE_THREAD_SAFETY_AUDIT.md`, covering all embedded native handler source files and built-in optional plugin entry points, plus directly shared process-owned helpers.
- Classified the main native state boundaries: VM/context-owned state, runtime-shared task/Channel bridge state, process-wide synchronized helper state, host-owned resources, and external library state.
- Replaced the unsynchronized function-static multipart boundary counter in `src/lib/mod_http.c` with `flat_http_boundary_next_sequence()`.
- Added `include/flat_http_boundary.h` and `src/common/flat_http_boundary.c`; the process-wide sequence uses `atomic_uint_fast64_t` and relaxed atomic fetch-add because only uniqueness/allocation ordering is required.
- Added `test/cases/flvm/031_http_boundary_concurrency/`: eight pthread callers allocate 40,000 sequence values and verify all are unique and present.
- Added an explicit worker-mode plugin policy to the audit/specification: `THREAD_SAFE`, `SERIALIZED`, `UNSUPPORTED`; unknown third-party plugins default to `UNSUPPORTED` until explicit capability metadata is implemented.
- Updated `Makefile` so the HTTP build links the new boundary allocator source.
- Updated decisions, roadmap, runtime audit, `plans/README.md`, main README, and the worker-pool specification.

### Validation

- `make all -j2` — PASS (`done: all`).
- `make docs` — PASS (49 sections).
- `bin/run_tests 'flvm[31]' 'http[28-32]' 'flvm[12-14]' -v -e` — 9/9 PASS.
  - `flvm[31]`: 8 pthread callers × 5,000 sequence allocations; uniqueness and complete range verified. A focused ThreadSanitizer build and an AddressSanitizer/UndefinedBehaviorSanitizer build of this C regression also passed.
  - `http[28-32]`: 5/5 multipart integration regressions PASS.
  - `flvm[12-14]`: existing logger, native registry and host staging concurrency regressions PASS.
- Full default suite (1167 discovered tests) — NOT RUN.
- No complete-VM worker test was added; no pthread worker pool or general thread-safety guarantee is claimed.
- Source snapshot has no `.git` metadata, so branch/commit state cannot be verified.

### Remaining gates

- Confirm external dependency concurrency guarantees for Lexbor, PCRE2, libcurl and supported platform C runtimes.
- Implement plugin capability metadata and enforcement.
- Complete runtime scheduler/task/Channel synchronization and lifetime-safe API entry/teardown.
- Add deterministic multi-worker VM tests and sanitizer validation.


## Archive 293 — external dependency concurrency audit and HTTP preflight

### Modifications

- Added `plans/08_EXTERNAL_DEPENDENCY_AUDIT.md` with the upstream/documented concurrency contracts and FlatL integration assessment for bundled PCRE2 10.49, bundled Lexbor 3.0.0, native libcurl and platform C runtime boundaries.
- Added `flat_http_prepare()` to `include/flat_http_transport.h`. The native curl implementation calls the existing once-only `curl_global_init()` path; the WASM Fetch implementation returns success as a no-op.
- Added `CURLOPT_NOSIGNAL=1L` to each native libcurl easy handle to avoid libcurl signal-handler manipulation in threaded use. DNS timeout behavior depends on the configured resolver backend.
- Updated worker-pool specification, native audit, runtime audit, decisions, roadmap, plans index and root README.
- No pthread worker pool, scheduler lock protocol or complete-VM concurrency guarantee was added.

### Validation

- `make all -j2` — PASS after the source changes.
- Selected regressions — 63/63 PASS across the following completed runs:
  - `bin/run_tests 'http[28-32]' 'dom[1-18]' 're[1-8]' 'flvm[29]' 'flvm[31]' -v -e` — 32/32 PASS before adding `flvm[32]`.
  - `bin/run_tests 'flvm[32]' -v -e` — 1/1 PASS (explicit transport initialization).
  - `bin/run_tests 'flvm[29-32]' -v -e` — 4/4 PASS (rerun as part of the later grouped run).
  - `bin/run_tests native -v -e` — 22/22 PASS (individual suite rerun after the grouped command timed out).
  - `bin/run_tests native_use -v -e` — 6/6 PASS.
  - DOM: 18/18; HTTP multipart mock regressions: 5/5; PCRE2 regex: 8/8.
  - `flvm[31]`: eight pthread callers × 5,000 sequence allocations; uniqueness/completeness regression PASS.
  - `flvm[32]`: `flat_http_prepare()` called twice and returns success both times.
- Validation host reports libcurl 8.10.1 with `AsynchDNS` and `threadsafe` features; system PCRE2 reports 10.46. Bundled PCRE2 is 10.49 without JIT. These are environment observations, not a cross-platform matrix.
- Full default suite (1167 discovered tests) — NOT RUN.
- `make docs` — PASS (49 sections).
- Source snapshot has no `.git` metadata; branch/commit state cannot be verified.

### Remaining gates

- Lexbor remains not certified until concurrent independent-document tests and sanitizer runs pass.
- Run concurrent complete-VM tests for PCRE2, DOM and HTTP after the worker scheduler exists.
- Validate libcurl runtime features and resolver behavior on each supported target; call `flat_http_prepare()` before worker creation.
- Implement plugin capability metadata/enforcement, cancellation request semantics, shutdown modes, scheduler synchronization and worker lifecycle.


## Archive 294 — Lexbor worker-mode status and serialized fallback

### Decision / documentation changes

- Changed Lexbor/DOM worker audit wording from an apparent exclusion/unsupported state to `PENDING_THREAD_SAFETY_VALIDATION`.
- Kept the eventual capability set unchanged: `THREAD_SAFE`, `SERIALIZED`, `UNSUPPORTED`. Pending is a qualification status, not a runtime capability.
- Agreed to attempt independent per-VM DOM concurrency first. If this cannot be certified, `SERIALIZED` is the preferred fallback; `UNSUPPORTED` is reserved for a demonstrated uncontainable constraint.
- Explicitly included Lexbor-backed document destruction in `flat_dom_runtime_destroy()`/VM teardown in the serialized boundary. Serializing only `dom.*` handler calls would be incomplete.
- Required the future DOM gate to be process-wide, bounded to a handler or teardown operation, and never nested with scheduler/Channel locks or held across task suspension, VM execution or blocking I/O.
- Kept Lexbor global allocator configuration setup-only and immutable while workers are active.
- No runtime code, mutex, worker pool, or DOM worker allowlist was added.

### Validation

- Documentation consistency checked across decisions, roadmap, runtime audit, worker-pool specification, native audit and external dependency audit.
- `make all -j2` — PASS (`done: all`).
- `make docs` — PASS (49 sections).
- `bin/run_tests 'dom[1-18]' -v -e` — 18/18 PASS (existing single-runtime DOM regressions only).
- Full default suite (1167 discovered tests) — NOT RUN.
- No concurrent complete-VM DOM test exists yet; no Lexbor worker-mode capability is claimed.

### Next

Add deterministic concurrent complete-VM DOM tests after the scheduler exists, validate bundled and supported system-Lexbor variants under sanitizers, then choose `THREAD_SAFE` or `SERIALIZED` from evidence. Keep `UNSUPPORTED` only for a demonstrated uncontainable constraint. Continue with cancellation/shutdown and plugin capability contracts before pthread worker implementation.


## Archive 295 — bundled Lexbor independent-context concurrency probe

### Changes

- Added `test/cases/flvm/033_lexbor_concurrency/lexbor_concurrency_test.c` and its `case.toml` to the existing `bin/run_tests` framework.
- The C test compiles the exact bundled Lexbor 3.0.0 amalgamation and runs eight pthreads. Each thread repeatedly owns and destroys its own HTML document, CSS parser, selector engine, callback state and serialization buffer.
- Each document lifecycle covers HTML parse, CSS selector parse/find, attribute mutation/readback, tree serialization, and cleanup. Total: 2,000 documents per run.
- No production runtime or DOM wrapper code changed. No process-wide DOM mutex was added.
- Updated decisions, roadmap, runtime audit, worker-pool specification, native/external dependency audits, DOM documentation, plans index and root README.

### Validation

- `bin/run_tests 'flvm[33]' -v -e` — 1/1 PASS.
- Direct bundled Lexbor pthread regression — 8 threads / 2,000 documents PASS.
- ThreadSanitizer build/run — PASS; no race reported in this test.
- AddressSanitizer + UndefinedBehaviorSanitizer build/run — PASS; no error reported.
- `bin/run_tests 'dom[1-18]' -v -e` — 18/18 PASS.
- `make all -j2` — PASS (`done: all`).
- `make docs` — PASS (49 sections).
- System-Lexbor variant — NOT RUN; no `lexbor` pkg-config package was available.
- Complete-VM concurrent DOM test — NOT RUN; current runtime/scheduler is not yet safe for concurrent host-driven VM runs.
- Full default suite (1168 discovered tests) — NOT RUN.
- Source snapshot has no `.git` metadata; branch/commit state cannot be verified.

### Conclusion and remaining gates

The bundled Lexbor independent-context test provides positive concurrency evidence and makes `THREAD_SAFE` a stronger candidate. It does not certify FlatL's full DOM integration or runtime. DOM remains `PENDING_THREAD_SAFETY_VALIDATION`; `SERIALIZED` remains the fallback if later complete-VM/build-matrix evidence requires it. Worker creation remains blocked by scheduler, task, Channel, cancellation, plugin and runtime-lifetime synchronization work.


## Archive 296 — cancellation request and worker shutdown specification

### Changes

- Added `plans/09_CANCELLATION_SHUTDOWN_SPEC.md` with the proposed request-only cancellation API, cancellation state/ownership rules, safe-boundary semantics, cleanup order, DRAIN/CANCEL lifecycle modes, join-before-destroy ordering, and future worker acceptance matrix.
- Updated `01_DECISIONS.md`, `02_ROADMAP.md`, `03_RUNTIME_AUDIT.md`, `06_WORKER_POOL_SPEC.md`, `07_NATIVE_THREAD_SAFETY_AUDIT.md`, `doc_src/TASK_RUNTIME_MODEL.md`, `plans/README.md`, and the root README.
- Preserved the current cooperative `flat_runtime_task_cancel()` behavior and host-thread confinement.
- No production C code, public API, asynchronous cancellation queue, shutdown implementation, pthread worker, or plugin metadata implementation was added. Archive 296 is specification-only.

### Validation

- `bin/run_tests 'flvm[23]' -v -e` — PASS (1/1); existing cooperative wait/wakeup/cancellation safe-point regression.
- `bin/run_tests 'flvm[29]' -v -e` — PASS (1/1); existing Channel wait graph, cancellation/failure cleanup, task/Channel lifetime and teardown guards.
- `bin/run_tests 'flvm[30]' -v -e` — PASS (1/1); cooperative task/Channel stress regression.
- `bin/run_tests 'flvm[33]' -v -e` — PASS (1/1); independent bundled Lexbor context pthread regression.
- `make all -j2` — PASS (`done: all`).
- `make docs` — PASS (49 sections).
- Test discovery reports 1168 tests; the full default suite was not run.
- No new runtime/test API was implemented in this specification-only archive.
- Source snapshot has no `.git` metadata; branch/commit state cannot be verified.

### Remaining gates

- Implement and test plugin capability metadata/enforcement.
- Implement scheduler synchronization, worker ownership, cancellation request/cleanup queue, DRAIN/CANCEL, join and runtime lifetime protocol.
- Add actual pthread tests for cancellation-vs-completion, cancellation of RUNNING/WAITING tasks, blocked DRAIN, CANCEL cleanup, and join/destroy ordering.
- Run complete-VM Lexbor/PCRE2/HTTP concurrency tests after the scheduler exists.


## Archive 297 — native module capability metadata and worker preflight

### Implemented

- Added the capability enum and process-wide module metadata table in `include/flat_native_capability.h` / `src/lib/native_capability.c`.
- Added built-in defaults, unknown-module rejection, pre-start overrides, and `flat_native_runtime_freeze_worker_capabilities()` (which serializes the freeze against lazy plugin loading). `PENDING` maps conservatively to `SERIALIZED`.
- Preserved `flat_native_plugin_init(reg)` and added optional plugin metadata symbol `flat_native_plugin_thread_capability()`. Bundled optional plugin entrypoints explicitly declare `THREAD_SAFE`; legacy external plugins without metadata are marked `UNSUPPORTED` for worker admission.
- Added `flat_native_runtime_worker_policy()` to prepare a module, reject unsupported worker use, and return `THREAD_SAFE` or `SERIALIZED`.
- Added `test/cases/flvm/034_native_capabilities/` (`flvm[34]`) for policy mapping, unknown-module rejection, override/freeze behavior and concurrent reads.
- Added normative documentation `doc_src/NATIVE_THREAD_CAPABILITIES.md` and linked it in `doc_src/index.json`.

### Not implemented

- No per-module mutex gate exists yet; `SERIALIZED` is returned as policy, not automatically applied around calls.
- The native dispatcher does not yet invoke worker preflight because worker mode and worker ownership do not exist.
- No pthread worker pool, scheduler synchronization, cancellation request API, DRAIN/CANCEL or join implementation exists.
- Built-in `THREAD_SAFE` declarations are source-audit admission baselines, not complete-VM concurrency certifications. DOM remains pending and task/channel remain unsupported.

### Validation

- `make all -j2` — PASS.
- `bin/run_tests 'flvm[34]' -v -e` — PASS (1/1; 8 threads, 1,600,000 capability-policy reads).
- `nm -D` confirmed `flat_native_plugin_thread_capability` is exported by all seven bundled optional plugin shared objects.
- `bin/run_tests 'flvm[31-35]' -v -e` — PASS (5/5).
- `bin/run_tests native -v -e` — PASS (22/22).
- `bin/run_tests native_use -v -e` — PASS (6/6).
- `bin/run_tests 'dom[1-18]' -v -e` — PASS (18/18).
- `flvm[34]` capability metadata test under ThreadSanitizer — PASS (8 threads, 1,600,000 policy reads).
- `flvm[34]` capability metadata test under AddressSanitizer/UndefinedBehaviorSanitizer — PASS.
- `make docs` — PASS (50 sections).
- Full default suite (1170 discovered tests) — NOT RUN.

## Archive 298 — platform mutex abstraction and native invocation gates

### Implemented

- Added `include/flat_sync.h` with POSIX `pthread_mutex_t`, Windows `SRWLOCK`, and single-threaded Emscripten no-op mutex implementations. The abstraction intentionally contains only mutex lock/unlock; thread create/join and condition variables remain future work.
- Added one static process-wide invocation gate per canonical module in `src/lib/native_capability.c`, exposed through `flat_native_module_gate_enter()` / `flat_native_module_gate_leave()`.
- Refactored `flat_native_invoke()` into a common wrapper and inner dispatcher. The wrapper resolves the canonical module and gates `SERIALIZED` and effective `PENDING` calls; `THREAD_SAFE` calls are not gated.
- Kept `UNSUPPORTED` modules callable in the current cooperative runtime. Worker-mode rejection remains the responsibility of `flat_native_runtime_worker_policy()` and future worker admission.
- Added the DOM teardown gate to `flat_dom_runtime_destroy()`, so Lexbor document destruction shares the same `dom` gate as DOM native calls.
- Added `test/cases/flvm/036_native_invocation_gates/` (`flvm[36]`) for exclusive serialized access, independent per-module progress, and DOM teardown blocking behind the gate.
- Added `plans/10_NATIVE_SYNC_GATES.md` and updated native capability documentation.

### Not implemented

- No pthread worker pool, scheduler mutex/condition-variable protocol, ready queue, worker ownership, or wake-pending protocol.
- No asynchronous cancellation request, DRAIN/CANCEL shutdown, worker join, or worker-owned VM cleanup.
- No worker admission enforcement in the scheduler. The existing worker preflight is available, but no worker dispatch boundary exists.
- No complete-VM concurrency certification for modules classified `THREAD_SAFE`; DOM remains `PENDING_THREAD_SAFETY_VALIDATION`.
- No Windows or Emscripten pthread runtime validation in this environment.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- `bin/run_tests 'flvm[31-36]' -v -e` — PASS (6/6).
- `bin/run_tests 'flvm[23-25]' -v -e` — PASS (3/3); `flvm[26]` and `flvm[27]` also PASS individually; `flvm[28-30]` PASS (3/3).
- `bin/run_tests native -v -e` — PASS (22/22).
- `bin/run_tests native_use -v -e` — PASS (6/6).
- `bin/run_tests 'dom[1-18]' -v -e` — PASS (18/18).
- `flvm[36]` under ThreadSanitizer — PASS (serialized plugin first-use dispatch, independent gates and DOM teardown gate).
- `flvm[36]` under AddressSanitizer/UndefinedBehaviorSanitizer — PASS.
- A combined `flvm[23-36]` run encountered intermittent runner/build timeouts around rebuilding the `flvm[26]`/`flvm[27]` integration binaries. Those IDs were rerun separately and passed; no complete grouped-range pass is claimed.
- Test discovery reports 1171 tests; the full default suite was NOT RUN.
- Windows and Emscripten builds were not available for validation.

## Archive 299 — scheduler synchronization foundation

### Implemented

- Extended `include/flat_sync.h` with cross-platform mutex lifecycle, condition variables, and thread create/join. POSIX uses pthreads; Windows uses SRWLOCK/CONDITION_VARIABLE and `_beginthreadex`; single-thread Emscripten explicitly rejects blocking waits and thread creation while retaining no-op mutexes.
- Added `include/flat_scheduler_sync.h` and `src/common/flat_scheduler_sync.c` with a dynamically growing MPMC FIFO ready queue of task IDs.
- Added `FlatTaskDispatchState` with `queued`, `worker_owned`, `wake_pending`, and dispatch tokens. Wakeups during worker ownership are coalesced and requeued once on release; stale tokens are rejected. Queue destruction rejects an open or non-drained queue.
- Added `test/cases/flvm/037_scheduler_sync_primitives/` (`flvm[37]`) to the existing `bin/run_tests` framework.
- Added `plans/11_SCHEDULER_SYNC_FOUNDATION.md` and updated architecture decisions/roadmap.

### Not implemented

- The ready queue and dispatch state are not connected to `FlatRuntime` or `FlatTaskRecord`.
- The current `FlatRuntime` atomic gate has not been replaced; task registry, wait graph, state queries, and task lifecycle APIs are not yet safe for concurrent host callers.
- No worker threads execute VM tasks. No scheduler mutex/condition wait loop, cancellation request, DRAIN/CANCEL, join, or worker-owned teardown exists.
- Channel registry and per-Channel atomic gate have not been converted to the future scheduler/Channel mutex protocol.
- No complete-VM concurrent execution or worker-pool readiness is claimed.

### Validation

- `flvm[37]` — PASS (4 producers, 4 consumers, 20,000 unique queue IDs; dispatch ownership/wake-pending/token checks; close/drain/broadcast).
- Full build, documentation build, sanitizer results and other selected regression results are recorded below after execution.

### Validation results

- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- `bin/run_tests 'flvm[37]' -v -e` — PASS (1/1; 4 producers, 4 consumers, 20,000 unique IDs).
- `bin/run_tests 'flvm[29]' -v -e` — PASS.
- `bin/run_tests 'flvm[30]' -v -e` — PASS.
- `bin/run_tests 'flvm[34]' -v -e` — PASS.
- `bin/run_tests 'flvm[36]' -v -e` — PASS.
- Focused `flvm[37]` binary under ThreadSanitizer — PASS.
- Focused `flvm[37]` binary under AddressSanitizer/UndefinedBehaviorSanitizer — PASS.
- Test discovery reports 1172 tests; the full default suite was NOT RUN.
- Windows and Emscripten builds were not available for validation. The current Linux build validates the POSIX implementation only.
- `bin/run_tests 'flvm[36]' -v -e` — PASS (rerun individually after a combined validation command hit the execution timeout at this case).


## Archive 300 — FlatRuntime scheduler mutex integration

### Implemented

- Replaced `FlatRuntime`'s `atomic_bool` spin gate with `FlatMutex scheduler_mutex`; mutex initialization/destruction is part of runtime lifecycle.
- Protected task ID reservation and registry publication, task start/wait/cancel/state/result/destroy, native task bridge registry lookups, wait-graph changes, active-run/scheduler-driver counters, and Channel registry/reference acquisition.
- Embedded `FlatTaskDispatchState` in `FlatTaskRecord`. The cooperative scheduler claims a token under the mutex, executes `flat_vm_step()` outside it, then publishes task result/state and releases ownership under the mutex.
- Integrated queued/worker-owned/wake-pending transitions into task start, wait, Channel wait, wakeup, cancellation and scheduler yield handling. Runtime selection remains a task-registry scan; the MPMC ready queue is not yet used.
- Rejected overlapping `flat_runtime_schedule()` calls. Rejected synchronous cancel/destroy when `dispatch.worker_owned` remains set, including a transient WAITING state published by a native wait callback before `flat_vm_step()` returns.
- Added owner-aware Channel acquisition so task validation and Channel reference pinning occur atomically under scheduler-registry then Channel locking. Automatic transaction abort/rollback now wakes waiters on each Channel released by task cleanup.
- Added `test/cases/flvm/038_runtime_scheduler_mutex/` (`flvm[38]`) using the existing `bin/run_tests` framework. It runs 128 tasks, starts 64 while scheduling is active, performs concurrent state queries, rejects a second scheduler driver, and rejects both cancellation and destruction of a RUNNING task. It also blocks the DOM gate while another thread cancels a yielded DOM task and destroys a CREATED DOM task, proving scheduler queries continue while VM teardown waits.
- Added `plans/12_RUNTIME_SCHEDULER_MUTEX.md` and updated the architecture decisions, roadmap, runtime audit, normative task runtime model, README and plans index.

### Not implemented / limitations

- No pthread worker pool or worker loop. Only one scheduler-driving thread is permitted.
- The MPMC ready queue remains a standalone primitive; the runtime still scans its task registry.
- `FlatChannel` still uses its existing per-Channel atomic gate; conversion to `FlatMutex` and the final lock-order audit remain open.
- No request-only cancellation API, DRAIN/CANCEL shutdown, condition-variable worker wait, worker join or post-join runtime teardown.
- `flat_runtime_destroy()` still requires the host to prevent concurrent new API entries.
- No complete-VM thread-safety or worker-pool readiness is claimed. Windows and Emscripten were not available for validation.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- `flvm[22]`, `[23]`, `[24]` — PASS individually.
- `flvm[25]` — PASS individually and in 100 direct repeated executions of the compiled test binary.
- `flvm[26]`, `[27]`, `[28]`, `[29]`, `[30]` — PASS individually.
- `flvm[31-38]` — PASS individually, including new `flvm[38]`.
- `native` — PASS (22/22); `native_use` — PASS (6/6); `dom[1-18]` — PASS (18/18).
- `flvm[38]` repeated 10 times before the final cancellation guard and 5 times after it — PASS.
- Focused `flvm[38]` under ThreadSanitizer — PASS (128 tasks; concurrent queries and starts; overlapping scheduler, RUNNING-task cancel and destroy rejected; DOM-gated VM cancellation/destruction leaves scheduler queries unblocked).
- An AddressSanitizer/UndefinedBehaviorSanitizer build attempt exceeded the execution timeout during full-source compilation; no ASan/UBSan result is claimed for archive 300.
- `bin/run_tests` reported 1173 discovered tests; the full default suite was NOT RUN.
- Windows and Emscripten builds were not available; only POSIX/Linux synchronization was exercised.


## Archive 301 — build target parity fixes

### Implemented

- Replaced the inline `flvm[32]` `pkg-config` invocation with `test/cases/flvm/032_http_prepare/run.sh`. The script uses libcurl pkg-config flags when available and executable, otherwise falls back to `-lcurl`.
- Reconciled `Makefile.wasm` with the current runtime source graph by adding `flat_locale.c`, `flat_runtime_log.c`, `flat_channel.c`, `flat_scheduler_sync.c`, `flat_vm_handle.c`, `native_capability.c`, `mod_task.c`, `mod_channel.c`, and the shared `flat_http_boundary.c` implementation.
- Guarded dynamic-plugin staging helpers in `native_plugin_host.c` with `FLAT_HAVE_DLOPEN`; Emscripten static plugin loading does not use these helpers.
- Added `plans/13_BUILD_TARGET_PARITY.md`.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- `bin/run_tests 'flvm[32]' -v -e` — PASS.
- `flvm[32]` with a non-executable `pkg-config` shim earlier in `PATH` — PASS via `-lcurl` fallback.
- `bin/run_tests 'flvm[31-38]' -v -e` — PASS (8/8).
- `bin/run_tests 'flvm[18]' -v -e` — PASS.
- `make -f Makefile.wasm -n ... fleditor-wasm` — PASS; all added source files are present in the generated emcc command.
- Actual Emscripten linking was NOT run: `emcc` is unavailable in this environment. Do not mark the WASM build verified until `make fleditor-wasm V=1` passes with the supported SDK.
- A full `bin/run_tests flvm` attempt hit the execution timeout while building/running the existing VM-owned lifecycle case; no test failure was reported by that attempt. Focused affected regressions passed.
- Test discovery reports 1173 cases; the complete default suite was NOT run.

### Scope / next work

No runtime semantics changed and no worker threads were added. Archive 301 only fixes the HTTP test's linker fallback and restores the missing common/native source files in the WASM target. Channel mutex conversion, lock-order audit and ready-queue integration remain future work from the archive 300 roadmap.


## Archive 302 — ready-queue integration and Channel mutex

### Implemented

- `FlatRuntime` owns and initializes `FlatReadyQueue`; runnable tasks are published to it on spawn/start, wakeup and quantum yield.
- The cooperative scheduler consumes IDs through nonblocking `flat_ready_queue_try_pop()` and claims dispatch under the same `scheduler_mutex` critical section. This avoids stale-ID reuse across WAITING/RUNNABLE transitions.
- Transaction-owning tasks retain priority; their ID is removed from the FIFO before claim. Other tasks follow FIFO queue order.
- WAITING, cancellation and task-destroy transitions remove queued IDs. Wakeups while a task is worker-owned are coalesced and published after ownership release. Queue publication failures leave runnable state recoverable for a later enqueue attempt.
- `FlatReadyQueue` now exposes nonblocking pop and ID removal; blocking pop remains available for future worker threads.
- `FlatChannel.gate` is now a `FlatMutex`; the per-Channel atomic spin gate is removed.
- Runtime creation/destruction owns ready-queue initialization and close/drain/destroy.
- Added `flvm[39]`: eight pthreads concurrently set/read one shared runtime Channel using independent value pools (2,000 iterations per thread). Updated `flvm[37]` to cover try-pop and FIFO removal. Updated `flvm[15]`'s minimal link command to include `flat_scheduler_sync.c`.
- Added `plans/14_READY_QUEUE_CHANNEL_MUTEX_INTEGRATION.md` and updated decisions/roadmap/docs.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- Focused FLVM cases `[15-30]` and `[31-39]` were run individually or in focused groups; all relevant cases passed. Grouped invocations that exceeded the execution window were rerun individually. The full default suite was NOT run.
- `flvm[37]` under ThreadSanitizer — PASS.
- `flvm[39]` under ThreadSanitizer — PASS (8 threads × 2,000 set/read iterations).
- `flvm[38]` under ThreadSanitizer — PASS on a diagnostic rerun (128 tasks; concurrent starts/queries and DOM teardown gate).
- AddressSanitizer/UndefinedBehaviorSanitizer compilation for `flvm[39]` exceeded the execution time limit; no ASan/UBSan result is claimed.
- POSIX/Linux only. Windows and Emscripten builds were not run in this archive.

### Remaining

- One cooperative scheduler driver remains; no worker thread loop/pool is implemented.
- No request-only cancellation, worker-owned cleanup queue, DRAIN/CANCEL shutdown, or join implementation.
- Runtime destruction still requires the host to prevent concurrent new API entries.
- Full-VM/native worker-mode readiness is not claimed.
- The Emscripten build issue from archive 301 remains an independent pending verification on a machine with `emcc`; archive 302 did not validate the actual WASM link.


## Archive 303 — request-only cancellation and scheduler-owned cleanup

### Implemented

- Added `flat_runtime_task_cancel_request()` with return contract: `0` accepted/idempotent, `1` already terminal, `-1` invalid runtime or unknown task ID.
- Added a per-task `cancel_requested` flag protected by `scheduler_mutex`; the request caller only publishes intent.
- The cooperative scheduler scans pending requests for unowned CREATED/RUNNABLE/WAITING tasks before selecting normal work, claims cleanup, and runs `flat_vm_cancel()` outside `scheduler_mutex`.
- A RUNNING task's current dispatch owner checks the request after `flat_vm_step()` returns and performs cancellation before releasing dispatch ownership. A long-running native call therefore delays cancellation safely.
- Cancellation commit clears outgoing wait metadata, rolls back task-owned Channel transactions, releases Channel references, publishes CANCELLED, then wakes dependents.
- A VM completion/failure reached before the request is observed wins and is not rewritten. The existing synchronous `flat_runtime_task_cancel()` API remains available and unchanged in purpose.
- Added `flvm[40]` covering CREATED/RUNNABLE/WAITING/RUNNING, idempotent requests, unknown IDs, terminal-result preservation, and a DOM-gated in-flight VM step.
- Added `plans/15_CANCELLATION_REQUEST_RUNTIME.md` and updated the normative task runtime model, decisions, roadmap and cancellation/shutdown specification.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- `bin/run_tests 'flvm[40]' -v -e` — PASS (1/1).
- `bin/run_tests 'flvm[23]' -v -e` — PASS (existing synchronous cancellation/wait regression).
- `bin/run_tests 'flvm[38]' -v -e` — PASS (scheduler ownership and concurrent API regression).
- `bin/run_tests 'flvm[39]' -v -e` — PASS (Channel concurrency regression).
- Test discovery reports 1175 cases; the full default suite was NOT run.
- Focused `flvm[40]` under ThreadSanitizer — PASS (including a request issued while the VM is blocked inside the DOM native invocation gate).
- AddressSanitizer/UndefinedBehaviorSanitizer compilation exceeded the execution time limit; no ASan/UBSan result is claimed for archive 303.
- POSIX/Linux only; actual Emscripten build remains pending user validation from archive 301.

### Remaining

- The cooperative scheduler currently scans task records for pending cancellations; there is no dedicated worker cleanup queue yet.
- No pool lifecycle state machine, DRAIN/CANCEL request API, blocked-DRAIN status, worker join or pthread worker loop.
- No complete-VM multi-worker concurrency guarantee.
- Runtime destruction still requires the host to prevent concurrent new API entries.


## Archive 304 — cooperative runtime shutdown state machine

### Implemented

- Added lifecycle states `FLAT_RUNTIME_RUNNING`, `FLAT_RUNTIME_DRAINING`, `FLAT_RUNTIME_CANCELLING`, and `FLAT_RUNTIME_STOPPED`.
- Added `flat_runtime_shutdown_request()` for DRAIN/CANCEL, plus lifecycle and shutdown-status queries. Repeated requests are idempotent; DRAIN cannot downgrade CANCELLING; DRAIN-complete runtimes can escalate to CANCEL when CREATED records remain.
- DRAIN rejects new task creation/start, native `task.spawn`, and new direct `flat_runtime_run()` calls. Existing started tasks remain schedulable. CREATED records are retained and are not auto-started.
- A quiescent DRAIN with unresolved WAITING tasks reports `FLAT_RUNTIME_SHUTDOWN_BLOCKED`.
- CANCEL publishes request-only cancellation for every nonterminal task, including CREATED; existing scheduler safe-point cleanup performs VM and Channel cleanup.
- Runtime destruction after a shutdown request requires STOPPED, in addition to the existing idle/task/Channel constraints.
- Added `flvm[41]` for DRAIN completion, admission rejection, CREATED retention and post-DRAIN escalation, blocked DRAIN, no downgrade, and CANCEL cleanup.
- Added `plans/16_RUNTIME_SHUTDOWN_STATE_MACHINE.md`.

### Validation

- `make all -j2` — PASS.
- `bin/run_tests 'flvm[41]' -v -e` — PASS (1/1).
- `bin/run_tests 'flvm[40]' -v -e` — PASS (request-only cancellation regression).
- `bin/run_tests 'flvm[38]' -v -e` — PASS (scheduler mutex/ownership regression).
- `bin/run_tests 'flvm[39]' -v -e` — PASS (Channel mutex concurrency regression).
- `make docs` — PASS (50 sections).
- Focused `flvm[41]` under ThreadSanitizer — PASS.
- Test discovery reports 1176 cases; full FLVM/default suite — NOT RUN.
- ASan/UBSan for the new lifecycle test — NOT RUN.
- POSIX/Linux only.

### Explicit limitations

- This is a cooperative shutdown lifecycle, not a worker pool. The host must call `flat_runtime_schedule()` to advance tasks and cancellation cleanup.
- No pthread worker creation, condition-variable worker loop, startup rollback, shutdown broadcast, or actual worker join is implemented.
- No worker-owned cancellation queue exists; the scheduler still scans pending cancellation requests.

### Next

Implement real worker creation/loop/join and convert the host-driven scheduler progress path into worker dispatch while preserving this lifecycle state machine.


## Archive 305 — runtime-owned worker pool

### Implemented

- Added `flat_runtime_workers_start(runtime, count, quantum)` and `flat_runtime_workers_join(runtime)` using the cross-platform `FlatThread` abstraction.
- Added startup barrier: worker threads do not execute tasks until the entire requested pool is created. Partial startup failure broadcasts stop and joins all threads already created.
- Converted `schedule_active` from a single-driver flag to an active scheduler-turn count for internal worker dispatch. The public host-driven `flat_runtime_schedule()` remains exclusive and is rejected while workers are started.
- Each worker executes at most one VM quantum per scheduler turn. Multiple workers may own different tasks concurrently; dispatch state and tokens prevent duplicate ownership. `flat_vm_step()` and native handlers remain outside `scheduler_mutex`.
- Added ready-queue wake epochs and non-consuming wait. Workers capture the epoch before attempting a quantum, preventing lost cancellation/shutdown notifications between state check and condition wait.
- Integrated DRAIN/CANCEL lifecycle with worker exit. STOPPED broadcasts to idle workers; join requires STOPPED and zero active scheduler turns. Runtime destruction rejects unjoined worker state.
- Request-only cancellation wakes idle workers. CANCEL includes CREATED tasks; DRAIN preserves CREATED tasks and may remain blocked by unresolved WAITING tasks.
- Added VM native-manifest preflight before worker startup and before new task publication in worker mode. Permitted optional plugins are loaded before capability freeze; HTTP manifests call `flat_http_prepare()` before workers; unsupported/unknown declarations reject startup/task creation. A process-wide native worker-mode guard also rejects unsupported dispatch as defense in depth; SERIALIZED/PENDING modules retain their process-wide invocation gate. The guard also applies to other runtimes while a pool is active.
- Promoted built-in `task` and `channel` capabilities from UNSUPPORTED to SERIALIZED after scheduler/wait-graph and Channel state synchronization. `dom` remains PENDING/effectively SERIALIZED; undeclared legacy plugins remain UNSUPPORTED.
- Added `flvm[42]`: four workers, 96 tasks, DRAIN and join, CANCEL and join, UNSUPPORTED `math` preflight rejection before startup and for new tasks after startup, and pre-join destroy/direct-run/scheduler admission checks.
- Added `plans/17_RUNTIME_WORKER_POOL.md` and updated decisions, roadmap, README, native capability and Task Runtime documentation.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- `bin/run_tests 'flvm[41]' -v -e` — PASS.
- `bin/run_tests 'flvm[42]' -v -e` — PASS.
- `flvm[38]`, `[39]`, `[40]`, `[41]`, and `[42]` each passed in separately completed runs.
- 100 consecutive plain executions of the `flvm[42]` test binary — PASS after fixing a worker shutdown race discovered during stress.
- Five consecutive ThreadSanitizer executions of the earlier worker-pool regression shape — PASS. The final expanded test was not re-run under TSAN: GCC rebuild exceeded the 300-second command limit and the available Clang TSAN runtime failed to link due missing libdispatch/Blocks symbols.
- A grouped run `flvm[38-42]` timed out after printing PASS for `[38]`, `[39]`, `[40]`; the remaining cases were run separately. No full FLVM/default suite pass is claimed.
- Windows worker execution was not tested. The single-threaded Emscripten branch was syntax-checked and rejects worker startup before capability freeze; `emcc` is unavailable for an actual WASM link. ASan/UBSan and the full FLVM/default suite were not run.

### Limitations

- Native capability preflight covers each VM's declared optional-native manifest; runtime-generated native calls outside that manifest remain protected only by the dispatcher guard.
- The worker-mode guard is process-wide, so unsupported native calls from other runtimes are rejected while any pool is active.
- Worker pool is fixed-size and one-shot per runtime. No resizing, restart, timed join or detached workers.
- No broad multi-worker task.wait/Channel contention, HTTP, DOM, plugin lifecycle or dependency stress matrix has been completed. This archive is not a blanket complete-VM thread-safety certification.
- Runtime destruction still requires host-side exclusion of new API entry; workers must be joined first.


## Archive 306 — worker task.wait and Channel contention audit

Archive 306 adds `flvm[43]`, which runs the existing `027_channel_native/program.fl` through a four-worker runtime pool. It checks two child tasks contending on a shared Channel transaction, parent `task.wait()` completion, the rule that a task cannot suspend while holding a Channel transaction, and DRAIN/join/teardown. The complete lifecycle is repeated 20 times in one process.

Validation: `make all -j2` PASS; `bin/run_tests 'flvm[43]' -v -e` PASS (20 runtime lifecycles); the dedicated binary also passed all 20 runs under GCC ThreadSanitizer with `halt_on_error=1`. This is a focused scenario and does not establish general wait-graph, cancellation, HTTP/DOM, plugin, Windows or Emscripten thread safety. No runtime behavior changed.

Next validation priorities: multi-chain wait graph under workers, simultaneous cancellation and Channel retry/wakeup, HTTP/DOM worker-mode lifecycle, plugin loading races, and deterministic partial worker-start failure injection.


## Archive 307 — worker wait-graph and cancellation audit

### Implemented

- Added `flvm[44]` with a four-task dependency chain `A -> B -> C -> D`; the reverse dependency `D -> A` is rejected as a cycle.
- The test requests cancellation of middle task B before worker startup, starts four workers, then drains. B becomes CANCELLED, A wakes and completes, and C wakes after D completes. DRAIN reaches STOPPED and workers join, demonstrating no stale wait edge in this scenario.
- Added a Channel waiter scenario: a waiter is driven into WAITING on a transaction owned by another task, receives request-only cancellation, and then worker-mode CANCEL cleans both waiter and owner. After join, both task records and the Channel can be destroyed.
- Added `make test-worker-wait-graph-cancel` and `plans/19_WORKER_WAIT_GRAPH_CANCELLATION_AUDIT.md`. Runtime synchronization semantics were not changed.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- `bin/run_tests 'flvm[40]' -v -e` — PASS.
- `bin/run_tests 'flvm[41]' -v -e` — PASS.
- `bin/run_tests 'flvm[42]' -v -e` — PASS.
- `bin/run_tests 'flvm[43]' -v -e` — PASS.
- `bin/run_tests 'flvm[44]' -v -e` — PASS.
- Dedicated test binary: 100 consecutive plain executions — PASS.
- Dedicated test binary: six consecutive GCC ThreadSanitizer executions with `halt_on_error=1` — PASS, no TSAN report.
- Test discovery reports 1179 cases; full FLVM/default suite — NOT RUN. ASan/UBSan, Windows and actual Emscripten link — NOT RUN.

### Remaining

- No broad worker-mode HTTP/DOM lifecycle or plugin loading race matrix.
- No deterministic partial worker-creation failure injection test.
- No Windows worker execution or actual Emscripten build validation.
- This audit does not certify arbitrary wait-graph topologies or complete-VM thread safety.


## Archive 308 — Termux test portability

### Implemented

- Fixed `types[108]` standalone link inputs by adding `src/common/flat_locale.c` and `_GNU_SOURCE`.
- Reworked `types[72]` corruption helper to insert a trailing byte inside the SCHM section at the SCHM/JBMX boundary, preserving subsequent offsets and asserting `invalid SCHM section`.
- Reworked `flvm[38]` to use a controlled DOM gate hold point so the RUNNING-state API checks do not depend on polling a short-lived VM instruction.
- Increased the `flvm[40]` wait deadline for the blocked DOM call from 5s to 30s.
- Added `plans/20_TERMUX_TEST_PORTABILITY.md`.

### Validation

- `flvm[38]`, `flvm[40]`, `types[72]`, `types[108]` — PASS individually.
- Dedicated `flvm[38]` and `flvm[40]` binaries — five consecutive runs each PASS.
- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- Full suite and Termux device rerun — NOT RUN.

### Limitations / next

The Termux log supplied exact linker errors for `types[108]` but did not include verbose failure details for `flvm[38]` and `[40]`. Their updated tests pass on this POSIX host; Termux confirmation is still required. After confirmation, resume the archive 307 roadmap: worker-mode HTTP/DOM lifecycle, plugin preparation/load races, and deterministic partial worker-start failure injection.


## Archive 309 — worker HTTP and DOM lifecycle audit

### Implemented

- Added `flvm[45]`, a real loopback HTTP server integration. Thirty-two tasks issue independent libcurl requests through four runtime workers; response status/body are asserted and the server records simultaneous active connections. The test unsets `FLAT_HTTP_MOCK_FILE`, ensuring the real curl transport is used. Worker startup preflight initializes curl through the HTTP manifest before thread creation.
- Added `flvm[46]`, which executes 48 independent DOM document lifecycles across four workers and asserts each VM's document contents.
- Added a DOM cancellation case: the host holds the serialized DOM invocation gate, the worker reaches RUNNING and blocks entering DOM, request-only cancellation is published, the gate is released, and CANCEL must complete VM teardown, join and destruction.
- Added Makefile targets `test-worker-http` and `test-worker-dom`.
- Added `plans/21_WORKER_HTTP_DOM_LIFECYCLE_AUDIT.md`.
- No runtime scheduling or capability policy changed. DOM remains `PENDING_THREAD_SAFETY_VALIDATION` with effective `SERIALIZED` fallback.

### Validation

- `make all -j2` — PASS.
- `make docs` — PASS (50 sections).
- `bin/run_tests 'flvm[45]' -v -e` — PASS.
- `bin/run_tests 'flvm[46]' -v -e` — PASS.
- HTTP worker test binary repeated 10 times — PASS; maximum observed simultaneous loopback connections: 4.
- DOM worker test binary repeated 10 times — PASS.
- Final GCC ThreadSanitizer builds: HTTP 10/10 consecutive runs PASS; DOM 10/10 consecutive runs PASS.
- HTTP ASan/UBSan run — PASS. DOM ASan/UBSan build exceeded the execution limit before producing a test binary.
- The complete default suite, Windows and actual Emscripten link were not run. The grouped `flvm[38-46]` invocation hit the command time limit; every selected case 38–46 passed in separately completed invocations.

### Next

Audit plugin loading/preflight races and add deterministic worker-thread creation failure injection before making any worker-pool policy or scheduler changes.


## Archive 310 — Termux worker-test failure diagnostics

- Corrected `flvm[34-35]` to match the implemented worker capability policy: `task` and `channel` are `SERIALIZED`; legacy plugin and post-freeze lazy loading remain rejected.
- Improved `bin/run_tests` exec failure messages to include the tail of captured command output.
- `make all -j2`, `flvm[34-35]`, and individual `flvm[38]`, `[40]`, `[42]`, `[43]`, `[44]`, `[45]`, `[46]` passed on the available POSIX host. `flvm[43]` also passed five direct repeated runs.
- The six failures originally observed on Termux are not yet diagnosed. No runtime behavior was changed; use the improved output in the next Termux run before making platform-specific changes.


## Archive 311 — complete shell-capture tails

### Implemented

- POSIX `flat_port_shell_capture()` now wraps the entire command list in `( ... ) 2>&1`, ensuring stderr from an earlier failed compile/build stage is captured, not only stderr from the final command.
- POSIX capture drains the pipe fully and stores a rolling tail of up to 4095 bytes.
- Windows capture also drains the child pipe while retaining the final output bytes.
- Added `port[2]` and `port[3]` regression cases for compound-command stderr and large-output tail retention.
- Added `plans/23_SHELL_CAPTURE_DIAGNOSTICS.md`. No runtime or worker implementation changed.

### Validation

- `make all -j2` — PASS.
- `bin/run_tests 'port[2-4]' -v -e` — PASS.
- `flvm[34-46]` — every case passed in an individually completed invocation.
- Grouped `flvm[34-46]` did not complete within the available command limit; this is recorded as NOT PASS rather than inferred from individual runs.
- Termux rerun — PENDING.


## Archive 312 — worker-test stage markers

- Added stderr stage markers to the compound commands for `flvm[38]`, `[40]`, `[42]`, `[43]`, `[44]`, `[45]`, and `[46]`. The markers identify FlatL compilation, harness compilation, and harness execution.
- `make all -j2` — PASS.
- `bin/run_tests 'port[2-4]' -v -e` — PASS.
- Each of the seven focused worker tests passed individually on the available POSIX host. One combined shell loop hit its overall time limit while running `[45]`; `[45]` and `[46]` then passed in separate invocations.
- Termux validation — PENDING. No runtime implementation or semantics changed.


## Archive 313 — signal-aware process status

- [x] Preserve POSIX `pclose()` signal termination as a negative signal number rather than mapping it to exit code 1.
- [x] Format signal termination distinctly in `bin/run_tests` error output.
- [x] Keep normal exit codes unchanged and leave Windows process capture unchanged.
- [x] Add `port[5]` to validate POSIX signal status preservation.
- [ ] Re-run `flvm[38-46]` on Termux and determine whether each failing harness exits normally or is killed by a signal.

**Archive 313 result:** a local POSIX `popen()`/`pclose()` reproduction confirmed that a child terminated by SIGSEGV is observable as `WIFSIGNALED` with signal 11. The change is diagnostic-only. Termux validation is pending.


## Archive 318 — multi-runtime worker-mode ownership

- Extended `flvm[42]` with independent-runtime worker-mode reference tests: second-runtime partial-start rollback, overlapping pools, one-runtime join while another remains active, last-runtime release, and concurrent joins on two distinct runtimes.
- Audited `g_worker_mode_users`: the existing atomic reference count and each runtime's `worker_mode_entered` ownership flag satisfy the tested interleavings; no production synchronization change was justified.
- Added `plans/30_MULTI_RUNTIME_WORKER_MODE_OWNERSHIP.md` and updated the worker-pool plan and roadmap.
- Validation: `make all -j2`, `make docs`, all 13 selected tests (`flvm[13]`, `[34-36]`, `[38-46]`) passed individually; final expanded `flvm[42]` passed under AddressSanitizer and UndefinedBehaviorSanitizer. A grouped 13-test run and a later loop exceeded the execution limit, so only completed individual test runs are counted. Full 1185-test suite, Windows worker execution and actual Emscripten linking remain unverified.


## Archive 319 — FlatThread join ownership

- Added `workers_joining`, protected by `scheduler_mutex`, so only one caller can join a given runtime's worker handles at a time. Concurrent same-runtime join callers are rejected; a failed join clears the operation claim but preserves unjoined handles for retry.
- `flat_runtime_destroy()` now also rejects while the join operation owns worker state. Concurrent destroy/API entry remains unsupported and must be excluded by the host.
- Windows `flat_thread_join()` now checks `CloseHandle()` and preserves the stored handle if closing fails. POSIX `pthread_join()` keeps the valid marker on error and clears it only on success; native error codes are preserved.
- Extended `flvm[42]` with four simultaneous callers joining the same stopped runtime; exactly one caller must succeed.
- Validation: `make all -j2` PASS; `flvm[42]` PASS; dedicated worker-pool harness 20/20 PASS. Windows execution, actual Emscripten linking and the full 1185-test suite remain unverified.

**Next:** follow `plans/02_ROADMAP.md`: broaden worker-mode stress coverage for multiple wait graphs and simultaneous cancellation/cleanup interleavings, while tracking Windows and Emscripten as separate platform validation gates.


## Arhiva 320 — worker multi-graph cancellation stress

A fost adăugat testul `flvm[47]`, care creează opt grafuri independente de câte patru task-uri, lansează simultan opt cereri de anulare din thread-uri host și verifică DRAIN, join, stările terminale și cleanup-ul complet. Harness-ul repetă scenariul de cinci ori per execuție.

Verificări locale POSIX: `make all -j2`, `make docs`, `flvm[39]`, `flvm[40-47]` PASS în rulări individuale; `flvm[47]` a trecut și cinci execuții consecutive, ASan și UBSan. Nu a fost necesară modificarea codului de producție. Matricea generală de stress rămâne deschisă; Windows, build-ul Emscripten real și suita completă de 1186 teste nu sunt validate în această etapă.


## Arhiva 321 — worker Channel / shutdown stress

A fost adăugat `flvm[48]` cu două scenarii: (1) 32 de writer tasks pe patru Channels, opt tranzacții per Channel, sub patru workers, cu verificarea valorilor finale; (2) patru Channel waiters cu patru owner tasks CREATED, DRAIN BLOCKED, patru cereri concurente de anulare, DRAIN până la STOPPED, join al worker pool-ului și apoi CANCEL cooperativ pentru owner tasks. Testul verifică stările terminale și distrugerea task-urilor/Channel-urilor după eliberarea referințelor.

Validare locală POSIX: `make all -j2`, `make docs`, `flvm[48]`, cinci execuții directe consecutive și harness-ul sub ASan, UBSan și TSAN — PASS. Testele `[39]`, `[41]`, `[42]`, `[44]`–`[48]` au trecut în rulări finalizate individuale; rularea grupată `[39] [41-48]` a depășit limita după `[43]`, iar `[44]`–`[48]` au fost reluate separat. Nu a fost necesară modificarea codului de producție. Suita completă de 1187 teste, Windows și linking Emscripten real rămân neverificate.

Archive 322: added `flvm[49]` for converging wait-graph DAG cancellation stress. The worker pool implementation is unchanged; platform validation remains open.


## Archive 323 — staged worker DAG cancellation

`flvm[50]` extends the converging DAG coverage with four independent 10-task graphs, deterministic 2–4 / 5–3 leaf fan-out splits, eight real workers and cancellation staged at RUNNING and WAITING states. One graph drains untouched as a control. Three rounds validate exact terminal states, worker join and full task/runtime cleanup. `flvm[47–50]`, `make all -j2`, and `make docs` passed locally; `flvm[50]` also passed six consecutive direct executions and ASan/UBSan/TSAN. No production runtime change was needed. The full suite and Windows/Emscripten worker gates remain open.


## Archive 324 — seeded worker DAG stress

- Added `flvm[51]` with reproducible seeded DAG generation (16 tasks, acyclic forward-only wait edges, variable fan-in/disconnected components) and four concurrent request-only cancellation callers.
- Six deterministic seeds run twice; the test compares topology/cancellation signatures, then checks exact terminal states after six-worker DRAIN, joins workers and destroys all resources.
- No production scheduler or public API change was required. The case complements `flvm[50]`, which continues to cover cancellation during live RUNNING/WAITING execution.
- Validation: `flvm[51]` runner PASS, three additional direct executions PASS, ASan PASS, UBSan PASS, direct TSAN harness PASS. The TSAN runner invocation exceeded the command limit and is not counted. `flvm[47-49]` passed before a grouped command timeout; `flvm[50]` and `[51]` passed separately. `make all -j2` and `make docs` PASS (50 sections).
- User-reported Termux validation of archive 320: `bin/run_tests flvm` passed 47/47 with 1186 discovered overall in 7:40.819. This is Android validation of archive 320 only, not tests added later.
- Windows worker execution, actual Emscripten linking and the full default suite remain open. See `plans/36_WORKER_SEEDED_DAG_STRESS.md`.


## Archive 325 — mixed worker shutdown escalation and bounded soak

- Added `flvm[52]`: 24 tasks per runtime (18 started, six CREATED), a forced wait edge from started work into the CREATED suffix, and eight host threads concurrently publishing a deterministic mix of DRAIN and CANCEL requests. Every round requires CANCEL escalation, all 24 tasks terminal as CANCELLED, worker join, and complete task/runtime destruction.
- Repeats 12 runtime lifecycles with distinct deterministic seeds.
- Validation: `bin/run_tests 'flvm[52]' -v -e` PASS; ten additional direct harness executions PASS (120 runtime cycles / 2,880 task instances); ASan PASS. Normal harness compilation PASS. UBSan compilation exceeded the available command limit and is not counted; TSAN not run. No production scheduler change was required.
- User-reported archive-320 Android baseline remains 47/47 FLVM tests PASS; archive 325 and tests 48–52 have not yet been validated on Termux. Windows worker execution and actual Emscripten linking remain open. See `plans/37_WORKER_MIXED_SHUTDOWN_SOAK.md`.


**Archive 326 — worker failure isolation and lifecycle soak:** added `flvm[53]` with 100 runtime create/start/DRAIN/join/destroy cycles per invocation. Each cycle runs two intentional failing tasks alongside six healthy tasks on four workers and verifies that failure remains task-local. The harness passed the normal runner, four additional completed repetitions, and ASan/UBSan/TSAN. `make all -j2` and `make docs` passed. A fifth extra repeat and the grouped `[47-53]` command hit the outer execution limit; those incomplete attempts are not counted. Windows and actual Emscripten validation remain open.


**Archive 327 — Emscripten single-thread worker gate:** audited `flat_sync.h`'s no-pthreads branch and added `flvm[54]`. The test builds the runtime source set with the host compiler, `-D__EMSCRIPTEN__`, and no `-pthread`; it verifies inert mutex operations, rejected blocking wait/thread operations, `flat_threads_supported() == 0`, clean rejection of `flat_runtime_workers_start()`, unchanged RUNNING lifecycle, and successful runtime destruction. The target and runner test passed (1/1). This is a host-compiler branch simulation, not an actual Emscripten build. `emcc`/`emcmake` and Windows execution remain unavailable; no production scheduler change was made. See `plans/39_EMSCRIPTEN_SINGLE_THREAD_WORKER_GATE.md`.


## Archive 328 — Windows FlatSync / FlatThread audit

- Audited the Windows synchronization wrappers and the ready-queue condition-variable predicate loops.
- Corrected `flat_thread_create()` in the Windows and POSIX branches so a fresh wrapper is marked non-joinable before function validation/native creation; callers must pass a fresh or successfully joined wrapper, never overwrite a live handle.
- Removed the Windows-only trampoline write to `FlatThread.result`; the trampoline now owns only its `{fn,arg}` start record and discards the function return value, matching POSIX behavior.
- Added `flvm[55]` and `make test-flat-thread-contract` for failed-create state, condition wakeup, join, and repeated-join rejection.
- Validation on local POSIX host: `make all -j2`, `make docs` (50 sections), `flvm[37]`, `flvm[42]`, `flvm[55]`, and the dedicated `flvm[55]` harness under ASan/UBSan PASS. Windows compile/run remains unavailable; `_WIN32_WINNT >= 0x0600` must be configured for SRWLOCK/CONDITION_VARIABLE APIs. Actual Emscripten build remains unavailable.


## Archive 355 — DOM `createFrag`

- Added `dom.createFrag(page)` backed by Lexbor `DocumentFragment`; the short public name was confirmed by the user.
- Existing `append`/`prepend`/`insertBefore` accept fragments as child nodes. Lexbor transfers fragment children in order; the fragment handle remains valid and becomes empty. Nested fragment composition is supported.
- `children(fragment)` returns direct element children, enabling inspection before insertion. Fragment handles follow the same document ownership and close-time invalidation rules as other DOM nodes.
- Added `dom[21]` for fragment creation, nested composition, ordered insertion, empty-after-insertion semantics and serialization.
- Validation: `make all -j2` PASS; `bin/run_tests dom -v -e` PASS (21/21). `make docs` PASS; full default suite attempt timed out at `flvm[53]` (all earlier cases passed). `flvm[54-57]` passed separately (4/4); no full-suite PASS is claimed.
- See `plans/64_DOM_DOCUMENT_FRAGMENT.md`; archives 353–355 DOM work is summarized in `plans/63_DOM_MUTATION_API.md`.


## Archive 356 — DOM node cloning

- Added `dom.clone(node, deep)` backed by Lexbor node cloning/import within the source node's owning document. `deep` is a required BOOL.
- Shallow copies preserve the node and its attributes but omit children; deep copies include the descendant subtree. The source remains unchanged and the clone is detached with a fresh FlatL node handle.
- Cloning is supported for exposed DOM nodes, including DocumentFragment; document, document-type and attribute nodes are rejected.
- Added `dom[22]` covering shallow/deep copies, attributes, descendant content, insertion, source preservation and text-node cloning.
- Validation: `make all -j2` PASS; `make docs` PASS (50 sections); `bin/run_tests dom -v -e` PASS (22/22); focused `dom[22]` PASS. Full default suite selected 1,176/1,219 tests and timed out during `flvm[53]`; all tests visibly completed before timeout passed, but the full suite is not claimed PASS.
- See `plans/65_DOM_NODE_CLONING.md`.


## Archive 359 — runtime event-source broker foundation

- Added the host-side runtime event broker API in `include/flat_runtime_event.h`: subscribe, unsubscribe, publish and dequeue.
- Event sources are selected by numeric `sourceId` plus explicit `sourceKind` and `eventName`; no resource objects are introduced. All socket transports can share `sourceKind = "socket"`.
- Published FlatL values are deep-copied per matching subscription into runtime-owned queue nodes. Per-subscription queue capacity is 256; overflow rejects the publication without partial fan-out.
- Added `flvm[58]` for namespace separation, fan-out, value-copy semantics, empty queues and unsubscribe.
- Validation: `make -j2 bin/flc bin/flvm` PASS; `bin/run_tests 'flvm[58]' -v -e` PASS (1/1). Full suite and sanitizers not yet run.
- This is only the event-broker foundation. `task.spawnFor()`, handler dispatch, serial/parallel policies, source adapters and persistent FLEditor WASM sessions remain unimplemented.
- See [66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md](66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md).


### Event-driven tasks — archive 360

- Added `flat_runtime_event_pending()` to inspect queued events for a subscription.
- Successful event publication now wakes runtime ready-queue waiters after releasing the scheduler mutex.
- Producers still do not execute VM code.
- `task.spawnFor()`, automatic event-to-task dispatch, serial/parallel policies, and FLEditor persistent sessions remain unimplemented.
- Validation: `make -j2 bin/flc bin/flvm` PASS; focused broker integration test PASS. `bin/run_tests` was absent from the supplied archive and was not run.


### Event-driven task dispatch (archive 361)
- Added `flat_runtime_event_spawn_next()` to convert one queued subscription event into a standard runnable task. Event payload is argument 0; bound values follow. Dispatch is guarded per subscription, and failed task creation does not consume the event.
- Added `flvm[59]` integration coverage. This is a C runtime primitive only; the FlatL `task.spawnFor()` native API and automatic scheduler-driven dispatch are not yet implemented.

- Archive 362 adds `flvm[60]` for multiple queued events dispatched into separate runnable tasks before scheduling. It verifies distinct task IDs, FIFO event delivery, bound argument delivery, and successful completion of both handlers. This remains a C-level dispatch test; public `task.spawnFor()` is not yet implemented.


### Event-driven tasks — archive 363

- Added `flat_runtime_event_subscribe_handler()` for persistent runtime-owned handler registrations, including handler arity validation and deep-copied bound arguments.
- Integrated one-event-at-a-time dispatch into the cooperative scheduler; each event creates a normal isolated runnable task with event payload first and bound arguments after it.
- Unsubscribe is blocked during dispatch and releases queued events plus persistent argument copies.
- Added `flvm[61]` automatic-dispatch integration test. Existing event broker and dispatch tests 58–60 pass.
- The public FlatL `task.spawnFor()` native, cancellation native, serial mode, maxActive/overflow configuration and source adapters remain pending.


### Event-driven tasks — archive 365
- Added `FlatEventDispatchMode` and `flat_runtime_event_subscribe_handler_mode()` with parallel and serial policies; the existing C registration function remains backward-compatible and defaults to parallel.
- Serial subscriptions maintain an active-handler count. The scheduler and direct C event-to-task dispatch both enforce one active non-terminal handler task per serial subscription, preserving FIFO event order. Completion, failure and cancellation release the active slot; unsubscribe is rejected while a handler is active.
- Added `flvm[63]` to verify that a second event remains queued until the first serial handler reaches a terminal state, then is delivered in FIFO order.
- The FlatL `task.spawnFor()` native still uses parallel mode; native mode options, `maxActive`, configurable overflow/backpressure and source adapters remain pending.
- Validation: `make -j2 bin/flc bin/flvm` PASS; `flvm[63]` C integration harness PASS. `bin/run_tests` is absent from this supplied workspace, so the selector/full suite was not run.

### Event-driven tasks — archive 366
- Added `task.spawnForMode(sourceId, sourceKind, eventName, #handler, mode, ...args)` to expose `parallel` and `serial` policies through the FlatL native API.
- Kept `task.spawnFor()` unchanged and parallel by default, avoiding ambiguity with existing bound arguments.
- Added `flvm[64]` for native serial-mode FIFO dispatch and bound-argument delivery.


## Current checkpoint — archive 367 (2026-11-28)

- Added `task.spawnForLimit(sourceId, sourceKind, eventName, #handler, mode, maxActive, ...args)`. `maxActive` is a positive whole NUMBER; `parallel` dispatches no more than that many non-terminal handler tasks per subscription. `serial` remains capped at one regardless of the supplied limit.
- Added `flat_runtime_event_subscribe_handler_options()` while preserving the previous C registration APIs and their compatibility defaults.
- Added `flvm[65]` and `flvm[66]`; the complete FLVM suite passed: 66/66. `make -j2 all` and `make docs` passed. ASan/UBSan and the full default suite were not run.
- Remaining: configurable queue capacity and overflow/backpressure, failure/source-close/shutdown semantics, native sockets adapters, and persistent FLEditor WASM sessions.


## Current checkpoint — archive 368 (2026-11-28)

- Unified the public FlatL event-subscription configuration in `task.spawnFor(sourceId, sourceKind, eventName, #handler, options?, ...boundArgs)`. The optional OBJECT supports `mode`, `maxActive`, `queueCapacity` and `overflow`.
- Defaults: `parallel`, no additional active-handler cap, queue capacity 256, overflow `wait`. `serial` always allows one active handler; `parallel` obeys `maxActive`.
- Added per-subscription queue capacities and all four overflow policies. `wait` returns C publish status `-2` for host-side retry/backpressure; `error` returns `-3`; `dropOldest` replaces the oldest queued item; `dropNewest` skips the new event for that subscription. WAIT/ERROR fan-out is atomic.
- Preserved the existing C `flat_runtime_event_subscribe_handler_options()` signature and added `flat_runtime_event_subscribe_handler_config()` for the richer options structure. Existing FlatL `task.spawnForMode()` and `task.spawnForLimit()` remain compatibility helpers; new code should use the options OBJECT.
- Updated `doc_src/natives/task.md`, `doc_src/TASK_RUNTIME_MODEL.md`, plan 66, roadmap and implementation status.
- Added `flvm[67-70]`; validation `make -j2 all`, `make docs`, and `bin/run_tests 'flvm[58-70]' -v -e` all PASS (13/13 selected tests). Full default suite and ASan/UBSan were not run.
- Remaining: sockets/native host adapters, source close/error lifecycle, pause/resume/info controls if still desired, and persistent FLEditor WASM event sessions.


## Current checkpoint — archive 370 (2026-11-28)

- Archives 357–368 implement the generic event broker, persistent FlatL `task.spawnFor()` subscriptions, event-first payload binding, `serial`/`parallel`, `maxActive`, bounded queue capacity and overflow policies. Archive 369 adds the shared C socket event adapter with `sourceKind = 'socket'`.
- Archive 370 adds a synchronous native libcurl WebSocket transport foundation in `include/flat_ws_transport.h` / `src/http/flat_ws_transport.c`. It supports `ws://` and `wss://`, text/binary frame send, bounded individual-frame receive, timeouts and explicit close. Native HTTP-enabled builds require libcurl 7.86.0+.
- This is not yet the FlatL `sockets` module: no `sockets.wsConnect()` native, numeric socket ID registry, background/event-loop reader, or direct publication to `FlatRuntime` exists yet. Browser WebSocket support also remains a separate JS bridge.
- Validation: `make -j2 all` PASS; `make docs` PASS; `bin/run_tests 'flvm[71-72]' -v -e` PASS (2/2). No live WebSocket echo test, full suite, WASM build or ASan/UBSan validation was run.


## Archive 371 — WebSocket runtime event bridge

- Added `FlatWsEventClient` host API with background reader thread, synchronized send and explicit stop/join lifecycle.
- Reader publishes `socket/open`, `socket/receive`, `socket/close`, and `socket/error` through the existing runtime socket adapter. Receive payload is `{ opcode: NUMBER, data: STRING }`; ping/pong are handled by transport.
- `wait` queue backpressure is retried by retaining the current frame; no FlatL VM is executed by the transport thread.
- Runtime must outlive all event clients; stop clients before runtime destruction.
- Added `flvm[73]` loopback WebSocket integration test, with a capability fallback for libcurl builds without `ws`/`wss`. Current linked libcurl 8.10.1 lacks both protocols, so only the explicit unsupported-capability path was exercised here.
- Validation: `make -j2 all`, `make docs`, `bin/run_tests 'flvm[71-73]' -v -e` PASS (3/3). Live WebSocket path, full suite and ASan/UBSan remain unverified.
- Still pending: FlatL `sockets` native functions and ID registry, browser WebSocket bridge, persistent FLEditor WASM runtime session.


### Event sources / sockets — archive 372

Runtime-owned WebSocket registry implemented at the C host boundary. Numeric socket IDs are allocated by `FlatRuntime`; send/close are synchronized; runtime destruction is rejected while registered sockets remain. `flvm[74]` covers the registry lifecycle and capability-dependent WebSocket path. The FlatL `sockets` native module is not yet exposed.


### WebSocket FlatL native bridge (archive 373)

Initial FlatL API is available in runtime-owned task VMs: `sockets.wsSupported()`, `sockets.wsConnect(url)`, `sockets.wsSend(socketId, message)`, and `sockets.wsClose(socketId)`. Connection IDs are numeric and event subscriptions continue to use `sourceKind = 'socket'`. The connect handshake is synchronous; text send is supported. A real network handshake and end-to-end receive test still depend on a libcurl build with WebSocket protocol support.


Validation update: user-reported archive 372 FLVM suite result: 73 passed, 0 failed. Archive 373 local validation: 75/75 FLVM tests passed.


### WebSocket native API follow-up — archive 374
The sockets native API now supports `sockets.wsSendBinary(socketId, bytes)` in addition to text sends. `sockets.wsConnect(url, connectTimeoutMs?, maxFrameBytes?)` accepts optional bounded positive-integer settings (defaults: 10000 ms and 1 MiB). The task-native bridge now carries the frame opcode and connect settings. The existing send timeout remains 10 seconds. A real network round-trip remains pending on a libcurl build with WebSocket protocol support.


### Archive 375 — WebSocket open-event replay

- The runtime remembers the initial `socket/open` event until the first matching subscription is created. This closes the ordering gap between synchronous `sockets.wsConnect()` and the subsequent FlatL `task.spawnFor()` call.
- `socket/close` clears the retained open marker, preventing a subscription created after closure from receiving a stale open notification.
- The loopback WebSocket integration test now subscribes after connect and, on WebSocket-capable libcurl builds, exercises text and binary frames in both directions. The local linked libcurl lacks `ws`/`wss`, so only its unsupported-capability fallback was executed.
- Validation: `make -j2 all`, `make docs`, and `bin/run_tests 'flvm[71-75]' -v -e` PASS (5/5). Full FLVM suite and ASan/UBSan are not yet run for this archive.

Full-suite note for archive 375: `bin/run_tests --categ=default -e` exceeded the 300-second execution window before producing a final summary. This is not recorded as a pass or as a test failure; the complete `flvm` suite and the focused socket tests completed independently.


### WebSocket pre-subscription event buffering (archive 376)

Implemented bounded replay for early `socket/receive` events: 256 frames per socket and 4096 across the runtime. The first matching subscription receives retained frames FIFO, respecting its queue capacity and overflow policy. Hard overflow is surfaced as `socket/error` and closes the reader. `flvm[71]` covers FIFO replay and capacity overflow; targeted validation passed (`flvm[15]`, `flvm[71-75]`). Full FLVM validation timed out before completion and remains pending.


## Archive 377 — FLEditor WASM WebSocket link fix

- Split the native WebSocket transport build capability from HTTP Fetch with `FLAT_WITH_WEBSOCKET`. It defaults to `FLAT_WITH_HTTP` for native builds and is disabled for `FLAT_WASM_BUILD`.
- Kept the FlatL `sockets` native module and its handlers in the WASM build when HTTP is enabled. In this build, `sockets.wsSupported()` reports false and connect/send/close fail through the existing unsupported runtime stubs; this avoids pretending that the native libcurl/pthread transport is available in the browser.
- Kept browser HTTP Fetch enabled and added `src/lib/mod_sockets.c` to the WASM source list, resolving the missing native handler symbols. Native WebSocket event-client and transport objects are no longer referenced by `flat_runtime.c` in WASM builds.
- Validation in this environment: `make -j2 all` PASS; `make docs` PASS; `bin/run_tests 'flvm[71-75]' -v -e` PASS (5/5); `bin/run_tests flvm -e` attempted but exceeded 300 seconds after test 53 without final summary; compile-only checks of `flat_runtime.c`, `native_plugin_host.c`, and `mod_sockets.c` with `FLAT_WASM_BUILD` and `FLAT_WITH_WEBSOCKET=0` PASS; `make -f Makefile.wasm -n fleditor-wasm` confirms the corrected source list and flags. Actual Emscripten link was not run because `emcc` is unavailable in this environment.


### WebSocket event pipeline sanitizer checkpoint (archive 378)

Repeated ASan/leak-detection validation passed for the socket event adapter, WebSocket registry, transport contract and runtime event bridge (3/3 each); the FlatL sockets native bridge passed once. UBSan passed three rounds for all five harnesses. `make -j2 all`, `make docs`, and `flvm[71-75]` passed. The user confirmed the archive-377 FLEditor WASM build works on Termux. Live WebSocket handshake/reader-thread behavior remains untested here because linked libcurl lacks `ws`/`wss`. Details and exact commands are recorded in `plans/67_WEBSOCKET_EVENT_SANITIZER_VALIDATION.md`.


### WebSocket live runtime registry round-trip — archive 380
Extended `flvm[74]` from a receive/close lifecycle check to a live bidirectional loopback test through `FlatRuntime`: the server sends text and binary frames (including zero and high-bit bytes), the runtime publishes both receive events, the client sends text and binary frames, and the server validates masking, opcodes and exact payloads before sending close. The test verifies the close event and the existing runtime/socket cleanup contract. `flvm[73]` continues to cover the event-client layer and late subscription behavior. A full FlatL source-level `task.spawnFor` integration and `wss://` certificate test remain pending.


## Archive 381 — browser WebSocket backend

Added `src/fleditor_wasm/flat_ws_event_client_browser.c`, a browser adapter implementing the existing `FlatWsEventClient` contract with JavaScript `WebSocket`. The WASM build now sets `FLAT_WITH_WEBSOCKET=1` and `FLAT_WASM_BROWSER_WEBSOCKET=1`, includes the browser adapter instead of native libcurl/pthread transport, and exports the C event callback. `wsSupported()` now detects browser `WebSocket`, `TextEncoder`, and `TextDecoder`. Browser messages use UTF-8 for text and raw `ArrayBuffer` bytes for binary; inbound frames are bounded by `maxFrameBytes`. Connect returns a socket ID immediately; `open`/`error` arrive asynchronously. Browser send requires the socket to be OPEN.

The WASM `flat_runtime_run_scheduled()` runner now uses Asyncify to yield while the root task remains non-terminal and resumes the cooperative scheduler after browser callbacks enqueue events. This is required because the previous one-shot runner cancelled waiting tasks and destroyed the runtime as soon as the scheduler became idle. The runtime still cancels remaining detached tasks when the root task terminates.

Documentation updated in `doc_src/natives/sockets.md`, `doc_src/natives/README.md`, and `doc_src/WEBSOCKET_TRANSPORT.md`.

Validation available in this environment: native `make -j2 all`; focused native FLVM regressions; documentation generation; browser adapter and runtime C syntax checks using Emscripten API stubs; and Makefile WASM dry-run. `emcc` is unavailable here, so no real Emscripten link or browser handshake has been claimed. User-side Termux/browser validation remains required.

### Archive 382 — headless browser WebSocket smoke test

Added `test/fleditor/wasm_websocket_smoke.mjs` and `make fleditor-wasm-websocket-smoke`. The test uses Node.js 22+'s browser-compatible global `WebSocket` and a dependency-free local RFC6455 echo server implemented with `net`. It checks that the generated FLEditor WASM module reports `sockets.wsSupported() == true`, that Node's event loop continues to run timers while the WebSocket handshake/messages are pending, and that text plus binary payloads (including `0x00`, `0xff`, `0x7f`) round-trip before a clean close.

Scope note: this is a browser-API + WASM capability + event-loop smoke, not yet a full FlatL `task.spawnFor()` callback integration test. The current one-shot WASM runner only guarantees that the runtime remains alive while the root task itself is non-terminal; FlatL has no event-await primitive for a root task to suspend directly on a subscription. A complete FlatL-level test needs a runtime-owned completion/wait mechanism (or an explicit host run-session API) so the root can remain alive until a socket handler signals completion. The test deliberately does not claim that coverage.

Validation in this environment: `node --check test/fleditor/wasm_websocket_smoke.mjs` PASS; `node -v` reports v22.16.0 and global `WebSocket` is available; Makefile dry-run selects browser WebSocket sources and invokes the new smoke. Emscripten is unavailable here, so the generated module and live smoke were not executed. Native regressions and docs are validated separately.


### Archive 383 — WASM event-driven runtime keepalive

Updated `flat_runtime_run_scheduled()` for `FLAT_WASM_BUILD`: after the root task reaches a terminal result, the one-shot runner continues driving the scheduler while event subscriptions, registered WebSocket connections, or non-terminal handler tasks remain. It yields through `emscripten_sleep()` between scheduler quanta so browser callbacks can publish events and handler tasks can run. The runtime is cleaned up only after those resources drain. This establishes the lifecycle needed for a true FlatL-level WebSocket E2E test. It also means event-driven programs must explicitly call `task.stopFor()` and `sockets.wsClose()` when finished; otherwise the run intentionally remains alive.

Validation: `make -j2 all` PASS; `make docs` PASS (53 sections); `bin/run_tests 'flvm[71-75]' -v -e` PASS (5/5). Emscripten is unavailable in this environment, so WASM compilation and browser E2E execution remain unverified. The separate E2E test is not yet claimed complete; this archive addresses its prerequisite runtime lifecycle.

### Archive 384 — WASM closed-socket subscription lifecycle

The WASM one-shot runner no longer treats every persistent socket subscription as indefinitely active after its source closes. `socket/close` marks all subscriptions for that socket as closed; queued notifications and dispatched handler tasks remain live work, and the runner prunes those subscriptions only after queues and active-handler accounting drain. This allows close handlers to finish without requiring application code to manually stop every subscription solely to release the one-shot runner. Native runtime subscription behavior is unchanged.

Validation: `make -j2 all` PASS; `bin/run_tests 'flvm[71-75]' -v -e` PASS (5/5). Emscripten is unavailable here, so the WASM branch is not compiled in this environment. This is a lifecycle prerequisite, not the completed FlatL-level E2E test.

### Archive 385 — FlatL-level WASM WebSocket E2E harness

- Added `test/fleditor/wasm_websocket_e2e.mjs`, separate from the JS-only WebSocket smoke. It loads the FLEditor WASM module and executes a real FlatL source program registering `task.spawnFor()` handlers for socket `open`, `receive`, and `close`.
- The local dependency-free Node RFC6455 server sends text and binary messages, validates the text and binary frames sent by FlatL, echoes both, then performs a peer-initiated close. Assertions cover the FlatL handler output, message opcodes/payloads, Node event-loop progress, successful root termination, and successful runtime teardown (the `flat_wasm_run_source` call must return).
- Added `make fleditor-wasm-websocket-e2e`; the existing `make fleditor-wasm-websocket-smoke` remains unchanged and independent.
- Fixed browser peer-close cleanup: the JS WebSocket handle is removed before publishing `socket/close`; the C event bridge then removes the runtime-owned socket registry entry. This is required because the WASM runner also waits for the runtime socket count to reach zero.
- Validation: `node --check test/fleditor/wasm_websocket_e2e.mjs` PASS; equivalent FlatL program compiles via `bin/flc` PASS; `make -j2 all` PASS; `bin/run_tests 'flvm[71-75]' -v -e` PASS (5/5); `make docs` PASS (53 sections).
- Environment limitation: Node.js 22.16.0 is available, but `emcc` is absent. Therefore the Emscripten build and live `make fleditor-wasm-websocket-e2e` have NOT been run here. The harness is implemented, but its runtime assertions remain to be verified on the user's Emscripten build.


### Archive 386 — WASM WebSocket callback BigInt ABI fix

- Fixed the first Termux E2E failure: the browser adapter previously declared `socket_id` as `double` in its EM_JS start/send/close bridges, then passed that JavaScript Number to the exported C event callback whose parameter is `uint64_t`. Under Emscripten WASM BigInt ABI this must be a JavaScript BigInt; the callback threw `TypeError: Cannot convert 1 to a BigInt` on `open`.
- Changed all three EM_JS socket-ID parameters to `uint64_t`, allowing Emscripten to preserve the identifier as BigInt across the JS/C boundary and avoiding precision loss from Number conversion.
- Replaced the empty JavaScript character literal in `WebSocket.close()` with an empty string, removing the `-Wempty-character-constant` warning.
- Validation: pending in this environment; the live E2E must be rerun on Termux with `make fleditor-wasm-websocket-e2e`.


### Archive 387 — E2E server close-handshake write guard

- The first Termux run after archive 386 passed the WASM `BigInt` callback boundary and reached the local Node test server, then failed with `ERR_STREAM_WRITE_AFTER_END`: the server had already sent a close frame and called `socket.end()`, then tried to write a second close response when the browser WebSocket replied.
- Added a guarded frame writer and idempotent close helper to `test/fleditor/wasm_websocket_e2e.mjs`. Late peer close responses are now accepted without writing after the TCP writable side has ended; echo writes are also blocked once closing begins.
- This fixes the E2E harness's close-handshake race; it does not change FlatRuntime or the WebSocket client backend.
- Validation in this environment: `node --check test/fleditor/wasm_websocket_e2e.mjs` PASS. Live E2E remains pending a Termux rerun.

### Archive 388 — native WebSocket listener foundation

Added a native TCP listening-socket primitive (`flat_ws_server_transport`) with IPv4/IPv6 binding, ephemeral-port discovery, timed accept, and explicit cleanup. `flvm[76]` verifies the loopback listener lifecycle. This is not yet a complete WebSocket server: HTTP Upgrade, RFC 6455 framing, runtime event integration, client registry, and FlatL listener operations remain pending. The implementation is native-only; browser WASM cannot bind listening TCP sockets.


### Archive 389 — native WebSocket HTTP Upgrade

Added `flat_ws_server_peer_accept_upgrade()` to the native server transport. It reads a bounded HTTP header block through `CRLFCRLF`, validates the GET/HTTP 1.1 request and required RFC 6455 headers (`Upgrade: websocket`, `Connection: ... Upgrade`, `Sec-WebSocket-Version: 13`, and a canonical Base64 key decoding to 16 bytes), computes the SHA-1 + Base64 `Sec-WebSocket-Accept` value, and sends `101 Switching Protocols`. Header reading is byte-oriented to avoid consuming the first WebSocket frame if it arrives in the same TCP packet. The peer remains caller-owned.

Added `flvm[77]`, which performs a loopback upgrade using the RFC 6455 sample client key and verifies the expected accept value. Updated `flvm[76]` link dependencies to include the shared SHA-1 implementation. Also corrected the peer socket type to preserve 64-bit Windows `SOCKET` values instead of narrowing them to `int`.

Validation: `make -j2 all` PASS; standalone handshake harness PASS. Full `flvm[76-77]` and `make docs` validation pending final run. This milestone implements the HTTP handshake only; frame parsing/writing, runtime integration, client registry and FlatL listener APIs remain pending.


### Archive 390 — native WebSocket RFC 6455 frame layer

Added `flat_ws_server_peer_send()` and `flat_ws_server_peer_receive()` in the native server transport. The writer emits unmasked server frames with short, 16-bit, or 64-bit payload lengths. The reader validates mandatory client masking, zero RSV bits, supported opcodes, canonical extended lengths, the 64-bit length high bit, and control-frame FIN/125-byte limits. It reassembles fragmented text/binary messages, permits interleaved control frames, automatically answers ping with pong, ignores pong, validates and echoes close, validates UTF-8 text/close reasons, and bounds allocations by the caller-provided maximum message size. Returned messages are released with `flat_ws_server_message_free()`.

Added `flvm[78]` coverage for fragmented text with an interleaved ping, pong response, 16-bit binary payload parsing, and unmasked server frame output. Timeouts are still per readiness wait rather than absolute operation deadlines. Runtime registry/event integration and FlatL listener APIs remain pending.


### Archive 391 — native WebSocket server registry lifecycle

Added `FlatWsServerRegistry`, a thread-safe transport-level owner for native WebSocket listeners and accepted peers. It allocates monotonic numeric IDs, tracks active operations, rejects operations after close begins, interrupts blocked socket I/O, waits for operations to leave, and then closes descriptors. Peer receive operations are serialized; explicit sends and automatic PONG/CLOSE responses share a per-peer send mutex. Added `flvm[79]`, which verifies that closing a listener interrupts a blocking accept and that duplicate close is rejected.

Validation: `make -j2 all` PASS; `bin/run_tests 'flvm[76-79]' -v -e` PASS (4/4); `make docs` PASS (53 sections). This is a transport-level registry only: it is not owned by FlatRuntime, has no background I/O reactor, does not publish event-source events, and does not expose FlatL server APIs. The host must prevent new API calls from starting concurrently with registry destruction.

### Archive 392 — portable I/O reactor and runtime event wakeup

Added `FlatIoReactor` (`include/flat_io_reactor.h`, `src/common/flat_io_reactor.c`) with opaque 64-bit registration tokens, READ/WRITE/ERROR/HANGUP readiness, add/modify/remove, and cross-thread wakeup. The initial portable backend is POSIX `poll()` / Windows `WSAPoll()`; POSIX uses a nonblocking pipe for wakeup and Windows uses a loopback UDP socket pair. Registrations are snapshotted before waiting; a concurrent remove may yield one already-snapshotted stale event, so consumers must validate tokens against their live registry. The reactor does not own registered descriptors and must be destroyed only after its wait thread has been joined.

The event broker audit found that `flat_runtime_event_publish()` queued events under the runtime lock but did not wake idle worker-mode schedulers. Successful publication now wakes the ready queue after unlocking. Persistent handler registration also wakes workers after subscription replay. This preserves the rule that networking/host producer threads only enqueue events; the scheduler alone executes FlatL handlers.

Added `flvm[80]` for reactor readiness, modify/remove, timeout and cross-thread wake, and `flvm[81]` for an external event producer waking an idle real runtime worker. Validation: `make -j2 all` PASS; `make docs` PASS; `flvm[58-73]` PASS (16/16); `flvm[76-81]` PASS (6/6); standalone reactor ASan/UBSan PASS. The runtime worker-wakeup ASan/UBSan harness build exceeded the command time limit, so only its normal build/run is confirmed. No WebSocket peer is registered with the reactor yet; server event payloads, FlatRuntime ownership, background I/O loop, backpressure and FlatL server APIs remain future work. Linux epoll, BSD/macOS kqueue and Windows IOCP are optimized backend options, not implemented in this archive.

### Archive 393 — FlatRuntime-owned WebSocket server resources

FlatRuntime now creates and owns one `FlatWsServerRegistry` and one `FlatIoReactor` when native WebSocket support is enabled. Runtime teardown destroys the registry first (closing any remaining listener/peer descriptors), then destroys the reactor. Added `include/flat_runtime_ws_server.h` with runtime-scoped C wrappers for listen, accept, HTTP Upgrade, send, receive, peer close and listener close. Listen/accept and peer I/O are rejected after runtime shutdown starts; close remains available during shutdown. Added `flvm[82]` to verify explicit listener close, repeated ephemeral binds, and implicit cleanup of a still-open listener during runtime destruction.

Important boundary: these wrappers are synchronous and currently delegate to the registry. Although the reactor is now runtime-owned, listener/peer descriptors are not yet registered with it and there is no background I/O thread. No WebSocket events are yet published by the server, and no FlatL `sockets.wsListen()` API exists. The next milestone is a single runtime-owned reactor service, beginning with listener readiness and nonblocking accept, followed by incremental handshake/frame processing and bounded outgoing queues.

Validation: `make -j2 all` PASS; `make docs` PASS; `test-runtime-websocket-ownership` PASS. Full targeted `flvm[76-82]` validation is recorded after the final run.

### Archive 394 — single-thread I/O service foundation

Added `FlatIoService` (`include/flat_io_service.h`, `src/common/flat_io_service.c`) above the portable `FlatIoReactor`. The service owns one reactor and can start one owner thread. That thread waits for readiness notifications and invokes a caller-supplied callback outside service locks. Registration add/modify/remove, explicit wake, idempotent stop and join are provided. Registration is rejected after stop begins. The service does not own registered descriptors; callers must serialize destroy against all external API calls. Callbacks run on the I/O thread and must not execute VM code or stop/destroy their own service.

Added `flvm[83]` to verify readiness dispatch on the owner thread, token delivery, descriptor removal, stop wakeup/join, and repeated stop. The POSIX focused test uses a socketpair and drains readiness in its callback. The Windows build uses the same service implementation, while this focused socketpair test is POSIX-specific.

Important integration boundary: this archive adds the reusable I/O service but does not yet replace `FlatRuntime`'s direct `FlatIoReactor` field. WebSocket listeners are not yet registered with the service, and it does not yet accept clients or publish WebSocket events. Those are the next integration tasks. No `sockets.wsListen()` API is exposed yet.


## WebSocket server build correction — archive 395 (2026-11-28)

- Split native WebSocket server capability from general WebSocket client support using `FLAT_WITH_WS_SERVER`.
- Browser WASM builds retain the JavaScript-backed WebSocket client while excluding native server registry/reactor ownership and references.
- Runtime server API symbols remain available as unsupported stubs when the native server capability is disabled.
- Updated the isolated `flvm[15]` lifecycle harness to disable native server support because it intentionally links only the runtime lifecycle dependencies.
- Preserved executable permissions for shell-based test helpers in the archive.
- Focused validation: native build and docs; `flc[11,12,14,16,17,19]`; `flvm[15,76-84]`; WASM feature-gate object check.


## Archive 396 — Runtime I/O service integration and nonblocking accept

Replaced the unused direct `FlatIoReactor` field in `FlatRuntime` with an owned
`FlatIoService`. The service creates its reactor internally and starts one
owner thread lazily when the first native WebSocket listener is registered.
Runtime teardown stops/joins the service before destroying the WebSocket
registry.

Listener sockets are now nonblocking and registered for READ readiness with
the monotonic listener ID as the opaque event token. The I/O callback accepts
up to 32 connections per invocation, creates registry-owned peers, and queues
their `(listener_id, peer_id)` identities. It never executes VM code. The queue
is bounded to 1024 peers; connections accepted while full are closed.

Added `flat_runtime_ws_server_next_peer()` as a nonblocking dequeue API.
`flat_runtime_ws_server_accept()` is preserved as a queue-backed waiting
wrapper, so native accept is performed only by the I/O service. Closing a
listener removes its readiness registration before closing the registry entry.
`flvm[85]` exercises real loopback TCP connections, queue delivery, duplicate
suppression, the compatibility accept wrapper, and peer/listener close.

Validation: `make -j2 all` PASS; `make docs` PASS; `flvm[76-85]` PASS (10/10).
The full default suite was not run for this increment. The previous archive 395
was validated by the user with `make rebuild` and `make test` (1203/1203).

Boundary: accepted peer HTTP Upgrade and frame operations remain synchronous.
Per-peer readiness registration, incremental HTTP/frame parsing, outgoing
queues/backpressure, event broker publication and FlatL `sockets.wsListen()`
remain future work.


## Archive 397 — Android FORTIFY double-destroy fix

The user's Termux run exposed `FORTIFY: pthread_mutex_destroy called on a destroyed mutex` in `flvm#85`. The cause was a per-peer mutex lifetime mismatch: `flat_ws_server_registry_close_peer()` destroyed a peer's send/receive mutexes, but the closed `WsPeerRec` remained linked in the registry and `flat_ws_server_registry_destroy()` destroyed those same mutexes again. Linux testing did not expose this reliably; Android bionic FORTIFY did.

Fixed ownership by keeping the peer mutexes alive after explicit peer close. `close_peer()` still waits for active operations, closes the native descriptor, and sets its value to -1. `registry_destroy()` is now the sole finalizer for each retained peer record's mutexes. The existing `flvm[85]` exercises two explicit peer closes followed by runtime destruction with a third peer still open.

Validation in this environment: `make -j2 all` PASS; `flvm[85]` PASS; `flvm[76-85]` PASS (10/10). User should rerun `make test` on Termux to confirm the Android FORTIFY failure is resolved across the full suite.


### Archive 399 — incremental nonblocking HTTP Upgrade transport

Added `FlatWsServerUpgrade`, an opaque transport-level state object. Begin
switches a peer to nonblocking mode; each step drains available request bytes,
validates the bounded RFC 6455 HTTP/1.1 Upgrade headers, and advances partial
writes of the 101 response without waiting. The parser reads exactly through
`CRLFCRLF`, preserving any pipelined first-frame bytes. Destroy restores the
peer's original blocking mode and leaves descriptor ownership with the caller.
The existing synchronous upgrade API remains unchanged. Added `flvm[86]` for
empty-step nonblocking behavior, split request delivery, accept-key validation,
blocking-mode restoration, and preservation of pipelined bytes.

Validation: `make -j2 all` PASS; `bin/run_tests 'flvm[77-86]' -v -e` PASS
(10/10). Runtime/registry integration is intentionally not part of this
increment: the next step is to register peer descriptors with `FlatIoService`
and drive the upgrade state from READ/WRITE events. See
`plans/75_RUNTIME_WS_INCREMENTAL_UPGRADE.md`.


### Archive 400 — runtime-driven incremental WebSocket HTTP Upgrade

Integrated the transport-level `FlatWsServerUpgrade` state machine into
`FlatWsServerRegistry` and `FlatIoService`. Accepted TCP peers now enter a
per-peer READ registration; once the bounded HTTP header has been parsed, the
registration changes to WRITE while the 101 response is sent, including partial
writes. Peer registration tokens use bit 63 to distinguish them from listener
IDs, while registry IDs are constrained to the lower 63-bit range.

The runtime publishes peer IDs only after the full 101 response is written, so
`next_peer()` and the queue-backed `accept()` return protocol-ready peers. The
explicit `flat_runtime_ws_server_upgrade()` wrapper remains compatible and
succeeds for already-upgraded peers. Invalid/disconnected handshakes are
removed and closed. Peer close is serialized with readiness updates to prevent
stale callbacks from re-registering a closed descriptor; runtime teardown joins
the I/O service before destroying pending upgrade states.

Added `flvm[87]`: a partial first handshake remains unpublished while a second
peer completes independently, both receive the expected 101 response, and a
third peer left mid-handshake is cleaned up during runtime destruction.

Validation in this environment: `make -j2 all` PASS; `flvm[85-87]` PASS
(3/3). Full `make test` and Termux validation are pending. Frame receive/send
remain synchronous; deadlines, incremental frame state, outgoing queues,
event publication, and FlatL server APIs remain future work.


### Archive 401 — incremental WebSocket frame decoder

Added the opaque `FlatWsServerFrameReader` transport primitive. Its feed API
consumes arbitrary partial input and reports the exact number of bytes consumed
while emitting at most one complete event. It validates client masking, RSV and
opcode constraints, canonical extended lengths, control frame rules, message
size limits, CLOSE status/reason payloads, and completed TEXT UTF-8. Fragmented
messages are reassembled and PING/PONG/CLOSE can be emitted between fragments.
The reader is socket-independent and does not perform writes; control responses
will be handled by the future runtime-owned outgoing queue.

Added `flvm#88` for byte-at-a-time parsing, fragmented text with interleaved
PING, 16-bit binary payloads, exact consumed boundaries, and malformed input.
The existing synchronous peer receive/send APIs are unchanged.

Validation in this environment: pending build and focused test execution.
Boundary: the decoder is not yet attached to registry peers or the runtime I/O
reactor; receive events are not queued or published to FlatL tasks. See
`plans/76_RUNTIME_WS_INCREMENTAL_FRAMES.md`.

### Archive 402 — runtime-driven WebSocket frame input

Integrated `FlatWsServerFrameReader` into registry-owned peer records. After
HTTP Upgrade, each peer is switched to nonblocking mode and remains registered
for READ readiness. The runtime I/O callback reads bounded chunks, retains
unconsumed suffix bytes, and feeds the parser until the socket would block,
including draining any already-buffered suffix bytes. Completed TEXT/BINARY messages and PING/PONG/CLOSE
control frames are transferred into a runtime-owned queue capped at 1024 entries and 16 MiB of queued payload; queue overflow closes the peer. The callback remains native-only and
does not execute VM code or create `FlatValue` objects.

Added `flat_runtime_ws_server_next_event()` for nonblocking host polling. Event
payload ownership transfers to the caller and is released with
`flat_ws_server_frame_event_free()`. The compatibility
`flat_runtime_ws_server_receive()` now consumes the same queue, returns data
messages in `FlatWsServerMessage`, answers PING, ignores PONG and echoes CLOSE.
The synchronous send path was made tolerant of nonblocking descriptors by
waiting for writable readiness on would-block.

Added `flvm#89`, covering runtime handshake and byte-at-a-time TEXT input,
PING control-event delivery, compatibility receive, and automatic PONG output.
Focused validation: `make -j2 all` PASS; `bin/run_tests flvm[85-89] -v -e`
PASS (5/5). Full-suite validation is left for the user's next Termux run.

Boundary: explicit sends remain synchronous; no bounded outbound queue,
partial-write state machine, WRITE readiness/backpressure, runtime socket-event
broker publication, or FlatL `sockets.wsListen()` / `sockets.wsStop()` API yet.

### Archive 403 — WebSocket/runtime FLVM harnesses use the shared object cache
The five runtime-heavy harnesses `flvm[81]`, `flvm[82]`, `flvm[85]`, `flvm[87]`
and `flvm[89]` were compiling the full `FB_SRC + VM_SRC + PORT_SRC` source
list directly for every case. This bypassed the existing configuration-keyed
`FLVM_TEST_COMMON_OBJ` cache and caused repeated full native runtime builds in
`make test`. Their Makefile targets now depend on and link the shared cached
objects; only each case's own C harness is compiled per invocation. Test logic,
assertions, timeouts and runtime code are unchanged. The Makefile checksum
changes the cache key once, so the first post-update run is a cold cache; later
cases reuse the object files and `.d` header dependencies. User validation on
Termux: 1208/1208 passed in 3:52.253 on the first run and 2:52.667 on the warm
run, confirming the intended cache reuse. See `plans/54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md`.


### Archive 404 — bounded nonblocking WebSocket outbound queue

Added a per-peer FIFO of encoded, unmasked server frames to the native WebSocket
registry. Each queue is bounded to 4 MiB and 256 frames. Oversized frames are
rejected before payload copying; queue-full/oversized results use return code
`1` to signal backpressure. TEXT UTF-8 and control-frame payloads are validated
when encoding.

Added a nonblocking raw socket send primitive and a registry flush operation.
The runtime I/O callback now handles WRITE readiness, advances at most 64 KiB
per callback, retains partial offsets, and modifies interest back to READ-only
when the queue drains. Queue buffers are freed when peers close.

Added `flat_runtime_ws_server_send_queued()`: return `0` means the payload was
copied into the queue, `1` means bounded backpressure, and `-1` means invalid,
closed, or I/O error. The synchronous `flat_runtime_ws_server_send()` API is
unchanged for compatibility. Automatic PONG/CLOSE responses still use the
legacy synchronous path and are intentionally not migrated in this increment.

Added `flvm#90`, which verifies oversized-frame backpressure and sends a
3 MiB BINARY frame to a client that delays reads and constrains its receive
window, exercising repeated partial-write readiness. Validation: `make -j2 all`
PASS; `flvm[85-90]` PASS (6/6); `make docs` PASS. Full-suite validation is
left for the user's Termux run.

Boundary: automatic control responses, close-after-flush, global runtime memory
accounting, socket event-broker publication, and FlatL server natives remain
pending. See `plans/77_RUNTIME_WS_OUTBOUND_QUEUE.md` and
`doc_src/WEBSOCKET_SERVER.md`.


### Archive 405 — runtime WebSocket control replies and close-after-flush

- Incoming PING is answered by queueing a matching PONG on the existing
  per-peer outbound FIFO; no synchronous socket write occurs in the I/O
  callback.
- Incoming CLOSE is echoed through the same queue and marks the peer
  close-after-flush. The registry rejects subsequent sends, preserves FIFO
  ordering, and reports completion only after all queued frames drain. The
  runtime then removes the descriptor from `FlatIoService` before closing it.
- PING/PONG/CLOSE events remain visible to `next_event()`. The compatibility
  `receive()` wrapper no longer emits duplicate PONG/CLOSE frames; it consumes
  PING and returns 2 for CLOSE.
- Added `flvm#91` covering immediate PONG, CLOSE echo, CLOSE event publication,
  and EOF after the response flushes. Updated `flvm#89` to assert that the
  runtime sends PONG before the host polls the event queue.
- Validation in this environment: `make -j2 all` PASS; `flvm[89-91]` PASS
  (3/3); dedicated `flvm#91` harness PASS. Full-suite validation remains for
  the user's Termux run.

Boundary: per-peer outbound queues remain bounded to 4 MiB / 256 frames, but
there is no aggregate runtime-wide outbound memory budget yet. FlatL server
natives and lifecycle/data publication through the socket event broker remain
pending. See `plans/77_RUNTIME_WS_OUTBOUND_QUEUE.md` and
`doc_src/WEBSOCKET_SERVER.md`.

### Archive 406 — runtime-wide WebSocket outbound memory budget

Added aggregate outbound accounting to `FlatWsServerRegistry`, which is owned
by one `FlatRuntime`. In addition to the existing per-peer 4 MiB / 256 frame
limits, the registry now caps all encoded outbound allocations at 16 MiB and
1024 frame reservations. Reservations are acquired under the registry mutex
before frame encoding/allocation, covering concurrent enqueue attempts. They
are rolled back on enqueue failure, released when a frame is fully flushed,
and released for all remaining buffers when a peer closes. Partially sent
frames retain their full memory charge while their encoded allocation remains
alive. Hitting either aggregate cap returns the existing backpressure code `1`.

Added `flvm#92`: five independently upgraded peers are created, four queues
are filled to their per-peer 4 MiB limits while clients do not read, the fifth
peer receives aggregate backpressure, and closing one queued peer releases
capacity for the fifth. The new Makefile target uses `FLVM_TEST_COMMON_OBJ`,
retaining the shared native harness object cache from archive 403.

Validation in this environment: `make -j2 all` PASS; `flvm[85-92]` PASS
(8/8); `make docs` PASS (54 sections). Full-suite validation is left for the
user's Termux run.

Boundary: aggregate queue memory is now bounded per runtime. Socket event
broker publication and FlatL `sockets.wsListen()` / `sockets.wsStop()` natives
remain pending. See `plans/77_RUNTIME_WS_OUTBOUND_QUEUE.md` and
`doc_src/WEBSOCKET_SERVER.md`.


### Archive 407 — native WebSocket server event-broker integration

Added a scheduler-side bridge from the runtime-owned native WebSocket server
queues into the shared socket event broker. The I/O callback still performs no
FlatValue construction or broker publication; it queues native-only records
and wakes the ready queue. The scheduler converts these records into the same
public event payload shapes used by the WebSocket client adapter: NULL for
`open`/`close`, `{opcode, data}` for TEXT/BINARY `receive`, and STRING for
post-upgrade `error`. Events are published in FIFO order.

The bridge queue is bounded to 2048 records and 16 MiB of payload. A WAIT
subscriber overflow retains the head event for retry, and consuming a queued
subscription event wakes the scheduler. Terminal CLOSE events have a reserved
record allowance sized to the bounded pending-peer population.

Added a shared runtime socket event ID allocator for client and server
adapters, preventing source ID collisions. The new
`flat_runtime_ws_server_next_peer_ex()` returns the native peer ID and its
`task.spawnFor(..., 'socket', ...)` source ID atomically; the compatibility
`flat_runtime_ws_server_peer_source_id()` provides a mapping lookup while the
lifecycle record is retained. Added `flvm#93` covering late OPEN
replay, receive payload shape, distinct source IDs, protocol ERROR and CLOSE.

Validation in this environment: `make -j2 all` PASS; `flvm[85-93]` PASS
(9/9); dedicated `flvm#93` PASS. Full-suite validation remains for the
user's Termux run. The Makefile target uses `FLVM_TEST_COMMON_OBJ`, preserving
the shared C harness object cache from archive 403.

Boundary: server peer lifecycle/data events now reach the common broker. The
FlatL `sockets.wsListen()` / `sockets.wsStop()` natives and public listener/peer
handle design remain pending. See `plans/76_RUNTIME_WS_INCREMENTAL_FRAMES.md`
and `doc_src/WEBSOCKET_SERVER.md`.


### Archive 408 — FlatL WebSocket listener natives
- [x] Add `sockets.wsListen(host, port, backlog?)` and `sockets.wsStop(listenerId)`
  through the runtime-owned native task bridge.
- [x] Extend `flvm#75` to run a real loopback listener start/stop task.
- [ ] Expose accepted peer handles and event source IDs to FlatL tasks.
- [ ] Add language-level peer send/close and server end-to-end examples.


## Archive 409 — FlatL WebSocket listener connection events

- Added `sockets.wsSource(listenerId)` to return a stable numeric listener event
  source without changing the existing numeric return value of `wsListen()`.
- Completed HTTP Upgrade now publishes `socket/connection` with an OBJECT
  payload `{listenerId, peerId, sourceId}`. The peer source ID can be passed to
  `task.spawnFor()` for peer `open`, `receive`, `close`, and `error` events.
- Listener and peer sources share the runtime-wide socket source allocator.
- Connection events published before subscription are retained in the bounded
  pre-subscription replay queue (256 per source / 4096 total).
- Added `flvm#94`, a real loopback HTTP Upgrade driven by a FlatL
  `task.spawnFor()` connection handler.
- Focused validation: `make -j2 all` PASS; `flvm#94` PASS. Full suite remains
  for the user's Termux run. The test target uses `FLVM_TEST_COMMON_OBJ` to
  retain the shared native harness cache.
- Next: expose queued peer send and peer close as FlatL natives, then add a
  complete multi-client echo example.


### Archive 410 — Native sockets documentation audit

Reworked `doc_src/natives/sockets.md` as the reference for the complete current
FlatL `sockets` module. The API inventory is checked against the native module
implementation and native registry: `wsSupported`, `wsConnect`, `wsSend`,
`wsSendBinary`, `wsClose`, `wsListen`, `wsStop`, and `wsSource`. Each function
now has its own signature/behavior section and usage example.

The page separates client socket IDs, server listener IDs, and event source IDs;
documents client and server event payloads, `task.spawnFor()` registration,
pre-subscription replay, native/browser differences, build requirements, and
current limitations. It explicitly states that server peer send/close functions
are not yet exposed as FlatL natives and that `wsSupported()` checks client
transport support rather than server-listener availability. The native module
index and task socket-event cross-reference were updated.

Boundary: documentation-only archive; no native implementation or runtime
behavior changed. The next server API milestone remains peer send/close natives
backed by the existing nonblocking outbound queue, followed by a multi-client
FlatL echo example.


### Archive 411 — FlatL WebSocket server peer send/close natives

Added three FlatL native operations backed by the runtime-owned nonblocking
outbound queue: `sockets.wsServerSend(peerId, message)` for TEXT,
`sockets.wsServerSendBinary(peerId, bytes)` for BINARY, and
`sockets.wsServerClose(peerId)` for graceful CLOSE-after-flush. The task-native
bridge exposes server-peer operations separately from client socket operations,
so client socket IDs cannot accidentally be used as server peer IDs.

Both send functions copy the binary-safe STRING payload into the bounded queue
and return `true` when accepted or `false` on ordinary backpressure. Invalid or
closed peer handles remain native errors. TEXT sends validate UTF-8.
`wsServerClose()` queues an empty CLOSE frame after previously queued output;
it marks the peer as closing immediately and the reactor closes the descriptor
after the queue drains. It also returns `false` if the bounded queue cannot
accept CLOSE.

Added `flvm#95`, which runs a FlatL connection handler against a real loopback
WebSocket client, queues a TEXT frame, a BINARY frame and CLOSE, and verifies
the three unmasked server frames arrive in FIFO order. The test target links
`FLVM_TEST_COMMON_OBJ`, preserving the shared C harness object cache. Added
`examples/websocket_server_echo.fl` and updated `doc_src/natives/sockets.md`
to document all eleven registered socket functions, handle separation,
nonblocking send behavior, queue limits, backpressure and graceful close.

Validation in this environment: `make -j2 all` PASS; FlatL example compile PASS;
`flvm[75,85-95]` PASS (12/12); `make docs` PASS (54 sections). The full
1,257-test suite remains for the user's Termux run.

### Archive 412 — Multi-client FlatL WebSocket sessions

Added `examples/websocket_server_multi_client.fl`. The listener's single
`connection` subscription installs `open`, `receive`, `close`, and `error`
subscriptions for each accepted peer. Each peer ID is bound as an additional
handler argument, and TEXT echo replies are queued only to that peer. The
existing `websocket_server_echo.fl` is now explicitly a single-peer TEXT echo
sample; documentation no longer describes it as a TEXT/BINARY echo.

Added `flvm#96`, which opens three simultaneous loopback WebSocket clients,
performs three independent HTTP Upgrade handshakes, sends a distinct TEXT frame
from each client, verifies that each receives only its own echo, then performs
client CLOSE handshakes and verifies the server's CLOSE replies. The test also
checks that all three peer receive callbacks successfully queue their responses.

The sockets reference now documents the per-listener/per-peer event-source
pattern, bound peer IDs, and the multi-client example. No new native API was
added. Peer/listener state introspection remains a follow-up design task because
its semantics need to distinguish active, stopping/closing, and recently closed
handles without exposing stale registry state.

Archive 412 validation: `make -j2 all` PASS; both WebSocket server examples
compile with `bin/flc`; `make docs` PASS (54 sections); `flvm[75,85-96]`
PASS (13/13); `flvm[68-96]` PASS (29/29); and `flvm[96]` PASS in five
consecutive runs. A full `bin/run_tests -e` run selected 1,215 tests but exceeded
the available five-minute execution window while progressing through the suite;
it was interrupted by the execution limit, not by a reported test failure. The
full-suite result is therefore not claimed as PASS.


### Archive 413 — WebSocket listener and peer state queries

Added `sockets.wsListenerState(listenerId)` and `sockets.wsPeerState(peerId)`.
The listener states are `listening`, `closing`, `closed`, and `unknown`; peer
states are `handshaking`, `open`, `closing`, `closed`, `failed`, and `unknown`.
The registry retains closed listener/peer records for the lifetime of the
runtime, which lets callers distinguish a recently closed handle from an
unknown ID. Queries return snapshots and do not hold resource ownership after
return. The task-native bridge exposes separate callbacks for peer and listener
state. Native/browser client socket handles remain separate from server peer
and listener handles.

Added `flvm#97`, a real loopback test that checks FlatL-visible `listening`,
`unknown`, and `open` states, then checks `closed` peer and listener states
from FlatL after the CLOSE event and listener stop. Added
`examples/websocket_server_state.fl` as a runnable state-inspection pattern.

Validation in this environment: `make -j2 all` PASS; both WebSocket server
examples compile; `make docs` PASS (54 sections); `flvm[75,85-97]` PASS
(14/14); and a clean extraction rebuild plus `flvm#97` PASS. A full
`bin/run_tests -e` run selected 1,216 tests but hit the 300-second execution
limit while progressing through `flvm#62`; no failure was reported before the
timeout, so the full-suite result is not claimed as PASS.


## Archive 414 — WebSocket listener peer enumeration
- `sockets.wsListenerPeers(listenerId)` returns a FlatL LIST of live peer IDs for a known listener.
- Snapshot is synchronized and non-reserving; peers may change state immediately afterward.
- Registry snapshot retries if peers arrive between sizing and collection; fully closed and registry-shutting-down records are excluded. A peer with queued graceful CLOSE may remain listed until its descriptor is closed.
- Added `flvm#98` to validate FlatL native list construction and enumeration on a real WebSocket connection.
- Validation: `make -j2 all` PASS; `make docs` PASS (54 sections); `bin/run_tests 'flvm[75,85-98]' -v -e` PASS (15/15). The full default suite selected 1217 tests but exceeded the 300-second execution limit in this environment after 320 tests, with no reported failure before timeout.


## Current checkpoint — archive 415 (2026-11-29)

- Updated `src/run_tests/main.c` so successful progress dots alternate green/cyan by selected suite, starting green; alternation works with and without `--each`.
- Failure markers remain red and skip markers remain yellow. ANSI color is enabled only for terminal stdout and is disabled by `NO_COLOR` or `TERM=dumb`.
- Updated `doc_src/TOOLCHAIN.md` with the behavior.
- Validation: `make -j2 run_tests` PASS; `bin/run_tests 'json[1]' 'path[1]' -e` PASS (2/2); TTY output confirmed green then cyan; `NO_COLOR=1` TTY output contained no ANSI escape sequences.
- Full suite not run for this presentation-only change.


## Archive 416 — Listener-wide graceful WebSocket shutdown

Added `sockets.wsServerCloseAll(listenerId)`. It first stops the listener,
creating a shutdown boundary that prevents new accepts, then snapshots the
listener's remaining peers. For each upgraded peer it queues CLOSE through the
existing bounded outbound path. The native returns `true` when all applicable
peers accepted CLOSE and `false` when one or more peers encountered backpressure.
Already-closing/closed peers are treated as complete, so callers can retry after
queues drain without duplicating CLOSE. Peers still handshaking or with failed
Upgrade are closed at the transport layer because WebSocket control frames are
not available before a successful Upgrade. The listener state becomes `closed`
immediately; peer descriptor cleanup remains asynchronous.

Added `flvm#99`, which connects three real loopback clients, invokes the new
FlatL API from peer-open handlers, verifies each client receives a server CLOSE,
checks all three peer close events, and confirms the listener is closed. Added
`examples/websocket_server_shutdown.fl` and updated the native sockets and
WebSocket server references, README, and roadmap.

Validation in this environment: `make -j2 all` PASS; `flvm#99` PASS; further
focused regression and full-suite validation remain pending.


## Archive 417 — first-success marker per test suite

- Updated `src/run_tests/main.c`: the first successful test in each selected suite prints `;` instead of `.`, while later successful tests in that suite continue to print `.`.
- The marker resets at every suite boundary and only a successful test consumes it; skipped and failed tests do not.
- The marker uses the same suite color as the remaining success markers (green/cyan alternation), and applies to compact and `--each` output.
- Updated `doc_src/TOOLCHAIN.md` to document `;`, `.`, `F`, and `s` progress markers.
- Validation: `make -j2 all` PASS; `bin/run_tests json path -e` PASS (59/59); compact `bin/run_tests json path` PASS (59/59); marker and suite-color ANSI behavior checked through a pseudo-terminal; `NO_COLOR` behavior remains supported. Full suite not run for this presentation-only change.


## Archive 418 — WebSocket listener shutdown concurrency stress

Added `flvm#100`, a loopback integration stress case with twelve simultaneous
WebSocket peers. One client disconnects its TCP transport immediately before
shutdown processing; the other eleven must receive a server CLOSE. Every
peer-open callback invokes `wsServerCloseAll()`, exercising repeated calls
after the listener has already crossed the shutdown boundary. The harness
checks all twelve peer-close events, successful idempotent results, final
listener state, and runtime/task cleanup.

Validation: `make -j2 all` PASS; `flvm#100` PASS in five consecutive runs;
`flvm[75,85-100]` PASS (17/17). The test intentionally does not claim to
force outbound queue backpressure; deterministic backpressure coverage remains
a separate follow-up.


## Archive 419 — scheduler-managed task.sleep and WebSocket request/ACK examples

Added `task.sleep(milliseconds)` to the built-in `task` module. The native accepts an integer duration from 0 through 604800000 ms (seven days), rejects invalid/fractional/negative/out-of-range values, and rejects suspension while the current task owns a Channel transaction. The runtime stores a monotonic wake deadline in the existing task record, transitions the task to WAITING, and wakes it through the scheduler when due. `task.sleep(0)` is a one-pass cooperative yield. The VM advances past the native instruction before yielding, so the sleep native is not replayed. Cooperative and worker-pool schedulers use the same timer state; idle scheduler paths use bounded sleeps rather than spinning or allocating one thread per task.

Added `flvm#101`: verifies parent/child interleaving across different timer deadlines, zero-duration yield, elapsed time, negative-duration panic, and timer wakeup under a two-worker runtime. Added `examples/task_channel/task_sleep.fl`. Added `examples/websocket_server_request_ack.fl` and `examples/websocket_client_request_ack.fl`. The server uses per-peer serial event handling and remembers the last processed message ID so a retry is ACKed again without repeating the application operation. The client waits for the matching `ACK|messageId`, times out, and retries a bounded number of times. The server re-ACKs duplicate IDs without repeating the application operation; both examples stop their relevant event subscriptions on close and destroy the session Channel only after its handler references drain. The examples distinguish queue acceptance from application-level ACK. Added `flvm#102`, which uses a real loopback WebSocket client to send the same request twice, verifies two matching ACK frames, exactly one processing pass, and close-time Channel cleanup.

Validation: `make -j2 all` PASS; the timer, server, client, and FLEditor client examples compile with `bin/flc`; `make docs` PASS (54 sections); `flvm[22-30,37-43,56,75,85-102]` PASS (36/36); `flvm#101` PASS in three consecutive runs and `flvm#102` PASS in three consecutive runs. `flvm#101` covers negative duration and rejection while holding a Channel transaction, as well as cooperative and worker-pool wakeup. `flvm#102` is a real loopback WebSocket integration: two duplicate requests produce two ACK frames, one processing pass, and successful per-peer Channel cleanup. The FLEditor example manifest and Node WASM smoke test include `task_sleep.fl`; `flvm#56` runs it through the one-shot scheduled runtime. The browser request/ACK client is included in the FLEditor example manifest. The `bin/gen_doc_site` Makefile build and docs targets now reapply its executable bit, so `make docs` works after clean extraction/build even when the archive extractor drops Unix mode bits. Emscripten was not installed in this build environment, so a fresh WASM rebuild/Node smoke run was not performed. Full suite not run in this increment.


## Archive 420 — deterministic WebSocket close-all backpressure recovery

Added `flvm#103`, an integration test for partial listener-wide shutdown under
real bounded outbound-queue backpressure. The test uses a `FLAT_RUNTIME_TESTING`
only seam to pause WRITE readiness for one peer, fills that peer's 256-frame
queue, and leaves a second peer writable. The first `flat_runtime_ws_server_close_all()`
call must queue CLOSE for the writable peer, return `1` for partial backpressure,
and leave the blocked peer open. The harness verifies the first peer receives
exactly one CLOSE, resumes WRITE readiness for the blocked peer, drains every
previously accepted TEXT frame, retries close-all until it returns `0`, and
verifies the blocked peer receives exactly one CLOSE. It also checks repeated
close-all idempotence, no extra frames, final closed peer states, and runtime
cleanup. The test-only pause/resume hooks are compiled only in testing runtime
objects and are not part of the production API or ABI.

Updated `doc_src/natives/sockets.md` with a retry loop using
`task.sleep(25)` so applications yield while outbound queues drain instead of
busy-waiting. Updated the roadmap and implementation status.

Validation: `make -j2 all` PASS; `make docs` PASS (54 sections);
`flvm[75,85-103]` PASS (20/20); `flvm[1-59]` PASS (59/59);
`flvm[60-84]` PASS (25/25); `flvm#103` PASS in five consecutive runs;
`flc[11,12,14,16,17,19]` PASS (6/6). The `flvm#84` WASM feature-gate
stub was extended with `emscripten_get_now()` after the new monotonic timer
clock exposed that missing test stub. A full `make test` run selected 1222
cases but exceeded this environment's 300-second execution limit after 348
cases; the first attempt also exposed lost executable bits on shell scripts in
the extracted working copy. All repository shell scripts were restored as
executable and the six affected boundary tests were rerun successfully. The
full suite is not claimed as completed in this environment.

## Archive 421 — runtime-wide WebSocket backpressure during multi-peer shutdown

Added `flvm#104`, a six-peer loopback integration test for the runtime-wide
outbound queue budget. The harness pauses WRITE readiness for all six peers,
then fills four peer queues with four 1 MiB encoded frames each, occupying the
exact 16 MiB aggregate budget. An additional send and the first
`wsServerCloseAll()` attempt both report backpressure.

Closing two full peers releases their queued allocations immediately. A retry
then queues CLOSE for the two previously empty peers while correctly reporting
partial backpressure for the two still-full peers. After those remaining full
peers are closed, another retry succeeds without disturbing the already-closing
peers. The clients verify exactly two CLOSE frames, four EOFs, no duplicate
frames, final closed states, and runtime/task cleanup.

The `FLAT_RUNTIME_TESTING` WRITE pause seam now tracks multiple peer IDs rather
than one. It remains absent from production builds and public APIs. No
production WebSocket queue limits or runtime behavior were changed.

Validation: `make -j2 all` PASS; `make docs` PASS (54 sections);
`flvm[75,85-104]` PASS (21/21); `flvm[1-59]` PASS (59/59);
`flvm[60-83]` PASS (24/24) and `flvm[84]` PASS (1/1);
`flvm[90-100,102-104]` PASS (14/14); `flvm#104` PASS in five consecutive
runs. The first `flvm[60-84]` invocation hit a lost executable bit on the
extracted `flvm#84` shell script after tests 60–83 had passed; repository shell
scripts were restored as executable and `flvm#84` was rerun successfully.
Full default suite not run for this increment.


## Current checkpoint — archive 422 (2026-11-29)

- Added `flvm#105` for WebSocket runtime destruction lifecycle. Repeated cycles leave outbound frames queued, invoke partial listener-wide shutdown in selected cycles, and call `flat_runtime_destroy()` without individually closing the listener or peers. The test verifies both client transports reach EOF and that pending queue/descriptor cleanup completes.
- Added a deterministic `FLAT_RUNTIME_TESTING`-only I/O callback pause seam. The test pauses a peer callback after it has entered, starts runtime destruction on another thread, verifies destroy remains blocked, then releases the callback and confirms destruction completes. This validates that `flat_io_service_destroy()` joins an in-flight callback before `flat_ws_server_registry_destroy()` frees callback-visible state.
- Production code and public WebSocket APIs are unchanged; the existing teardown order was retained. Runtime destruction performs forceful transport cleanup and frees queued output; it does not promise to flush pending application frames or deliver graceful WebSocket CLOSE frames. Use `wsServerCloseAll()` and retry through backpressure before runtime destruction when graceful delivery is required.
- Validation: `make -j2 all` PASS; `flvm[105]` PASS and the native harness passed five additional consecutive executions; `flvm[74,83,92-105]` PASS (16/16). `make docs` PASS (54 sections), including a fresh extraction/rebuild/docs/test cycle from the generated archive; full default suite not run for this checkpoint.


## Current checkpoint — archive 423 (2026-11-29)

- Added `flvm#106` for deterministic WebSocket outbound allocation-failure recovery.
- The registry now has internal one-shot fault injection at the encoded-frame and queue-node allocation boundaries. Both occur after the aggregate outbound reservation is taken; each failure path must release that reservation and the active peer operation reference.
- The test injects each failure independently, retries successfully on the same peer, sends successfully through a second peer, verifies both peers remain `open`, and then verifies runtime teardown closes both transports.
- The test hook declaration is exposed only under `FLAT_RUNTIME_TESTING`; it is not a FlatL native or public sockets API. Production queue limits and normal send semantics are unchanged.
- Validation: `make -j2 all` PASS; `make docs` PASS (54 sections); `bin/run_tests 'flvm[103-106]' -v -e` PASS (4/4); `flvm#106` passed five additional consecutive runs (5/5). The test case output names for #103–#105 were made unique to avoid collisions with stale `/tmp` artifacts from earlier runs. Full default suite not run.

### Networking roadmap after archive 423

The current `sockets` native module is WebSocket-only. The next track is
`plans/80_RAW_SOCKET_TRANSPORTS.md`, covering raw TCP streams and UDP datagrams
on the existing portable reactor/event-source foundation. WebSocket message
semantics must remain separate from TCP stream and UDP datagram semantics.


## Archive 424 — raw TCP/UDP API contract and deferred synchronization plan

Defined the first raw-socket API/lifecycle contract in
`plans/80_RAW_SOCKET_TRANSPORTS.md`. The proposed API separates TCP streams
from UDP datagrams, uses runtime-owned numeric handles, defines asynchronous
TCP connect/listen/accept, stream chunk/EOF/half-close behavior, bounded
queues and explicit backpressure, UDP datagram boundaries and sender metadata,
DNS/timeouts, cancellation, runtime teardown, and native POSIX/Windows versus
browser WASM capabilities. Raw TCP/UDP will initially use a separate registry
rather than sharing WebSocket peer records. The API names in the plan are
proposals only and are not implemented in this archive.

Added `plans/81_SYNC_PRIMITIVES.md` to retain the proposed scheduler-aware
Mutex, WaitGroup, Once, Atomic, RWLock and future Barrier design. This work is
explicitly deferred; the immediate sequence remains TCP first, then UDP.

Validation: documentation/plan review only. No build or tests were required
because no source code or executable behavior changed. The next step is 80.2,
starting with native nonblocking TCP transport primitives and loopback tests.


## Archive 430 — TCP client connect foundation
- Archive 430 adds a runtime-owned nonblocking TCP client peer path for numeric IPv4/IPv6 addresses, shares the existing peer send/receive/backpressure/close machinery, and publishes `open` or `error`/`close` on the client peer source.
- FlatL exposes `sockets.tcpConnect(host, port)` and `sockets.tcpPeerSource(socketId)`. `tcpClose(socketId)` cancels an in-progress handshake.
- `flvm#111` validates runtime client-to-server and server-to-client binary event delivery on loopback.
- At the Archive 430 checkpoint, DNS worker queue, hostname support and connect deadlines were pending; Archive 431 implements the bounded resolver queue and logical peer cancellation. Connect deadlines remain pending.


## Archive 431 – TCP asynchronous DNS resolver

- `sockets.tcpConnect(host, port)` now supports hostnames through a runtime-owned bounded resolver queue (two workers, 32 queued jobs); numeric IPv4/IPv6 remains on the direct nonblocking path.
- Resolver jobs own their hostname and refer to peers by runtime-scoped ID. `tcpClose()` removes the runtime peer; queued work is skipped and late in-flight `getaddrinfo()` results are discarded after checking the registry under its mutex. The OS resolver call itself is not interruptible. Runtime destruction signals and joins resolver workers before destroying the I/O service.
- `flvm#112` verifies `localhost` resolution over IPv6 loopback and binary bidirectional delivery.
- Connect deadlines/timeouts and trying alternate resolved addresses after asynchronous connect failure remain pending.
- Validation in this checkpoint: `make all -j2` PASS; `flvm[111-112]` PASS (2/2); broader TCP/WebSocket regressions pending.


## Archive 436 — TCP queued resolver lifecycle

- Added `flvm#115` for logical `tcpClose()` cancellation while a DNS job is queued. It verifies the canceled peer receives one `close` event, no `error`, and no late/duplicate terminal event after resolver workers resume.
- Added a runtime teardown scenario with both resolver workers held and eight queued hostname connections. Destruction wakes/joins the workers and releases queued jobs and resolving peers.
- Test-only resolver pause remains guarded by `FLAT_RUNTIME_TESTING`; no production API was added.
- Active `getaddrinfo()` remains non-interruptible; the test does not claim to interrupt it. Windows runtime validation and broader transport fault injection remain pending.


## Archive 440 — runnable TCP client/server demonstration

- Added `examples/native_host/raw_tcp_echo_demo_host.c`, a POSIX supervisor that runs the FlatL TCP echo server and client bytecode in separate processes with independent persistent `FlatRuntime` instances.
- Added `make raw-tcp-echo-demo`; the host starts the server, runs the client, waits for the complete echo exchange, and then stops the server process.
- Added `flvm#119` to compile both examples and run the actual loopback client/server exchange on POSIX. Non-POSIX platforms retain the compile check and report the host demo as skipped.
- Updated `examples/raw_tcp_client_echo.fl` to reload its accumulated response before printing it in the success block.
- Expanded `doc_src/natives/sockets.md` with host requirements, exact commands, expected output, fixed port and platform scope. Regenerate `docs/doc_site` using `make docs`.
- The demo host is intentionally a focused supervisor, not a general-purpose host API. It uses process exit as the final cleanup boundary for the demonstration child runtimes.


### TCP demo temporary-directory portability

- Updated the Native Sockets TCP echo demonstration instructions to compile bytecode under `$TMPDIR`, falling back to `{repo}/.flatl_run_tmp` when unset.
- This avoids hard-coded `/tmp` paths on Termux/Android, where the writable temporary directory is supplied through `TMPDIR`.
- The automated `flvm#119` case already uses the test runner's portable `{tmp}` directory and required no change.


## Networking checkpoint — archive 442 (2026-11-29)

- Added low-level nonblocking UDP transport primitives in `include/flat_udp_transport.h` and `src/net/flat_udp_transport.c`: IPv4/IPv6 bind, ephemeral bound-port lookup, atomic datagram send-to, one-datagram receive-from, sender metadata, close, and distinct WOULD_BLOCK/TRUNCATED/ERROR results.
- UDP shares the TCP transport's reference-counted Winsock startup/cleanup ownership. POSIX sockets are nonblocking and marked close-on-exec.
- Added `flvm#120` for multiple loopback senders, byte-exact binary datagrams, preserved packet boundaries, empty datagrams, sender-port identity, truncation detection, and IPv6 loopback when available.
- Added UDP transport source to the native runtime build and documented the 80.4.1 implementation boundary. No UDP runtime registry, event delivery, or FlatL native API is introduced yet.
- Validation in this environment: pending. Termux and Windows validation are also pending.


## Archive 452 — native socket demo build ownership

- Removed the TCP and UDP demonstration supervisor executables from `all`, which also removes them from `make rebuild` and `make rebuild-native`.
- Kept the explicit `raw-tcp-echo-demo` and `raw-udp-request-reply-demo` targets for developers who want to build and run them manually.
- Changed `flvm#119` and `flvm#125` to build the corresponding supervisor on demand before running the real separate-process FlatL client/server exchange. Non-POSIX builds retain a clearly reported skip after compiling the FlatL examples.
- Updated raw socket and native sockets documentation.

## Archive 453 — socket demonstration hosts use the shared native object cache

- Updated `raw-tcp-echo-demo` and `raw-udp-request-reply-demo` to link the
  configuration-keyed `FLVM_TEST_COMMON_OBJ` cache rather than compiling the
  complete runtime/VM/platform source list again for each demo executable.
- Each host-specific C source is still compiled separately, and the explicit
  Make targets plus the on-demand execution from `flvm#119` / `flvm#125` remain
  unchanged.
- Documented this final cache coverage step in
  `plans/54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md` and the roadmap.
- Validation in archive 453: both explicit demo targets built successfully;
  `bin/run_tests 'flvm[119,125]' -e -v` passed 2/2; `make docs` generated
  the 55-section documentation site. The shared cache contains 96 common
  object files for the active configuration. The user confirmed that archive
  452's `flvm[115-150]` selection passed 14/14.


## Networking checkpoint — archive 454

- Added a test-only one-shot UDP allocation fault hook and `flvm#129` for
  queued-datagram node/payload allocation rollback. The test verifies both
  failures leave the socket usable and that a subsequent binary datagram is
  delivered after writable readiness resumes.
- The hook is compiled only with `FLAT_RUNTIME_TESTING`; production API and
  transport behavior are unchanged. Resolver-job, pending-receive and
  event-payload allocation failures remain future coverage.
- Validation: `make -j2 all` PASS; `make docs` PASS (55 sections);
  `flvm[120-129]` PASS (10/10); `flvm#129` passed five additional
  consecutive runs. Termux ASan/UBSan and Windows/Winsock validation remain
  open.


## Networking checkpoint — archive 455

- Routed the UDP resolver-job structure, hostname copy and datagram payload copy through the existing test-only allocation-failure hook. Production builds still call the standard allocator through the wrappers and expose no new public API.
- Added `flvm#130`, which injects failure at each of the three allocation boundaries for hostname-based UDP sends, checks that the operation is rejected, and then verifies byte-exact delivery through the same socket using a numeric loopback destination.
- Pending receive retention and event-payload construction allocations remain uncovered; sanitizer and Windows/Winsock validation remain open.


## Networking checkpoint — archive 456

- Routed the UDP pending-receive retention buffer allocation through the existing `FLAT_RUNTIME_TESTING` allocation-failure hook; production behavior and public API are unchanged. After archive 457 added three event-construction fault points ahead of pending retention, `flvm#131` now selects allocation boundary 4 so it continues to target the pending buffer specifically.
- Added `flvm#131`: while the receive event queue is full, inject failure for the first pending-buffer allocation, then send another datagram and verify that it is retained and delivered byte-exactly after queue drain. This confirms socket recovery and WAIT resumption; it does not claim that a datagram already consumed from the OS can be recovered after allocation failure.
- Current-host focused test passed. Termux validation, ASan/UBSan and Windows/Winsock validation remain open.


## Networking checkpoint — archive 457

- Added `FLAT_RUNTIME_TESTING`-only allocation failure points for UDP receive-event collection creation, string-pool creation and binary payload copying, plus error-event collection and string-pool creation. Production builds continue to use the normal allocation functions and expose no new public API.
- Added `flvm#132` to verify receive event construction failures clean up partial ownership and publish a receive error; error event construction failures are also injected while forcing a send error, after which the same socket successfully sends a datagram.
- The test does not claim recovery of an inbound datagram already consumed from the OS. Allocations internal to object building/event broker remain outside this injection boundary.
- Termux and Windows/Winsock validation remain open; the POSIX ASan/UBSan evidence is recorded in archive 458.


## Networking checkpoint — archive 458: TCP/UDP ASan/UBSan sweep

- Compiled and ran dedicated harnesses `flvm#115`, `#116`, `#117`, `#123`,
  `#127`, `#128`, and allocation-failure cases `#129`–`#132` with GCC
  `-fsanitize=address,undefined -fno-omit-frame-pointer` and LeakSanitizer enabled.
  All ten harnesses passed without sanitizer reports.
- Rebuilt the normal configuration with `make -j2 all`; `make docs` passed
  (55 sections); `bin/run_tests 'flvm[115-132]' -e -v` passed 18/18 with
  1294 discovered cases.
- The first sanitizer compile using `-O1 -g` exceeded the outer command limit;
  the same build was resumed with `-O0 -g0` and four parallel jobs and completed.
- This is focused evidence only. ThreadSanitizer, Termux, Windows/Winsock and
  the full test suite remain unverified. No production source or public API
  changed in this validation-only checkpoint.


## Networking checkpoint — archive 459: TCP/UDP ThreadSanitizer sweep

- Ran twelve focused native harnesses with GCC 14.2.0 ThreadSanitizer and `TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1`: `flvm#115-117`, `#121-123`, and `#127-132`. All twelve passed without TSan reports.
- The coverage includes TCP resolver cancellation/teardown, UDP receive backpressure, concurrent senders, resolver lifecycle, close races, socket churn and all four UDP allocation-fault harnesses.
- An exploratory contiguous `flvm[115-132]` run exceeded the outer command time limit while executing `flvm#119`; it is explicitly excluded from the result. The focused harnesses were rerun separately and passed.
- This is POSIX-host-only focused evidence. Termux and Windows/Winsock TSan remain open; no production source or public API changed.


## Networking checkpoint — archive 460: ownership audit and UDP resolver fallback

- Audited TCP/UDP socket registry, resolver-job, pending-buffer, event-payload, callback and teardown ownership paths, and documented the observed lock ordering in `plans/84_TCP_UDP_OWNERSHIP_AUDIT_AND_UDP_FALLBACK.md`.
- Fixed a UDP hostname-resolution reporting issue: a failed intermediate DNS candidate no longer emits a `send` error if a later candidate successfully accepts the datagram. When every candidate fails, the resolver still emits one aggregate asynchronous error. Numeric-address send errors retain their prior behavior.
- Added `flvm#133`, which injects a failure on the first candidate and checks exact delivery through a later address family with no transient error event. The test explicitly skips when dual-family localhost resolution is unavailable. A negative-control run with the old publication behavior made the regression fail as expected.
- Validation in this workspace: `make -j2 all` PASS; `flvm[115-119]` 5/5; `flvm[120-124]` 5/5; `flvm[125-128]` 4/4; `flvm[129-133]` 5/5; five additional `flvm#133` runs PASS; `make docs` PASS (55 sections).
- Termux validation of archive 460 and real Windows/Winsock validation remain open.

## Networking checkpoint — archive 461: deterministic UDP fallback regression

- Corrected `flvm#133` after Termux exposed a real test portability issue: the test's preliminary `getaddrinfo("localhost")` lookup could return a different IPv4/IPv6 order from the runtime resolver worker's later lookup. The test therefore sometimes bound its receiver to the family that was attempted first, making the injected first-candidate failure consume the only usable path.
- Added `flat_runtime_udp_test_resolver_first_family()` as a deterministic native-test hook. The resolver worker preserves normal system ordering by default; only the test explicitly requests a preferred first family. The test now deliberately makes that first family incompatible with its bound sender/receiver, then verifies that the later family delivers the exact binary payload without a transient error event.
- Validation in this workspace: `make -j2 all` PASS; `make docs` PASS (55 sections); split ranges `flvm[115-119]` 5/5, `flvm[120-124]` 5/5, `flvm[125-128]` 4/4, `flvm[129-133]` 5/5; five additional `flvm#133` runs PASS.
- Termux validation of archive 461 remains open.


## Networking checkpoint — archive 462: deterministic UDP candidate-list test

- Replaced the `localhost` dual-stack/family-order dependency in `flvm#133` with `flat_runtime_udp_test_resolver_candidates()`, which supplies an explicit two-address result list to the next native-test resolver job.
- The test now injects a first-candidate failure and confirms that the second candidate delivers the exact binary datagram without a transient error event. It no longer skips or relies on IPv6 availability, and does not compare independent `getaddrinfo()` orderings.
- Normal resolver behavior is unchanged: absent the native-test override, the worker still calls `getaddrinfo()` and tries candidates in system-returned order.
- Validation in the available POSIX workspace: `flvm[115-119]` 5/5; `flvm[120-124]` 5/5; `flvm[125-128]` 4/4; `flvm[129-133]` 5/5; five additional `flvm#133` runs PASS; `make -j2 all` PASS; `make docs` PASS (55 sections).
- Termux validation of archive 462 and real Windows/Winsock execution remain open.


## Networking checkpoint — archive 463: zero-length UDP datagrams

- Added `flvm#134` for zero-length datagrams at the runtime boundary. An inbound empty datagram must produce a `socket/receive` event whose `data` value is an empty inline string.
- Verified that an empty outbound datagram queued under forced `WOULD_BLOCK` is retained as a distinct FIFO node and delivered before a following binary payload. This covers the important distinction between queue byte accounting and queue item accounting.
- Updated `doc_src/RAW_SOCKET_TRANSPORTS.md`.
- Current POSIX validation: focused native harness and `flvm[129-134]` PASS (6/6). Termux validation of archive 463 and Windows/Winsock execution remain open.


## Cross-platform confirmation — archive 462 regression

The user ran `bin/run_tests 'flvm[129-133]' -e -v` on Termux and reported 5/5 passing. This closes the Termux validation item for the archive-462 resolver fallback regression. Windows/Winsock execution remains unverified.

## Networking checkpoint — archive 464: zero-length UDP queue bounds

- Added `flvm#135` to prove that zero-length datagrams consume queue item slots even though their payload byte count is zero.
- With forced `WOULD_BLOCK`, the test fills the per-socket queue with 128 empty datagrams, verifies that the next enqueue is rejected, then drains all 128 as distinct packets and confirms the same socket accepts another send.
- Documented why queue item-count limits are required in addition to byte limits.
- POSIX validation: native harness PASS; repeated `flvm#135` PASS; `flvm[129-135]` PASS; `make -j2 all` PASS; `make docs` PASS.
- Termux validation of `flvm#135` and real Windows/Winsock execution remain open.


## Networking checkpoint — archive 465: portable UDP payload boundary

- Standardized the runtime maximum UDP payload to 65,507 bytes, the maximum IPv4 UDP payload after IPv4 and UDP headers. This avoids accepting a 65,508–65,527-byte range that cannot be sent as a normal IPv4 UDP datagram, while retaining a portable limit for both address families.
- Added `flvm#136`: an inbound maximum-size datagram is delivered byte-exactly as one event; an outbound maximum-size datagram is delivered byte-exactly; a 65,508-byte send is rejected before native I/O; and a subsequent small send succeeds on the same socket.
- Focused native harness passed in the current POSIX workspace. Termux and Windows/Winsock validation remain open.


## Networking checkpoint — archive 466: UDP receive truncation recovery

- Added a native-test-only receive-capacity override to force truncation consistently across POSIX and Winsock without requiring a platform-dependent maximum-size packet.
- Added `flvm#137`: a datagram larger than the forced receive capacity must produce a `socket/error` event (`operation=receive`, `category=truncated`) and must not produce a partial `socket/receive` event. A following smaller datagram must be delivered byte-exactly through the same socket.
- The transport already distinguished `FLAT_UDP_IO_TRUNCATED` (`MSG_TRUNC` on POSIX and `WSAEMSGSIZE` on Windows); this archive adds deterministic runtime-level regression coverage rather than changing production receive semantics.
- POSIX validation pending in this checkpoint. Termux and Windows/Winsock validation remain open.


## Cross-platform confirmation — archive 465

The user reported that the archive-465 tests passed on their Termux environment. This confirms the portable payload-boundary regression on Termux. Windows/Winsock execution remains unverified.


## Networking checkpoint — archive 468: I/O reactor readiness-batch fairness

- Audit found a generic starvation case in `flat_io_reactor_wait()`: each wait scanned the registration snapshot from index zero and stopped at the caller's event capacity. With more than 64 continuously ready descriptors, the first 64 could be returned forever.
- Added a round-robin scan cursor tied to descriptor identity. The next scan starts immediately after the last emitted readiness event, wrapping around; if that descriptor has been removed, scanning safely starts at the beginning.
- The cursor advances only when readiness events are returned, not on timeout or wake-only waits. The public API and bounded event capacity are unchanged.
- Added `flvm#139`, registering 130 simultaneously readable socket pairs and requiring three 64-event batches to cover all 130 registrations.
- POSIX validation: `flvm#139` PASS; full native build PASS; documentation build PASS. Repeated and adjacent regression runs are recorded with archive 468.
- Windows/Winsock and Termux execution remain open; the Windows harness currently defers the POSIX-specific socketpair scenario.

## Networking checkpoint — archive 469 (2026-11-30)

- Added `flvm#140`: 70 runtime-owned UDP sockets are made readable before event collection. The test verifies every socket's receive subscription gets exactly one byte-exact datagram, crossing the real `FlatIoService` 64-event batch boundary and validating the generic reactor fairness fix through the UDP runtime.
- `flvm#140` passed its initial run and five additional consecutive runs. `flvm[134-140]` passed 7/7.
- Added `plans/90_FLEDITOR_TCP_UDP_BROWSER_TUNNEL.md`, a phased architecture roadmap for a standalone native gateway and browser/WASM socket backend. It explicitly preserves FLEditor as a static browser application with no server-side component.
- No transport behavior, public sockets API, FLEditor UI or tunnel code changed in this checkpoint.
- Validation: `flvm[120-128]` PASS (9/9), `flvm[129-133]` PASS (5/5), `flvm[134-140]` PASS (7/7), `make -j2 all` PASS, `make docs` PASS (55 sections), and UBSan `flvm[139]` + `flvm[140]` PASS. An ASan attempt did not complete within the available command time limit; it is not counted as a result.
- Remaining platform validation: Termux and Windows/Winsock for the focused UDP/reactor matrix. ASan/UBSan/TSan and broader lifecycle validation should be run as the next audit step where the host runtime permits.

## Browser tunnel direction — planned, not implemented

The next networking initiative is plan 90: define the backend/event contract, implement a standalone authenticated gateway and multiplexed WebSocket protocol, then deliver TCP client, TCP reverse-listener, UDP datagram and UDP bind/reply support in phases. FLEditor only stores preferences and connects its WASM runtime to the gateway; it does not host the gateway. UDP over WebSocket preserves datagram framing but not native UDP loss/reordering/latency semantics because the tunnel rides over TCP.


## Networking checkpoint — archive 470: socket backend contract / Phase 0

- Audited the current FlatL socket boundary. `sockets.tcp*` and `sockets.udp*` call optional `FlatTaskNativeBridge` callbacks; native builds install callbacks that reach the runtime TCP/UDP registries. This language/task bridge remains the public API boundary and does not need tunnel-specific changes.
- Confirmed native TCP and UDP registries independently own descriptors, resolver work, bounded queues and `FlatIoService` instances. TCP/UDP public handles are transport-local; event source IDs are allocated from the runtime-wide source namespace.
- Confirmed browser WASM intentionally leaves TCP/UDP task-bridge callbacks unset and the runtime getters return `NULL`. Existing browser WebSocket support is a separate event adapter and does not provide arbitrary TCP/UDP.
- Added `plans/91_SOCKET_BACKEND_CONTRACT.md`: event payloads and ordering, runtime handle/source/gateway-channel identity mapping, backend responsibilities, capability/failure semantics, browser callback integration, bounded backpressure and teardown requirements.
- Updated plan 90: Phase 0 is complete. The backend vtable is deliberately deferred until it can be introduced with the first real tunnel transport integration and validated against TCP/UDP behavior, rather than adding an unused abstraction.
- User validation: `flvm[133-140]` PASS (8/8) on Termux. This includes the UDP resolver fallback, empty datagrams, bounded queues, max payload, truncation recovery, receive fairness, reactor fairness and runtime readiness across the event-batch boundary.
- No C/runtime behavior changed. `make docs` is the documentation validation for this checkpoint; Windows/Winsock validation remains open.

**Next:** Phase 1 — standalone FlatL Tunnel Gateway protocol/session design and implementation. FLEditor remains static/browser-only; the gateway is a separate native process.


## Networking checkpoint — archive 471: test tooling policy

- Replaced the three Python SCHM bytecode mutators in `types#73-75` with a shared C helper under `test/tools/`.
- Replaced the Python HTTP transport test runner with a Node.js runner; registered the test in the existing `bin/run_tests` framework and updated the Makefile/docs.
- Kept `scripts/gen_date_tests.py` because it is a generator, not a test or test runner.
- User confirmed all tests pass on their environment.
- Project test policy: C/C++ or Node.js test cases/runners; no Python test cases or standalone Python test runners.

## Networking checkpoint — archive 472: tunnel protocol v1 framing

- Added `include/flat_tunnel_protocol.h` and `src/tunnel/flat_tunnel_protocol.c` with an allocation-free C codec for the 16-byte `FLT1` frame header.
- Version 1 uses big-endian fields, zero reserved flags, an explicit channel ID and exact payload length. Each protocol frame maps to one WebSocket binary message.
- Added initial frame type IDs for handshake/control, TCP, UDP, flow-control and structured errors. This assigns IDs only; operation payload schemas and session semantics are not yet implemented.
- Added `flvm#141` for binary-safe round trips, zero-length payloads, malformed magic, unsupported versions/types, reserved flags, truncated/trailing bytes, oversized declarations and output-capacity failures.
- Added `doc_src/TUNNEL_GATEWAY_PROTOCOL.md` and updated plans 90/91 to distinguish completed framing from outstanding authentication, channel state, gateway listener and forwarding.
- No native socket, WebSocket server, browser WASM or FLEditor behavior changed.


## Networking checkpoint — archive 473: tunnel session/channel primitive

- Implemented `FlatTunnelSession`: `NEW`, `VERSION_NEGOTIATED`,
  `AUTHENTICATED`, `CLOSING`, `CLOSED`. Client HELLO carries a big-endian
  minimum/maximum version range; AUTH carries a 1–256 byte token prefixed by
  its big-endian length. Authentication is delegated to a gateway callback;
  the session does not retain credentials and closes after three failed tries.
- Added `flat_tunnel_constant_time_equal()` for credential verification.
- Added a 256-active-channel bounded registry. IDs are nonzero, strictly
  increasing and never reused during a session. TCP peer channels track local
  write shutdown and remote EOF independently; listeners and UDP sockets use
  ordinary close lifecycle. Session teardown closes all channels.
- Added `flvm#142`; `flvm[141-142]` passes.
- Added `plans/92_TUNNEL_SESSION_AND_CHANNEL_LIFECYCLE.md`; Phase 1B in plan 90
  now distinguishes completed session primitives from outstanding WebSocket
  response serialization, heartbeat, operation schemas and gateway executable.
- No native socket, WebSocket, WASM or FLEditor integration changed.


## Networking checkpoint — archive 474: WASM virtual UDP foundation

- Reframed the FLEditor networking initiative around a browser-only in-memory
  virtual network. Users do not need to install or run a standalone gateway
  for local simulator operation; remote WebSocket relay is optional.
- Added `FlatVirtualNet` (`include/flat_virtual_net.h`,
  `src/net/flat_virtual_net.c`) as a transport-only UDP routing primitive. It
  supports logical endpoint binds, wildcard destination routing, ephemeral
  ports, FIFO datagrams (including empty datagrams), per-endpoint queue bounds,
  explicit backpressure/no-route results, close and truncation recovery.
- Added `flvm#143` with C tests for route metadata, FIFO, empty datagrams,
  wildcard bind, ephemeral allocation, conflicts, queue backpressure, close and
  truncation recovery.
- Added `doc_src/VIRTUAL_NETWORK.md` and plan 93; revised plans 90–92 and the
  roadmap to make the local simulator primary and the relay optional.
- The primitive is not yet connected to FlatRuntime, FlatTaskNativeBridge or
  FLEditor WASM. Runtime event publication and two-runtime sharing are the
  next integration step. Native POSIX/Winsock behavior is unchanged.


## Networking checkpoint — archive 476: runtime UDP bridge selection

- Added `flat_runtime_virtual_udp_attach(runtime, network)` and a runtime-owned adapter pointer. The `FlatVirtualNet` remains externally owned and must outlive every attached runtime. Attach before task execution; the simulator remains serialized-event-loop owned.
- Under `FLAT_WASM_BUILD`, `flat_runtime_run_scheduled()` now lazily creates and attaches one module-lifetime shared virtual network before creating the root task. Each one-shot runtime destroys its adapter/endpoints, while the in-memory network remains available for later runs in the same loaded WASM module.
- Configured the UDP callbacks in `FlatTaskNativeBridge` for WASM as well as native builds. When a virtual network is attached, bind/source/bound-port/send/close/state use the virtual adapter; native builds without one continue through the existing OS UDP implementation.
- Wired `flat_runtime_event_next()` to resume virtual UDP delivery after consuming a `socket/receive` event, so a full subscriber queue no longer requires a caller-side manual resume.
- Updated `flvm#144` to attach both runtimes through the runtime API and verify that draining 257 queued datagrams delivers the final packet automatically after the 256-event queue fills.
- Added `flat_runtime_virtual_udp.c` and `flat_virtual_net.c` to the common `Makefile` VM source graph; updated the virtual network docs and plans 90/93.

Validation: `make -j2 all` PASS; `bin/run_tests 'flvm[141-144]' -v -e` PASS (4/4); direct `test-runtime-virtual-udp-bridge` PASS; strict compile-only `FLAT_WASM_BUILD` checks of `flat_runtime.c`, `flat_runtime_virtual_udp.c` and `flat_virtual_net.c` PASS using Emscripten API stubs. Actual Emscripten validation was not run: `emcc` is unavailable, and `Makefile.wasm` is absent from the supplied archive, so the Emscripten source graph could not be reconciled or linked. The native OS UDP implementation was not replaced.


## Networking checkpoint — archive 477: FlatL virtual UDP E2E

- Added `test/cases/flvm/145_virtual_udp_flatl_e2e/program.fl` and its C runtime harness. The test compiles a real FlatL program, attaches a `FlatVirtualNet` to the runtime, and drives the cooperative scheduler. FlatL binds virtual client/server sockets, registers `socket/receive` handlers through `task.spawnFor`, sends `ping`, replies with `pong:ping`, and verifies the reply through Channel.
- Added the same program to `docs/fleditor_site/examples/virtual_udp_request_reply.fl` and registered it in the FLEditor examples manifest.
- Updated `doc_src/VIRTUAL_NETWORK.md`, plans 93/94/95, plan index and roadmap.

Validation: `bin/run_tests 'flvm[134-145]' -v -e` PASS (12/12); `make -j2 all` PASS; `make docs` PASS (57 sections); the test compiles the `.fl` source with `flc` and executes it through the runtime bridge. This is a native-host E2E test with an explicitly attached virtual network, not an actual browser/WASM run. `Makefile.wasm` remains absent from the supplied source tree and `emcc` is unavailable, so Emscripten link and FLEditor browser validation remain open.

## Networking checkpoint — archive 479: Emscripten virtual UDP source graph

- Started from the newly supplied complete branch snapshot containing the real `Makefile.wasm`; no files were reconstructed from the older, unrelated branch archive.
- Added `src/common/flat_runtime_virtual_udp.c` and `src/net/flat_virtual_net.c` to the WASM `VM_SRC` list. The existing `flat_runtime_socket_event.c` was already present.
- Kept native POSIX/Winsock TCP/UDP transport implementations out of the WASM source graph. The virtual backend is included for both `http=0` and `http=1` configurations.
- Strict compile-only check of the two new WASM sources passed; source-list expansion checks passed for both HTTP configurations.

Validation: `flvm[15,141-145]` PASS (6/6); `make -j2 all` PASS; `make docs` PASS (57 sections); `doc_src/index.json` validated by the documentation build. Actual `emcc` link and browser E2E were not run because Emscripten is unavailable in this environment. Next: user runs `make fleditor-wasm` in Termux, then `virtual_udp_request_reply.fl` in FLEditor.


## Networking checkpoint — archive 480: virtual TCP transport core

- Extended the existing `FlatVirtualNet` object with TCP listener and peer
  registries. TCP and UDP share the same in-memory network object but keep
  protocol-specific port namespaces and private handle state.
- Added fixed/ephemeral TCP listener binds, wildcard listeners, bounded pending
  accept backlog, synchronous connect/accept pairs and local/remote metadata.
- Added ordered byte-stream queues with partial reads and lazy capacity growth;
  each peer is bounded by `max_tcp_queued_bytes_per_peer` (default 1 MiB) and
  the network is bounded by `max_tcp_queued_bytes_total` (default 16 MiB).
  `tcp_send` is all-or-nothing and returns explicit BACKPRESSURE without
  accepting a prefix.
- Added non-consuming `tcp_peek` + explicit `tcp_consume`, independent
  `tcp_shutdown_write` with EOF after buffered bytes drain, abortive close and
  listener-stop behavior that rejects new connects and closes pending
  unaccepted peers while preserving already accepted peers.
- Added readiness notifications for pending accepts and peer data/EOF/close.
  The transport core remains serialized-event-loop owned; callbacks are
  synchronous and must only bridge to event publication, never run FlatL VM
  handlers directly.
- Added `flvm#146` covering connect/listen/accept, late notification replay,
  byte-exact stream delivery, partial reads, ring wraparound, bounded
  backpressure, half-close, reverse-direction traffic, abortive close, backlog
  saturation and listener stop cleanup.
- Added plan 96 and updated plans 90/91, roadmap, plan index and
  `doc_src/VIRTUAL_NETWORK.md`.
- User validation from archive 479: full Termux rebuild including WASM passed;
  all 145 then-registered `flvm` tests passed.

Validation in archive 480 workspace: `flvm[15,141-146]` PASS (7/7);
`flvm#45` also passes in isolation; `make -j2 all` PASS; `make docs` PASS (57
sections); `-DFLAT_WASM_BUILD` strict syntax check of `flat_virtual_net.c`
PASS; direct ASan+UBSan `flvm#146` harness PASS with leak detection. A full
`bin/run_tests flvm -v -e` attempt reached the 10-minute tool execution limit
while processing #45, but #45 passed when run alone and no assertion failure
was reported. The user had already confirmed all 145 tests passed on Termux
before this archive. The native TCP backend and FlatL TCP task bridge are
unchanged. Runtime virtual TCP integration is the next step.


## Networking checkpoint — archive 481: FlatRuntime virtual TCP adapter

- Added `FlatRuntimeVirtualTcp` in `include/flat_runtime_virtual_tcp.h` and
  `src/common/flat_runtime_virtual_tcp.c`, attached to an externally owned
  shared `FlatVirtualNet`.
- Added runtime-owned source IDs for TCP listeners and peers; accepted peers
  publish the established connection metadata and open event. Client peers
  publish open; receive events retain the native TCP payload (`transport`,
  `data`, `eof`). Error and close events use the standard event broker.
- Implemented listener/connect/accept bridge operations, send/backpressure,
  independent write-half shutdown, peer/listener state and close/stop lifecycle.
- Receive delivery uses non-consuming peek followed by event publication and
  consume. WAIT backpressure pauses the peer and `flat_runtime_event_next()`
  automatically resumes it. Fatal publication failures close the peer rather
  than consuming bytes silently.
- Routed the existing `FlatTaskNativeBridge` TCP callbacks through the virtual
  adapter when attached. Native builds without a virtual adapter continue to
  call the existing POSIX/Winsock `flat_runtime_tcp_*` implementation.
- FLEditor's one-shot WASM runtime now attaches TCP and UDP adapters to the same
  module-lifetime virtual network. `Makefile.wasm` includes the TCP adapter
  source and still excludes native OS TCP transport sources.
- Added `flvm#147`: two independent runtimes share one network and validate
  connection/open events, embedded-NUL byte streams, 256-event queue
  backpressure and recovery, half-close, reverse-direction response, EOF and
  teardown. Added plan 97 and updated plans 90/91/96, roadmap, plan index and
  virtual-network documentation.

Validation: `flvm[15,141-147]` PASS (8/8); `make -j2 all` PASS; direct
`test-runtime-virtual-tcp-bridge` PASS. The supplied workspace has no `.git`
metadata. The user's confirmed full Termux/WASM rebuild for archive 479
predates this TCP adapter; archive 481 still requires a fresh Termux `rebuild`
and browser TCP E2E. Native TCP behavior is unchanged.


## Networking checkpoint — archive 482: FlatL virtual TCP E2E

- Added `flvm#148`, compiling and executing a normal FlatL TCP echo program
  against a runtime with an attached in-memory `FlatVirtualNet`.
- The program registers the listener's `socket/connection` handler, obtains
  the accepted peer source, registers both peer receive handlers, sends two
  separate client writes, then half-closes the client write side.
- The server echoes each received stream chunk, waits for EOF, and half-closes
  its own write side. The client concatenates receive chunks and validates the
  complete response at EOF; it does not assume TCP message framing.
- Added the same source as
  `docs/fleditor_site/examples/virtual_tcp_echo_half_close.fl` and registered
  it in the FLEditor starter manifest and examples README.
- Added plan 98 and updated plan 97, plans 90/91/96, roadmap and virtual
  networking documentation.

Validation: `flvm#148` PASS; the full relevant regression set, build, docs,
FLEditor example smoke test and strict WASM source checks are recorded in the
archive 482 handoff. The supplied workspace has no `.git` metadata. The user
confirmed archive 479's full WASM rebuild before the TCP adapter existed; a
fresh Emscripten rebuild and browser TCP example run are still required.
Native TCP behavior is unchanged.


## Networking checkpoint — archive 483: virtual TCP multi-client and lifecycle hardening

- Extended `flvm#146`'s transport-core harness and added `flvm#149` to validate
  24 simultaneous client connections, accept metadata, per-peer stream
  isolation, interleaved request/reply traffic and embedded-NUL byte fidelity.
- Verified that closing one client affects only its paired server peer, and
  that stopping the listener rejects new connects while already accepted
  connections continue to exchange data.
- Fixed a listener lifecycle leak: `flat_virtual_net_tcp_stop()` now unlinks
  and frees the stopped listener and decrements `tcp_handle_count`. The
  previous implementation retained one listener object and one handle slot
  per listener ever stopped, which could exhaust a long-running browser
  simulator after repeated listen/stop cycles.
- Added a fixed 64-ID stopped-listener history. Recent stopped IDs still report
  state 2; pending-accept inspection returns zero and accept returns EMPTY.
  Older IDs age out and become unknown. No unbounded tombstone objects remain.
- Updated `doc_src/VIRTUAL_NETWORK.md`, plan 99, plans 90/96, roadmap and plan
  index.

Validation: `flvm#149` PASS; `flvm[15,141-149]` PASS (10/10); direct C11
`-Wall -Wextra -Werror` build PASS; ASan+UBSan with leak detection PASS;
`make -j2 all` PASS; `make docs` PASS (57 sections);
`make fleditor-examples-smoke` PASS (32 files); JSON manifests PASS. The
supplied archive has no `.git` metadata, so branch/commit status cannot be
inspected. FLEditor Networking Settings are not yet implemented; they remain
next, as explicitly requested, and will be added to the Settings UI rather
than exposed only as compile-time options. Native TCP remains unchanged.


## Current networking checkpoint — archive 484

- FLEditor Settings now exposes a Networking section for simulator enable/disable, independent TCP/UDP switches, virtual endpoint capacity, UDP queue count/bytes, TCP per-peer/aggregate queue bytes, TCP listen backlog, and ephemeral port range.
- Preferences persist under `flatl-fleditor-network-prefs`, are range-normalized, and reset with the global Settings reset.
- Before each WASM run, the UI calls `flat_wasm_virtual_net_configure`; the WASM runtime replaces its idle shared virtual network and attaches only enabled adapters. Changes are not applied to active runs.
- `FlatVirtualNetConfig.max_tcp_backlog` now caps listener backlog. A zero config field preserves the existing compatibility ceiling of 1024; FLEditor's default is 16.
- `fleditor-theme-smoke`, virtual TCP core backlog coverage, native build, docs and relevant `flvm` regressions are the validation gates. A user-side Emscripten rebuild and interactive browser check remain required before marking the UI-to-WASM path fully validated.
- Live resource counters, cross-tab networking and the optional remote tunnel remain pending.


## Networking checkpoint — archive 485

- `FlatVirtualNetStats` exposes active UDP endpoints, UDP queued datagrams/bytes, active TCP listeners, TCP peer handles, pending accepts, TCP queued bytes, configured limits and cumulative backpressure counters.
- `flat_wasm_virtual_net_stats_json()` exports the module-lifetime WASM network snapshot.
- Settings → Networking now displays these values and polls once per second while visible, with a manual refresh control.
- Counters reset when the virtual network is recreated at a Run boundary. The UI distinguishes peer handles from deduplicated TCP connections.
- Native socket backends remain unchanged. A real Emscripten rebuild and browser runtime check remain user-side validation.


## Networking checkpoint — archive 486: remote tunnel operations documentation

- Added `doc_src/REMOTE_TUNNEL_OPERATIONS.md`, covering Local Simulator versus Remote Tunnel, who starts/stops the FLEditor client and relay service, planned client settings, relay-side configuration and policy, HELLO/HELLO_ACK/AUTH connection sequence, graceful disconnect, relay shutdown, reconnect invalidation, TCP/UDP semantics over WebSocket, security and troubleshooting.
- Added `plans/101_REMOTE_TUNNEL_OPERATIONS_AND_LIFECYCLE.md` with operational and documentation acceptance criteria. The exact relay executable, CLI flags and config schema are deliberately deferred until the relay is implemented; no guessed commands are shown.
- Updated plans 90/92, the plan index, roadmap, `doc_src/index.json`, `doc_src/FLEDITOR.md` and `doc_src/TUNNEL_GATEWAY_PROTOCOL.md`.
- Current implementation remains FLT1 codec plus FlatTunnelSession primitives (`flvm#141/#142`). No WebSocket tunnel client, relay executable, FLEditor Connect/Disconnect UI or runnable start/stop command exists yet. The local virtual simulator remains independent and works offline.

Validation for this documentation-only checkpoint: `make docs`, JSON parsing and the existing tunnel primitive tests are the required gates. No runtime/tunnel behavior is claimed as newly implemented.


## Networking checkpoint — archive 487: FLT1 operation payload schemas

- Added `flat_tunnel_messages.h/.c` with encode/decode schemas for HELLO/AUTH,
  auth results, PING/PONG, TCP open/listen/accept/data/half-close/close,
  UDP bind/bound/datagram/close, WINDOW_UPDATE and ERROR.
- Enforced exact payload lengths, channel-ID rules, ASCII/IDNA host bytes,
  host/error limits, operation-specific port/backlog rules, nonempty TCP data,
  zero-length UDP datagrams, maximum UDP payload and positive flow credit.
- Decoded values borrow input frame memory; the codec allocates no payloads and
  retains no tokens or application data.
- Added `doc_src/TUNNEL_OPERATION_MESSAGES.md`, linked it from the protocol
  guide and documentation index, and added plan 102.
- Added `flvm#151` for binary round trips and invalid-input rejection.

**Boundary:** this is a payload codec only. No WebSocket tunnel peer, native
relay executable, destination authorization, forwarding, relay CLI/config,
health endpoint or FLEditor Connect/Disconnect UI is implemented yet.


## Networking checkpoint — archive 488: WebSocket/FLT1 client adapter

- Added `FlatTunnelWsAdapter` as a transport-independent client state machine.
  The host supplies complete binary WebSocket messages and a send callback.
- Corrected the handshake contract to HELLO → HELLO_ACK → AUTH → AUTH_OK.
  New FLT1 frame type 7 (`HELLO_ACK`) carries the selected v1 version as an
  exact two-byte big-endian payload.
- The adapter stores at most 256 token bytes temporarily while waiting for
  HELLO_ACK, then clears them after AUTH send and on failure/close/destroy.
- Added automatic FLT1 PING response, one outstanding client ping with strict
  PONG nonce matching, operation dispatch only after authentication, and
  terminal error/close handling.
- Added `flvm#152`, API documentation and plan 103.

Validation: `flvm#152`, tunnel codec/session regression tests, strict C11
compile, sanitizer checks, full native build and docs are the archive gates.
No actual WebSocket transport binding or relay executable is claimed.


## Networking checkpoint — archive 489: paired FLT1 WebSocket adapters

- Added `FlatTunnelWsGateway` as the server-side counterpart to the client
  `FlatTunnelWsAdapter`. It owns a `FlatTunnelSession` per gateway peer.
- Implemented HELLO validation, HELLO_ACK response, host-supplied AUTH
  verification, AUTH_OK/AUTH_ERROR, authenticated operation dispatch and
  automatic FLT1 PING/PONG. The gateway closes the peer after a rejected AUTH.
- Added `flvm#153`: bounded in-memory queue interoperability test for successful
  and rejected authentication, heartbeat, client-to-gateway and
  gateway-to-client operations, and terminal lifecycle.
- Added `doc_src/TUNNEL_WEBSOCKET_GATEWAY.md` and plan 104; updated protocol,
  operations and adapter docs. Native and WASM source lists include the new
  gateway module.

**Not yet implemented:** actual binding to `flat_ws_transport`,
`flat_ws_event_client_browser` or accepted native WebSocket peers; real loopback
WebSocket test; relay executable/CLI/configuration; TCP/UDP forwarding;
`WINDOW_UPDATE` credit accounting; destination authorization; heartbeat
timers/reconnect; FLEditor Connect/Disconnect controls. The local virtual
network simulator and its settings are unchanged.


## Remote tunnel checkpoint — archive 490: native WebSocket bindings

- Added `FlatTunnelWsNativeClient`, which owns `flat_ws_transport` connection
  lifecycle, starts the FLT1 client adapter, drives received frames from a
  serialized poll loop, handles WebSocket PING/PONG/CLOSE separately from FLT1
  heartbeat messages, and forwards authenticated sends.
- Added `FlatTunnelWsNativePeer`, which takes ownership of an already-upgraded
  native server peer descriptor and binds it to `FlatTunnelWsGateway`.
- Both wrappers preserve the caller's callback context and enforce the
  configured maximum message size on receive.
- Added `flvm#154`, a native loopback test that uses a real WebSocket listener,
  client connection, HTTP Upgrade, FLT1 authentication and bidirectional TCP
  operation messages when libcurl has `ws`/`wss` protocol support.
- Native wrapper source is in `HTTP_SRC` and deliberately excluded from the
  WASM source list.

Validation note: the user confirmed that all 154 FLVM tests in archive 490
pass (`Passed: 154 Failed: 0 Total: 154`). In the assistant workspace, the
libcurl 8.10.1 build did not advertise `ws`/`wss`, so the libcurl-backed native
client portion reported an explicit runtime skip; the native gateway peer
nevertheless passed a real loopback WebSocket handshake, authentication and
TCP operation exchange using a small masked-frame test client.

**Still pending:** browser event-client binding, relay listener/peer manager,
destination authorization, TCP/UDP forwarding, WINDOW_UPDATE credit
accounting, reconnect/heartbeat scheduling, relay executable/CLI/configuration
and FLEditor Connect/Disconnect controls. Local Simulator remains independent.


## Remote tunnel checkpoint — archive 491: browser WebSocket binding

- Added `FlatTunnelWsBrowserClient` in `flat_tunnel_ws_browser.h/.c`. It owns
  the existing browser `FlatWsEventClient`, its runtime event subscriptions
  and the event-copy pools, while keeping the `FlatRuntime` caller-owned.
- Subscribes to socket `open`, `receive`, `close` and `error` events. Browser
  callbacks still publish into the runtime event broker; the FLT1 adapter is
  driven only by the explicit serialized `poll()` call.
- On open, sends HELLO and securely clears the bounded token copy after the
  adapter accepts it. Binary receive events feed the adapter; text events are
  rejected. Authenticated operation sends and FLT1 PING/PONG use the same
  adapter API as the native client.
- Added `flvm#155` with a deterministic fake browser transport covering
  HELLO/HELLO_ACK/AUTH/AUTH_OK, operation-independent heartbeat, close and
  resource teardown.
- Added browser binding documentation and plan 106. The source is included
  only in `Makefile.wasm` with `http=1`; native `HTTP_SRC` is unchanged.

Validation: `flvm#155` and the tunnel adapter/gateway/native/browser binding
regression subset pass in this workspace. The real Emscripten build and
actual browser WebSocket run remain pending because `emcc` is unavailable in
this environment. The user-confirmed archive 490 baseline is 154/154 FLVM.

**Still pending:** relay listener/peer manager, destination authorization,
TCP/UDP forwarding, WINDOW_UPDATE credit accounting, reconnect/heartbeat
scheduling, relay executable/CLI/configuration and FLEditor Connect/Disconnect
controls. Local Simulator remains independent.


## Remote tunnel checkpoint — archive 492: native relay peer manager

- Added `FlatTunnelWsRelay` in `flat_tunnel_ws_relay.h/.c`. It owns the native WebSocket listener and bounded peer slots, uses the transport's incremental HTTP Upgrade API, and creates one `FlatTunnelWsNativePeer`/`FlatTunnelWsGateway` per upgraded connection.
- Added configurable backlog, active-peer limit, pending-upgrade limit and maximum frame size (bounded by the FLT1 protocol maximum). Defaults are 32 backlog, 64 active peers, 16 pending upgrades and 1 MiB frame capacity.
- Assigned monotonic nonzero peer IDs and routed AUTH verification, operation messages, errors and close notifications through callbacks carrying the peer ID. Added send, close, stats, stop and destroy APIs.
- `poll()` accepts at most one connection, advances all pending upgrades, and uses `FlatWsServerFrameReader` to preserve partial RFC 6455 headers, masks, payloads and fragmented messages across polls. It processes at most eight events per peer per call. Incomplete HTTP upgrades do not block other peers.
- The loopback test also sends a single WebSocket binary frame across multiple TCP writes with a relay poll between each segment, proving that packet boundaries do not become message boundaries.
- Added `flvm#156`: two simultaneous real loopback WebSocket clients authenticate and remain isolated, operation messages are dispatched with peer identity, an over-capacity connection is rejected, and close/stop release all peer slots.
- Added `doc_src/TUNNEL_WEBSOCKET_RELAY.md` and plan 107; updated native binding docs, documentation index, roadmap and implementation status. Relay source is native-only and remains outside `Makefile.wasm`.

**Validation boundary:** this is a native in-process relay host component, not yet a standalone service. It has no destination authorization policy, TCP/UDP forwarding, flow-credit accounting, reconnect scheduler, CLI/configuration or FLEditor Connect/Disconnect controls. Archive 493 adds bounded nonblocking application outbound queues and retryable backpressure. The local simulator remains independent.


## Remote Tunnel relay outbound queues — archive 493

- Added configurable per-peer byte/frame limits and an aggregate relay byte limit.
- Added FIFO WebSocket frame queues with owned buffers and partial-write offsets.
- Relay flushes through the existing nonblocking raw-send primitive; descriptors are never switched to blocking mode.
- Per-peer write budget is 256 KiB and at most 16 completed frames per poll.
- `flat_tunnel_ws_relay_send()` returns `-2` on bounded-queue saturation and preserves peer authentication for retry.
- WebSocket PONG/CLOSE replies share the outbound queue; CLOSE teardown waits for flush.
- Stats expose queued bytes, queued frames and backpressure events.
- `flvm#156` now verifies aggregate/per-peer queue saturation, retry after drain and zeroed queue accounting.

## Remote Tunnel checkpoint — archive 494: destination authorization

- Added `FlatTunnelDestinationPolicy` with owned exact hostname rules, inclusive port ranges and explicit private/loopback/link-local exceptions.
- Hostname matching is case-insensitive, strips one trailing dot and does not support wildcard/suffix matching. Empty allowlists deny by default.
- Added IPv4/IPv6 classification for public, RFC1918, ULA, loopback, link-local, unspecified, multicast, documentation/reserved and IPv4-mapped IPv6 addresses.
- Added `authorize_tcp_open` to the native relay callbacks. It runs after FLT1 AUTH and before host operation dispatch; denied opens receive a `TCP_OPENED` error response.
- Added `flvm#157`; extended `flvm#156` with an authenticated peer denial test while preserving normal dispatch on another peer.

**Security boundary:** the policy module does not resolve DNS or open sockets. The host must check every DNS result and connect to the exact checked numeric address to prevent DNS rebinding. Async DNS, pinned nonblocking TCP connect and stream forwarding remain next. The optional callback preserves API compatibility, but production relay configuration must install a deny-by-default gate. Local Simulator remains independent.


## Remote Tunnel checkpoint — archive 495: bounded asynchronous DNS resolver

- Added `FlatTunnelResolver` (`flat_tunnel_resolver.h/.c`) with 1–4 native workers, a bounded queue and a cap over queued, active and completed-but-unpolled requests.
- `submit()` checks hostname and port policy before queueing. DNS uses `getaddrinfo(AF_UNSPEC, SOCK_STREAM, IPPROTO_TCP)` on workers, not on the relay poll caller.
- IPv4/IPv6 answers are normalized and deduplicated. Every returned address is checked; if any answer is disallowed, the entire answer is rejected to avoid accepting mixed public/private DNS responses.
- Completions are delivered only from caller-thread `poll()`. Request IDs are monotonic; cancellation is best effort; deadlines are reported after resolver completion. Native `getaddrinfo()` is not interruptible, so destroy joins workers and can wait for the OS resolver.
- Added `flvm#158` for localhost DNS, pre-queue policy denial, returned numeric-address validation and cancellation.
- Added FLEditor paired TCP server/client project `docs/fleditor_site/examples/tcp_server_client/{main,server,client}.fl`. The example is browser-runnable against the in-memory virtual network; it is not an OS listener or Remote Tunnel client/relay. Updated manifest and examples README.
- Added `doc_src/TUNNEL_DNS_RESOLVER.md` and plan 110. Resolver is native-only and excluded from WASM.

**Still pending:** wire resolver completions into relay TCP_OPEN handling, connect to the exact checked numeric address with nonblocking TCP, implement bidirectional TCP forwarding/half-close/quotas, UDP forwarding, WINDOW_UPDATE, relay executable/config/CLI and FLEditor Remote Tunnel Connect/Disconnect. Local Simulator remains independent.


## Remote Tunnel checkpoint — archive 496: pinned nonblocking TCP connector

- Added `FlatTunnelConnector` (`flat_tunnel_connector.h/.c`) as a native-only connect primitive. It accepts only `FLAT_TUNNEL_RESOLVE_OK` numeric results and has no hostname/DNS API.
- The connector borrows the destination policy and independently rechecks every candidate address and port before opening any socket; this protects against fabricated or stale resolver result structures.
- Candidates are attempted in resolver order using nonblocking TCP connect. `FlatIoReactor` reports write/error/hangup readiness; `SO_ERROR` and `getpeername()` confirm the handshake. Failed candidates are closed before failover.
- A single monotonic deadline covers the entire candidate sequence. The single-use lifecycle supports cancel/destroy and `take_socket()` ownership transfer.
- Added `flvm#159` for real loopback failover (`127.0.0.2` refused, `127.0.0.1` accepted), remote endpoint identity, ownership transfer, failed resolver status and forged private-address rejection.
- Added `doc_src/TUNNEL_PINNED_CONNECTOR.md` and plan 111; updated resolver docs, documentation index, roadmap and implementation status. Connector is included in native `HTTP_SRC` and not in the WASM source graph.

**Still pending:** integrate resolver completion and connector lifecycle into authenticated relay `TCP_OPEN`; then add bounded bidirectional TCP forwarding, partial writes, half-close, channel cleanup and per-channel/aggregate quotas. UDP forwarding, WINDOW_UPDATE, relay executable/config/CLI and FLEditor Remote Tunnel Connect/Disconnect remain future work. Local Simulator remains independent.


## FLEditor paired TCP example correction — archive 498

- Fixed `tcp_server_client/client.fl`: the in-memory virtual TCP adapter publishes the client's `open` event synchronously inside `sockets.tcpConnect()`, before the call returns. The previous example subscribed to `open` afterward and therefore missed it, so it never sent the request.
- The client now installs receive/error subscriptions and queues its first request immediately after `tcpConnect()` returns. Removed the impossible late `open` subscription.
- Added startup progress output, updated the examples documentation and strengthened `examples_smoke.mjs` to prevent reintroducing the late-open subscription.
- Validation: `bin/run_tests 'flvm[148-159]' -v -e` passed 12/12; `make docs`, `make fleditor-smoke`, `make fleditor-examples-smoke` (35 files), and `make -j2 all` passed.
- Browser WASM execution was not performed because Emscripten (`emcc`) is unavailable in this environment.


## FLEditor execution cancellation — archive 499

- Run control changes to Stop while a program is active; it remains actionable during Asyncify scheduler yields.
- `flat_wasm_request_cancel()` accepts requests only while a run is active. The scheduled runtime observes the request between quanta and escalates to `FLAT_RUNTIME_SHUTDOWN_CANCEL`, so the root task, child tasks and event subscriptions are cleaned up through the existing scheduler lifecycle.
- Pending terminal input is woken with `FLAT_IO_PANIC_CANCEL`; terminal completion reports `stopped by user`.
- The UI returns to Run/idle only after the WASM run and runtime cleanup return.
- Validation: `bin/run_tests flvm[38-46]` 9/9; `make -j2 all`; `make docs`; `make fleditor-smoke`; `make fleditor-examples-smoke`; `node --check docs/fleditor_site/js/fleditor.js`.

**Limitation:** cooperative Stop cannot preempt a synchronous native/WASM function that does not yield to the browser. Emscripten build and live browser testing were not available (`emcc` absent).


## FLEditor WASM tasks and Stop follow-up — archive 500

- Confirmed `task.spawnFor` is cooperative event subscription/handler scheduling in the browser WASM runtime; no pthreads are created by this API.
- Added scheduled-run teardown of idle event subscriptions after handler tasks have drained or been cancelled. A non-idle subscription now produces a specific cleanup diagnostic.
- Fixed `tcp_server_client` imported `#start` and `#stop` blocks to `return` to their caller; `OK` had prematurely terminated the root task and left the editor waiting on event subscriptions.
- Added progress markers, cleanup defaults/order and FLEditor smoke assertions.
- Exact imported TCP project compiled and passed through the native runtime with the in-memory virtual TCP bridge, including successful runtime teardown.
- Browser WASM build and interactive Stop validation remain unverified because `emcc` is unavailable.

## Remote Tunnel checkpoint — archive 501: TCP_OPEN orchestration

- Added `FlatTunnelTcpOpenManager` (`flat_tunnel_tcp_open.h/.c`) as the orchestration layer between authenticated relay TCP_OPEN callbacks, bounded asynchronous DNS and the pinned nonblocking connector.
- Checks hostname/port policy before submission; resolver completion and result callbacks run on the caller/event-loop thread. Connector receives only numeric results and the remaining portion of the original end-to-end DNS+connect deadline.
- Maintains a bounded `(peer_id, channel_id)` registry, rejects duplicate pending/open channel IDs, suppresses late DNS completion after cancellation and supports explicit channel close, peer disconnect and manager teardown.
- Successful socket descriptor ownership transfers to the host callback; the manager retains channel identity and calls `on_channel_close` so the host can close its descriptor during teardown.
- Added `flvm#160` using `localhost` and a real loopback listener; validates asynchronous resolve/connect, duplicate rejection, socket transfer, channel cleanup and peer-close cancellation.
- Validation: `bin/run_tests 'flvm[157-160]' -v -e` 4/4; strict ASan+UBSan+leak harness for #160; `make -j2 all` passed.

**Integration boundary:** this is the reusable orchestration seam for the relay host; the existing `FlatTunnelWsRelay` API is not yet automatically wrapped by it. The host must wire TCP_OPEN, TCP_CLOSE, peer-close and result callbacks as documented in `TUNNEL_TCP_OPEN_MANAGER.md`. TCP_DATA forwarding, partial writes, half-close and quotas remain next. Native-only; local FLEditor virtual sockets are unaffected.


## Remote Tunnel checkpoint — archive 502: TCP forwarding primitive

- Implemented native-only `FlatTunnelTcpForwarder` with bounded per-direction queues, aggregate byte accounting, per-poll I/O budgets and nonblocking partial socket writes.
- Added callback backpressure semantics: peer transport callback return `1` retains bytes for retry; return `0` consumes the chunk; negative is fatal.
- Implemented peer-write half-close propagation after drain and remote EOF propagation after peer queue drain; normal close requires both directions shut down and queues empty.
- Explicit channel close and peer disconnect release both queues and the owned destination descriptor.
- Added `flvm#161` loopback integration harness.

**Not yet integrated:** the relay host still needs to route protocol messages and callbacks to this forwarder. No WINDOW_UPDATE/credit protocol or UDP forwarding in this stage.

## Remote Tunnel checkpoint — archive 503: TCP bridge composition

- Added `FlatTunnelTcpBridge` as the event-loop adapter composing `FlatTunnelTcpOpenManager` and `FlatTunnelTcpForwarder`.
- Routes authenticated TCP_OPEN, TCP_DATA, TCP_SHUTDOWN_WRITE, TCP_CLOSE and peer-close events; owns connected destination sockets after successful attach.
- Emits protocol-valid TCP_OPENED responses (success includes the numeric destination port; failures have nonzero status and zero port).
- Preserves bounded backpressure: inbound `TCP_DATA` returns `-2` when the bridge cannot accept it; outbound data remains queued when the host callback returns `1`.
- Added `flvm#162` loopback integration coverage for DNS/open, bidirectional payloads, half-close and cleanup.

**Remaining integration:** the concrete `FlatTunnelWsRelay` host must instantiate the bridge and route its callbacks. The bridge is a tested composition layer, not yet a complete production relay. Listener/accept, WINDOW_UPDATE, UDP and executable/config/CLI remain future work.


## Remote Tunnel checkpoint — archive 504: WebSocket relay TCP bridge integration

- `FlatTunnelWsRelay` now accepts a borrowed `FlatTunnelTcpBridge` via attach/detach APIs. It routes authenticated TCP operations, drives bridge polling, forwards peer-close cleanup and reports TCP channel/buffer stats.
- Added `flat_tunnel_ws_relay_tcp_bridge_send()` as the bridge callback adapter. The bridge normalizes relay queue `-2` into forwarder retry code `1` for destination-to-peer data and shutdown notifications, preserving queued bytes on outbound backpressure.
- Fixed a wire-boundary bug in `FlatTunnelTcpOpenManager`: FLT1 hostnames are length-delimited, not NUL-terminated; submit now copies the validated bounded host bytes into a local NUL-terminated buffer before asynchronous DNS resolution.
- Extended `flvm#156` to authenticate a real WebSocket peer, open a localhost TCP channel through the attached bridge, transfer `ping` to a real loopback listener, return `pong` over TCP_DATA, and verify bridge counters return to zero after close.
- Inbound TCP_DATA saturation cannot be replayed through the current void gateway callback. The relay explicitly closes the affected channel rather than silently dropping the frame. A reserved control queue and explicit inbound replay/credit mechanism remain future work.

**Ownership:** the relay borrows the bridge. The host must detach before destroying the bridge; detach closes channels belonging to active peers. The bridge and destination policy must outlive the attachment.

## Remote Tunnel checkpoint — archive 505

- [x] Reserve bounded WebSocket outbound queue headroom for FLT1 control frames so bulk TCP_DATA cannot starve lifecycle operations.
- [x] Expose control queue occupancy and configurable reserve limits.
- [ ] Add gateway-level inbound pause/resume or replay contract; current full-frame receive callback cannot safely defer a consumed TCP_DATA frame.
- [ ] Add WINDOW_UPDATE protocol flow control after inbound backpressure semantics are implemented.


## Remote Tunnel checkpoint — archive 507: TCP WINDOW_UPDATE flow control

- Added `window_bytes` to `FlatTunnelTcpForwardConfig`; zero preserves legacy unlimited-credit behavior, while a positive per-channel window is bounded by the channel queue capacity.
- Enforced destination-to-peer send credit: destination reads account for already queued bytes, and credit is consumed only after the relay callback accepts TCP_DATA. Retryable outbound backpressure retains both data and credit.
- Enforced peer-to-destination receive credit: incoming TCP_DATA beyond the granted window is rejected; the bridge sends initial credit after TCP_OPENED and replenishes it only after bytes have been written to the destination socket.
- Added `flat_tunnel_tcp_forward_add_peer_credit()` and required `send_window_update` callback when flow control is enabled. Rejects zero, unknown-channel and over-window grants.
- Updated `flvm#161` and `flvm#162` to cover credit exhaustion, overflow, replenishment, callback retry and initial bridge credit.
- Updated TCP forwarder/bridge/relay docs, remote tunnel operations guide, plan 117, roadmap index and generated documentation.
- Validation: `make -j2 all`; `flvm[141-162]` 22/22; all `flvm` 162/162 was attempted but the grouped runner exceeded the 300-second execution limit at test #57; focused forwarder and bridge ASan+UBSan+leak checks passed; `make docs`; `make fleditor-smoke`; `make fleditor-examples-smoke` (35 examples).

**Boundary:** per-channel TCP byte credit is implemented. Session-aggregate credit, UDP flow control, TCP listener/accept channels, standalone relay service/config/CLI and FLEditor Remote Tunnel Connect/Disconnect remain separate work.


## Remote Tunnel checkpoint — archive 508: session-aggregate TCP flow control

- Added `session_window_bytes` to `FlatTunnelTcpForwardConfig`; zero disables aggregate accounting, while a positive value enables one bounded credit ledger per peer session.
- `WINDOW_UPDATE` with `channel_id=0` now grants aggregate session credit; nonzero IDs continue to grant per-channel credit.
- Destination reads require both channel and session credit, and accepted outbound bytes consume both.
- Peer-to-destination data consumes both receive ledgers; successful destination writes replenish both. Queued bytes discarded on channel close are returned to a still-active peer session when possible.
- The bridge advertises session credit once after the first successful `TCP_OPENED`, then advertises each channel window. The WebSocket relay now dispatches authenticated `WINDOW_UPDATE` frames into the attached bridge, including `channel_id=0`.
- Validation is recorded in Plan 118 and tests `flvm#161`/`flvm#162`.


## Remote Tunnel checkpoint — archive 509: TCP listener / accepted channels

- Added bounded native `FlatTunnelTcpListenerManager` for authenticated `TCP_LISTEN` / `TCP_STOP_LISTENER`, ephemeral port reporting, nonblocking accept polling, peer teardown and accepted-channel quotas.
- Integrated listener operations into `FlatTunnelTcpBridge`. Accepted sockets attach to the same TCP forwarder as outbound `TCP_OPEN` channels, inheriting bounded bidirectional queues and the existing per-channel/session flow-control implementation.
- Added relay `authorize_tcp_listen`, deny-by-default. The relay rejects listener requests unless the host explicitly authorizes the bind address and port.
- Reserved high-bit channel IDs (`0x80000000..0xfffffffe`) for relay-assigned accepted channels; client-created TCP_OPEN/TCP_LISTEN/UDP_BIND requests using this range are rejected by the gateway.
- Added `flvm#163` for a real loopback listener/accept lifecycle and extended `flvm#156` to exercise authorization and TCP_ACCEPTED over a real authenticated WebSocket relay.
- Added plan 119 and TCP listener documentation.

**Validation:** `make -j2 all`; `bin/run_tests 'flvm[141-163]' -v -e` (23/23 PASS).

**Boundary:** native TCP listener/accept is now integrated into the relay bridge, but a standalone relay executable/config/CLI, UDP forwarding, and FLEditor Remote Tunnel Connect/Disconnect controls remain future work. Remote listener exposure requires a host-supplied strict `authorize_tcp_listen` callback.


## FLEditor persistent Remote Tunnel client — archive 517

- Added a dedicated persistent `FlatRuntime` owner for the FLEditor Remote Tunnel client. It is not the one-shot runtime used for FlatL program execution and does not share lifecycle ownership with the local virtual network simulator.
- Added WASM exports `flat_wasm_tunnel_connect`, `flat_wasm_tunnel_poll`, `flat_wasm_tunnel_disconnect` and `flat_wasm_tunnel_status_json`. The host allocates a socket source ID, starts `FlatTunnelWsBrowserClient`, polls bounded browser socket events, and destroys the client before its runtime.
- Connected Settings → Networking buttons to the native FLT1 adapter. UI state advances through connecting, handshaking, authenticating and connected; Connected requires a valid AUTH_OK. Disconnect tears down the dedicated runtime.
- Added live state, authenticated flag, received application-message count and PONG count. Bearer token remains in tab session storage and temporary WASM bytes are zeroed/freed after handoff.
- Limited the frame-size preference to the FLT1 protocol maximum (16-byte header + 1 MiB payload).
- Updated Remote Tunnel operations documentation and added Plan 126.
- Validation: `make fleditor-networking-smoke`; `make fleditor-theme-smoke`; `make fleditor-smoke`; `make fleditor-examples-smoke` (35 examples); `bin/run_tests 'flvm[155]' -v -e` (1/1); `bin/run_tests 'flvm[157-169]' -v -e` (13/13); `make -j2 all`; `make docs` (81 sections); C syntax-only compile of `src/fleditor_wasm/flat_wasm.c` with WASM/WebSocket feature macros. The combined #155–169 selection also attempted #156, but its source file `test/cases/flvm/156_tunnel_ws_relay_manager/tunnel_ws_relay_test.c` is absent from the input archive; #156 was not counted as passed.

**Unverified:** Emscripten WASM build and browser-to-live-relay integration could not run because `emcc` is not installed. This stage establishes/authenticates the FLT1 control connection only; local virtual TCP/UDP forwarding through tunnel channels, automatic reconnect and heartbeat scheduling remain future work.

## Archive 520 — FLEditor Remote TCP runtime peer contract

The runtime virtual TCP adapter now supports optional external peers without
changing the FlatL socket API. A route callback can select local VirtualNet,
external transport, or rejection. External connects are asynchronous and
publish the usual `open` event only after completion. Send, half-close, close,
receive/EOF and receive-queue backpressure have explicit provider callbacks.
`flvm#170` validates the contract with a deterministic transport double,
including exact-frame retry after a WAIT subscriber consumes queued data.

The actual FLEditor browser FLT1 mapping and runtime application of persisted
Host/Port/default/fallback rules remain the next stage. Local Virtual Network
behavior remains unchanged when no external provider is installed.

## Archive 529 — Remote Tunnel native/WASM integration suite split

- Standardized both integration suites on category `integ_nat` (native host
  commands execute the integration test harness).
- Kept `remote_tunnel` as the native relay/protocol/OS TCP integration suite;
  its two cases now use `categ = "integ_nat"`.
- Added `remote_tunnel_wasm` / `integ_nat`, which loads the actual FLEditor
  Emscripten module in Node.js, configures the same exported TCP route APIs
  used by FLEditor settings, connects through the compiled browser WebSocket
  adapter, runs the existing FlatL Remote TCP echo example and verifies the
  echoed payload through the real relay.
- The WASM runner starts and cleans up an isolated loopback relay, TCP echo
  server and temporary relay configuration. It does not use Playwright,
  Chromium, npm packages or a duplicate JavaScript FLT1 implementation.
- Added `make test-remote-tunnel-wasm`, updated `make test-remote-tunnel`,
  setup documentation and plan 132.
- Validation: `bin/run_tests remote_tunnel --categ=integ_nat -v -e` passed
  2/2; `remote_tunnel_wasm` is discovered as one case; both runners pass
  `node --check`; Makefile dry-run passes.
- **Not validated here:** actual WASM execution. This environment has no
  `emcc` and the archive does not contain generated `flatl.wasm`; the WASM
  suite intentionally fails with a build hint if that artifact is missing.


## Archive 536 — Remote Tunnel UDP functional stress

- Added `flvm#174` and `make test-tunnel-runtime-udp-stress`: eight simultaneous UDP sockets exchange 512 ordered datagrams per direction over distinct FLT1 channels. Payloads verify socket identity, sequence and integrity; receive queues are checked independently after an interleaved burst.
- The test also closes alternating sockets under load, verifies the remaining sockets continue sending, and then closes all channels. It is deterministic and does not use timing or performance thresholds.
- Added Plan 136. UDP throughput/latency benchmarks, soak testing and multi-channel transport reconnection remain separate follow-up work.
- Validation: direct Make target PASS; `bin/run_tests 'flvm[174]' -v -e` PASS; the same test repeated 10 times PASS (10/10).


## Archive 537 — Remote Tunnel UDP reconnection lifecycle

- Added `flat_tunnel_runtime_udp_client_restart()`. A transport failure invalidates all current UDP channels and pending datagrams; restart is allowed only after cleanup is complete. Virtual UDP sockets remain available and lazily bind fresh, monotonically increasing FLT1 channel IDs after the next authenticated session.
- FLEditor now restarts the UDP client from the authenticated `on_ready` callback, alongside the existing TCP session restart.
- Added `flvm#175`: verifies fail-closed behavior while disconnected, fresh channel IDs after restart, stale old-session frame rejection, and continued use of surviving virtual sockets.
- Added Plan 137. Full browser/WebSocket reconnect E2E and performance benchmarks remain follow-up work; this stage validates the native client lifecycle and the FLEditor reconnect hook, not relay reconnect timing end-to-end.
- Validation: `make test-tunnel-runtime-udp-reconnect TEST_BIN=/tmp/udp_reconnect_test` PASS; `bin/run_tests flvm[175] -v -e` PASS.


## Archive 538 — Remote Tunnel UDP performance baseline

- Added `perf#32` for the native `FlatTunnelRuntimeUdpClient` steady-state outbound path. It measures 1, 2, 4 and 8 simultaneous virtual UDP sockets with 16-, 256- and 1200-byte payloads; each point sends 1,000 datagrams per socket and averages three rounds.
- The timed region excludes runtime/socket/channel setup and uses a deterministic transport callback. Output includes average milliseconds, datagrams/second and MiB/second. No machine-dependent thresholds are enforced.
- Added `test/bench/udp_tunnel_perf.sh`, the Makefile target `test-tunnel-runtime-udp-perf`, test case `perf#32`, and documentation of scope/limitations. This is a native adapter microbenchmark, not an end-to-end relay/WASM benchmark.
- Validation in the build environment: direct benchmark target PASS; `bin/run_tests perf[32] --categ=perf -v -e` PASS (1/1). A full project rebuild and full `perf` category were not run here.


## Archive 539 — Remote Tunnel UDP E2E performance instrumentation

- Extended the existing production WASM UDP E2E runner with an opt-in benchmark mode. It repeats the actual FlatL UDP echo program five times and reports min/median/max wall-clock execution time.
- Added `perf#33` and `test/bench/udp_tunnel_e2e_perf.sh`, running both one-socket and two-socket scenarios through the real FLEditor WASM module, JavaScript bridge, WebSocket, FLT1 relay and loopback UDP echo server.
- This is an end-to-end latency smoke baseline, not a network throughput benchmark: timings include FlatL task/program lifecycle and loopback transport overhead. It has no machine-dependent thresholds. Native adapter throughput remains measured separately by `perf#32`.
- Validation in this environment: `node --check` PASS; execution requires the generated `docs/fleditor_site/wasm/flatl.js` and `flatl.wasm`, which are not bundled in the source archive. Run `bin/run_tests perf[33] --categ=perf -v -e` after `make fleditor-wasm`.


## Archive 540 — Sync Module Architecture

- Audited the existing scheduler, native worker pool, task lifecycle, Channel transaction model, VCX ownership and native-module worker capability rules before starting public synchronization primitives.
- Confirmed the runtime is hybrid: cooperative scheduling interleaves VM quanta on one thread; the optional native worker pool can execute different task VMs simultaneously on OS worker threads. FLEditor WASM remains cooperative and does not create pthreads or Web Workers.
- Confirmed `task.spawn()` creates a fresh VM and private VCX with deep-copied arguments. VCX IDs are VM-local and are not shared-memory handles. Cross-task mutable state must use explicit runtime-owned resources such as Channel.
- Added Plan 140 defining the runtime-local handle model, scheduler-aware waits, task terminal cleanup, mutex ownership/poison/recovery, WaitGroup zero/Add contract, and deferred Once/Atomic/RWLock/Barrier designs.
- No runtime implementation or FlatL public API changed in this architecture checkpoint. Public mutex is the first implementation target; the in-process message queue remains a separate design track.
- Validation: `make docs` PASS (83 sections); `flvm[39]` PASS (Channel mutex concurrency); `flvm[40]` PASS (request-only cancellation); `flvm[42-44]` PASS (native worker concurrency, contended Channel transactions, wait-graph cancellation); `perf#33` PASS 1/1 using the production WASM module, JavaScript bridge, WebSocket, FLT1 relay and UDP echo server after combining the two supplied snapshots. One-socket samples: min 1.816 ms, median 2.011 ms, max 20.147 ms. Two-socket multiplex samples: min 2.507 ms, median 3.017 ms, max 23.539 ms.


## Archive 541 — Sync phased API and implementation plan

- Added Plan 141 as the authoritative user-facing Sync implementation plan.
- Phase I is staged as 541 `mx` Mutex, 542 `nl` Named Locks, 543 `rl`
  namespace+keys Resource Locks, 544 `wg` task-ID WaitGroup, 545 `oc` Once,
  546 `at` Atomic, 547 cross-primitive lifecycle integration and 548 stress /
  sanitizer / portability validation.
- WaitGroup registers actual task IDs with `wgAdd`, seals registration with
  `wgClose`, and waits for every registered task to become terminal with
  `wgWait`; there is no initial public `wgDone` counter API.
- Resource Locks use `(namespace, key)` identity and all-or-nothing multi-key
  acquisition. Partial unlock is supported.
- Phase II explicitly defers Read/Write Lock (`rw`) and Barrier (`br`).
- This archive is a planning/documentation checkpoint only. No public Sync
  runtime primitive is implemented and no new behavior is claimed as tested.


## Archive 542 — Scheduler-aware Mutex implementation

- Implemented the first public `sync` native module primitive: `mxCreate`,
  `mxLock`, `mxUnlock`, and `mxClose`. Added `mxState` and `mxRecover` to make
  owner-death poison handling explicit and safe.
- Mutex handles are runtime-owned exact numeric IDs. Task ownership, FIFO
  waiter queues, direct no-barging handoff, retry of the blocked native
  instruction, and wait-cycle detection are integrated with the existing
  scheduler and native worker pool. Contended calls suspend FlatL tasks rather
  than blocking OS worker threads.
- Added direct-spawn-argument lifetime references for Mutex handles. Close is
  rejected while locked, while waiters exist, or while another task retains a
  reference. Task terminal cleanup removes waiters and poisons mutexes whose
  owners terminate without unlocking.
- Added explicit poison recovery: a subsequent owner observes `POISONED`,
  repairs protected data, calls `mxRecover`, and unlocks to restore `UNLOCKED`.
  Both owner failure and owner cancellation are covered by `sync#001`.
- Added `sync#001` for cooperative FIFO handoff, native worker contention,
  poison recovery after owner failure/cancellation, non-owner unlock, recursive
  lock, close/reference lifetime, wait-cycle rejection, queued-waiter
  cancellation, one-shot adapter cleanup, and execution of the FLEditor Mutex
  example. Added `doc_src/natives/sync.md`, Plan 142, and the example itself.
- Validation: `make -j2` PASS; `make docs` PASS (83 sections);
  `bin/run_tests 'sync[1]' -v -e` PASS 1/1 and 20 consecutive runner
  invocations PASS; `bin/run_tests 'flvm[22-29,39-44,101] + sync[1]' -v -e` PASS
  16/16. An ASan/UBSan rebuild exceeded the available command limit before
  producing a test binary; no sanitizer pass is claimed. TSAN and actual
  Emscripten linking remain open.
- **Not validated here:** Emscripten/WASM rebuild; `emcc` is unavailable in
  this environment. `Makefile.wasm` has been updated to include `mod_sync.c`;
  the prebuilt `flatl.js`/`flatl.wasm` remain from the previous snapshot and do
  not yet contain `sync`.


## Archive 543 — Runtime-wide Named Locks implementation

- Implemented `sync.nlLock(name)`, `sync.nlTryLock(name)` and
  `sync.nlUnlock(name)` using a runtime-owned name registry. Names are
  non-empty strings up to 255 UTF-8 bytes, compared exactly and
  case-sensitively; no explicit create/close operation is exposed.
- Named Lock ownership belongs to FlatL task IDs. Contention uses the existing
  scheduler wait graph, FIFO waiter queues, direct no-barging handoff and VM
  native-instruction retry. Worker threads are not blocked while tasks wait.
- Added non-owner and recursive-acquisition rejection, try-lock false-on-busy,
  independent-name behavior, owner terminal cleanup, waiter cancellation
  cleanup, deadlock cycle detection and idle registry-entry reclamation.
- Added `sync#002`, `doc_src/natives/sync.md` Named Locks documentation, the
  Task Runtime Model archive entry, Plan 143 and the FLEditor example
  `task_channel/named_lock.fl`.
- Initial API has no timeout argument; timed acquisition is deferred. Named
  Locks do not poison after owner death because they cannot infer application
  data consistency.
- Validation is recorded in Plan 143 and the Archive 543 roadmap checkpoint.


## Archive 544 — Runtime-owned Resource Locks

- Implemented `sync.rlCreate`, `sync.rlLock`, `sync.rlTryLock`,
  `sync.rlUnlock` and `sync.rlClose` using runtime-owned numeric handles.
  Resource identity is `(namespace, typed key)`; finite numeric keys and
  non-empty string keys are supported, numeric/string identity is preserved,
  and duplicate keys are rejected.
- Multi-key acquisition and try-acquisition are all-or-nothing. Partial unlock
  is supported, but every key in an unlock request must be owned by the caller
  before any key is released.
- Added conflict-aware FIFO: overlapping requests preserve FIFO/no-barging,
  while disjoint requests may progress around a blocked waiter. Wait graph
  dependencies include all current owners for a multi-key request.
- Added runtime handle references, close validation, direct spawn argument
  transfer, waiter/owner terminal cleanup, cancellation handoff and worker-pool
  contention. Resource Locks do not poison after owner death.
- Added `sync#003`, `doc_src/natives/sync.md` Resource Locks documentation,
  Plan 144 and the FLEditor example `task_channel/resource_lock.fl`.
- Validation: `make -j2` PASS; `make docs` PASS (83 sections);
  `sync#003` PASS plus five consecutive reruns (5/5);
  `sync[1-3]` PASS; broader focused regression
  `flvm[22-29,39-44,101] + sync[1-3]` PASS (18/18). `sync#003`
  covers cooperative/four-worker contention, all-or-nothing sets, namespace
  and key-type isolation, partial unlock, duplicate rejection, non-owner
  unlock, close/reference lifetime, deadlock, FAIL/CANCEL cleanup, one-shot
  runtime cleanup and the FLEditor example.
- ASan/UBSan and TSAN were not run. Actual Emscripten/WASM rebuild and browser
  execution remain open because `emcc` is unavailable in this environment.


## Archive 545 — Resource Lock probes and PANIC taxonomy

- Extended the Resource Lock API with `sync.rlIsLocked(lockId, namespace, key)`
  and `sync.rlHasLock(lockId, namespace, key)`. Both return instantaneous BOOL
  snapshots without acquiring, reserving or waiting for the resource.
- Refined runtime failure codes and native diagnostics so invalid handles,
  namespaces, key lists/keys, duplicate keys, recursive acquisition, non-owner
  unlock, busy/referenced close, deadlock and Channel-transaction wait rejection
  have distinct PANIC identifiers.
- Kept `rlUnlock` atomic: the complete key list is validated before any owned
  key is released. The tests now assert exact PANIC diagnostics for non-owner
  unlock, duplicate keys, recursive lock, deadlock, close-busy,
  close-referenced and Channel-transaction wait rejection cases.
- Extended `sync#003` to test `rlIsLocked`/`rlHasLock` before acquisition, while
  held by the caller, while held by another task, and after release.
- Updated `doc_src/natives/sync.md`, Plan 144 and Plan 141.
- Validation: `make -j2` PASS; `make docs` PASS (84 sections); `sync[3]` PASS
  with five consecutive reruns before the final Channel-guard addition, then
  PASS again after that addition; `sync[1-3]` PASS; the broader focused
  regression `flvm[22-29,39-44,101] + sync[1-3]` PASS (18/18).
- All 178 default FLVM cases passed when run in bounded segments
  (`1-54`, `55`, `56-80`, `81-120`, `121-155`, `156-178`). A single monolithic
  `bin/run_tests flvm` invocation exceeded the environment timeout, so the
  full suite was completed as segmented runs instead.
- ASan/UBSan, TSAN and Emscripten/WASM validation remain open.


## Archive 546 — Dedicated synchronization test suite

- Moved the existing Mutex, Named Lock and Resource Lock integration tests out
  of `test/cases/flvm/` into `test/cases/sync/` as `001_mutex`,
  `002_named_lock` and `003_resource_lock`. Their suite IDs are now 1–3 under
  `sync`, with no change to the tested runtime behavior.
- Updated the three `case.toml` suite declarations and IDs, all test source
  paths in the cases and Makefile native helper targets, the test README,
  `doc_src/natives/sync.md`, Task Runtime Model references, implementation
  plans and roadmap.
- Added a dedicated synchronization-suite section with documented commands:
  `bin/run_tests sync -v` and `bin/run_tests 'sync[1-3]' -v -e`.
- Validation: `make docs` PASS (84 sections); `sync[1-3]` PASS (3/3);
  all 175 current `flvm` cases PASS in bounded segments (`1-35`, `36-70`,
  `71-105`, `106-140`, `141-175`). The first `71-105` run exposed a missing
  executable bit in the extracted shell-script snapshot; after restoring
  script permissions, that segment passed. The first `141-175` run exposed
  the same archive permission issue for the relay binary and its example
  config; after restoring their intended permissions, the full segment
  passed. The monolithic `flvm` invocation exceeded the environment timeout,
  so the complete suite was validated in bounded segments.
- No WaitGroup implementation is included in this archive. Step 4
  (`sync.wg*`) is the next implementation stage, planned for Archive 547.


## Archive 547 — Sync WaitGroup (`wg`)

- Implemented `sync.wgCreate()`, `sync.wgAdd(waitGroupId, taskIdsList)`,
  `sync.wgClose(waitGroupId)` and scheduler-aware `sync.wgWait(waitGroupId)`.
- Registration is task-ID based and atomic per Add call. Unknown IDs and
  duplicate registration within/across Add calls are rejected. Already
  terminal tasks are recorded immediately. Close seals registration.
- Wait requires a closed group, supports multiple simultaneous waiters, and
  wakes all of them only when every registered task is terminal. It rejects
  self-membership, wait-graph cycles and waits while a Channel transaction is
  open. Waiter cancellation removes its queue entry.
- `wgWait` returns `{total, completed, failed, cancelled, panicked}`.
  `failed` includes PANIC and `panicked` is its subset. Per-task diagnostics
  remain available through `task.result(taskId)` while the task record exists.
  The group is reclaimed after the final concurrent waiter returns; a
  completed group never waited remains until runtime teardown.
- Added `sync#004`, source/FLEditor examples and a native runtime helper.
  Focused coverage includes atomic rollback, invalid IDs, duplicate IDs,
  repeated Close, self-wait and Channel-transaction rejection, task
  success/FAIL/PANIC/CANCEL, terminal-before-Add, empty groups, multiple
  waiters, waiter cancellation, cooperative scheduling and native worker-pool
  scheduling.
- Validation: `make -j2` PASS; `make docs` PASS; `sync[4]` PASS.
- Full `sync` and FLVM suites are intentionally left to the user.
- Next: Step 5 Once (`oc`), planned for Archive 548.


## Archive 548 — Sync Once (`oc`)

- Implemented `sync.ocCreate()`, `sync.ocRun(onceId, #initializer)` and
  `sync.ocClose(onceId)` as runtime-owned Once handles.
- Added a native-to-VM continuation contract. A native can request a block
  call; the VM stores a continuation-aware call frame and notifies the runtime
  on normal block return. The continuation survives VM yields and task
  scheduling. The mechanism supports both statement and assignment call sites.
- Once uses `UNSTARTED -> RUNNING -> DONE`. One task owns initialization;
  contending tasks suspend through the scheduler. Normal return publishes
  DONE. FAIL/PANIC/VM failure and owner cancellation reset to UNSTARTED so a
  later caller can retry. Side effects before failure are not rolled back.
- Added recursive-owner rejection, wait-cycle detection, Channel transaction
  suspension protection, waiter cancellation cleanup, runtime teardown and
  close validation. `ocClose()` rejects RUNNING handles and handles with
  waiters that have not resumed yet.
- Added `sync#005` covering concurrent callers, cooperative and worker-pool
  scheduling, block continuation across `task.sleep`, assignment-form
  `ocRun`, FAIL retry, recursive PANIC retry, and owner-cancellation recovery.
  Added source and FLEditor examples.
- Validation: `make -j2` PASS; `sync[5]` PASS. Full `sync` and FLVM suites are
  intentionally left to the user.
- Next: Step 6 Atomic (`at`), planned for Archive 549.


## Archive 549 — Sync Atomic (`at`)

- Implemented runtime-owned `sync.at*` handles with signed 64-bit whole-number
  values: `atCreate`, `atLoad`, `atStore`, `atAdd`, `atExchange`,
  `atCompareExchange` and `atClose`. Handles are transferable between tasks
  and scoped to one runtime.
- Operations are linearized under the runtime scheduler mutex, providing a
  sequentially consistent total order across Atomic operations without task
  suspension or worker-thread waiting.
- `atAdd` checks signed overflow and raises `sync.atAdd.overflow` without
  modifying the value. `atCompareExchange` is strong and returns whether the
  expected value matched and the desired value was stored.
- Inputs must be whole integer values in the signed 64-bit range. FlatL
  untyped numeric literals are `f64`, so explicit integer suffixes such as
  `0:s64` are required; decimals and out-of-range unsigned values are rejected.
- Added `sync#006`, the `atomic_counter.fl` source/FLEditor example, native
  bridge/registry/dispatch integration, documentation and Plan 147.
- Validation: `make -j2` PASS; `sync[6]` PASS (1/1), including cooperative
  execution, four-worker concurrent increments (1000 exact total), strong
  compare-exchange success/failure, checked overflow and rejection of decimal
  input. `make docs` PASS (84 sections).
- Full `sync` and FLVM suites are intentionally left to the user.
- Next: Step 7 cross-primitive lifecycle integration (planned Archive 550).

## Sync Phase II RWLock cancellation coverage — Archive 560 (2026-12-03)

- Added `sync#011` with native worker-pool cancellation coverage for two
  lifecycle edges: cancelling a queued writer removes its waiter node so the
  remaining reader can unlock and close the lock; cancelling an active reader
  releases its read ownership and wakes a queued writer through the normal
  exclusive handoff path.
- Added `test-runtime-rwlock-cancel` as a focused standalone runtime harness.
- This step specifically validates cancellation cleanup and reader-to-writer
  handoff. Multi-reader wait-graph cycle detection, deterministic reader-batch
  ordering, and sanitizer stress remain open; RWLock is not yet declared
  complete.


## Archive 561 — RWLock wait-graph cycle validation

- Added `sync#012` to validate a circular dependency between two writer tasks
  holding separate RWLocks in opposite order. The runtime rejects one request
  with `sync.rw.deadlock`, cleans up its ownership, and allows the surviving
  writer to finish.
- The test runs in cooperative and native worker-pool modes and checks the
  exact failed task diagnostic plus successful close of both handles.
- Remaining RWLock work: multi-reader blocker-cycle coverage, deterministic
  reader-batch ordering, worker-pool stress and sanitizer runs. `sync.br` remains
  deferred until these checks are complete.


## Archive 562 — RWLock reader-batch validation

- Added `sync#013` to verify that two contiguous reader waiters are granted as
  one batch after a queued writer releases. Both readers must enter concurrently
  while retaining their read ownership; an Atomic rendezvous makes a one-reader
  handoff fail instead of allowing a timing-based false positive.
- The test runs in cooperative and native worker-pool modes. Validation:
  `make -j2` PASS; `sync[13]` PASS for ten consecutive invocations; complete
  `sync` suite 13/13 PASS; `make docs` PASS (84 sections). ASan/UBSan/TSan were
  not completed in this step.
- Remaining before RWLock completion: multi-reader wait-graph cycle validation
  through a non-head reader, worker-pool stress, and sanitizer coverage. The
  Barrier implementation remains deferred.


## Archive 563 — RWLock multi-reader deadlock validation

- Added `sync#014` to prove that RWLock deadlock detection follows all active
  reader blockers, including a non-head reader in the runtime reader list.
- The non-head reader waits on a gate held by a writer; that writer requests
  the shared RWLock and must be rejected with `sync.rw.deadlock`. Both readers
  complete after automatic writer cleanup.
- Cooperative and native worker-pool modes pass. The focused harness passed 25
  consecutive invocations; the complete `sync` suite passes 14/14.
- Remaining RWLock gates: repeated worker-pool ownership/handoff/cleanup stress
  and ASan/UBSan/TSan. `sync.br` remains deferred.


## Sync Phase II RWLock portability checkpoint — Archive 565 (2026-12-04)

- Added `sync#016`: the existing 12-reader/1-writer RWLock workload is compiled against the `__EMSCRIPTEN__` single-thread synchronization branch with pthread flags/libraries filtered out. It verifies all 13 Atomic operations and full task/Channel/runtime teardown.
- Validation: `make -j2` PASS; `bin/run_tests 'sync[16]' -v -e` PASS; `bin/run_tests 'sync[10-16]' -v -e` PASS (7/7).
- The full `sync` suite was attempted but is not green in this run: `sync#003` intermittently reported both Resource Lock cycle tasks FAILED; isolated reruns passed, while one repeated invocation timed out. This pre-existing Resource Lock deadlock-test flake is not attributed to the RWLock change and remains unresolved.
- `emcc` is not installed; this validates the host-compiler no-pthreads branch only, not a real WASM link/browser run.
- Next: final RWLock API/lifecycle audit, then close Phase II RWLock. Barrier (`sync.br`) remains unimplemented.


## Sync Phase II RWLock final audit — Archive 566 (2026-12-04)

- Fixed task-reference registration for direct numeric RWLock IDs passed to `task.spawn()`. The child now pins the handle before its first RWLock call; references are released on completion, failure, cancellation and explicit destruction.
- Fixed task-creation rollback so partially registered mutex, Resource Lock and RWLock references are released if runtime publication fails.
- Aligned `sync.rwState()` invalid-handle reporting with the common `sync.rw.handle.invalid` diagnostic.
- Added `sync#017` for unused child spawn-argument references and `sync#018` for invalid `rwState()` handles. Both run in cooperative and native worker-pool modes.
- Documented the complete `sync.rw*` API, ownership, FIFO reader batching, poison/recovery, handle lifetime and PANIC diagnostics. Updated test indexes, generated documentation, roadmap and Plan 150.
- Validation: `make -j2` PASS; `sync[10-18]` 9/9 PASS; complete `sync` suite 18/18 PASS; `make docs` PASS (84 sections). Full FLVM suite not run.
- Phase II RWLock is complete. Next: implement `sync.br` Barrier. Actual emcc/browser verification remains a toolchain-dependent follow-up; the host no-pthreads shim passes.


## Sync Phase II Barrier graph design — Archive 567

- Expanded Plan 150 with the concrete generation-scoped bipartite wait-graph
  representation for Barrier: arrived task vertices point to a generation
  group vertex, which points only to not-yet-arrived participants. This avoids
  false peer cycles while retaining external-cycle paths through held resources.
- Specified graph retirement on generation completion/BROKEN, typed-vertex
  traversal and seven deterministic acceptance cases.
- Archive 567 is a design gate only; no `sync.br*` runtime API is implemented
  yet. Next implementation work is the typed wait-graph foundation and focused
  graph tests, before public Barrier callbacks/native registration.


## Sync Phase II Barrier typed wait graph — Archive 568

- Added the internal `flat_wait_graph` module with typed Task and Barrier-Generation vertices, directed deduplicated edges, and target-to-source reachability cycle checks.
- Integrated the graph into `runtime_wait_would_cycle()`. Existing synchronization waits are materialized as Task-to-Task edges; generation vertices are supported but are not yet connected to a live Barrier runtime object. Allocation/build failures fail closed.
- Added `sync#019` with seven deterministic graph acceptance cases, including no false peer-cycle for a normal group rendezvous and detection of a true cycle through an arrived participant.
- Validation: `make -j2` PASS; `sync#019` PASS; `sync[16-19]` 4/4 PASS; full `sync` suite 19/19 PASS (30.6s); `make docs` PASS. Full FLVM suite not run.
- Barrier API/runtime remains unimplemented. Next: generation-scoped graph node lifecycle and runtime arrival edges, then `brCreate`/`brWait`.


## Sync Phase II Barrier state machine — Archive 570 (2026-12-04)

- Added the internal `flat_runtime_barrier` state machine: fixed copied cohort,
  per-participant generation arrivals, stable generation vertex IDs, reusable
  completion, one-time waiter completion consumption, and permanent BROKEN
  state. Added a participant-terminal break operation.
- Added `sync#020` with nine checks for cohort validation, participant
  membership, duplicate arrivals, generation advancement, retry completion,
  second-generation reuse, permanent break, completed-generation result preservation across a later break, and invalid inputs.
- Validation: `make -j2` PASS; `sync[19-20]` 2/2 PASS; full `sync` suite
  20/20 PASS (30.8s); `make docs` PASS (84 sections). Full FLVM suite and
  sanitizers not run.
- Scope boundary: state machine only; no scheduler registry/waiter parking or
  wakeup, task-terminal integration, live generation wait-graph edges, or
  public `sync.br*` native API yet. Next: integrate into `FlatRuntime` and
  connect participant terminal/cancellation cleanup before public callbacks.


## Sync Phase II Barrier scheduler API — Archive 571 (2026-12-04)

- Added a runtime-owned Barrier registry backed by `FlatRuntimeBarrier`, with
  fixed task-ID cohorts and unique generation vertices.
- Exposed initial public `sync.brCreate(taskIds)` and `sync.brWait(barrierId)`
  native operations. `brWait` uses scheduler WAITING/RUNNABLE transitions and
  same-instruction retry rather than blocking a worker thread.
- The final arrival advances the generation and wakes all current waiters.
  Waiters consume the completed generation result once, then may enter the
  next generation. Participant terminal completion, failure, panic or
  cancellation breaks active barriers permanently and wakes their waiters.
- Live Barrier-generation edges now participate in runtime wait-graph cycle
  detection; the arriving task's not-yet-arrived edge is omitted when testing
  its proposed task-to-generation edge to avoid a self-cycle.
- Added `sync#021`, validating two successful reusable generations through the
  public API in cooperative and native worker-pool modes.
- Validation: `make -j2` PASS; `sync#021` PASS; full `sync` suite 21/21 PASS.
  `make docs` is run for this archive. Full FLVM suite and sanitizers are not
  run. `brGen`, `brState`, and `brClose` remain unimplemented.


## Sync Phase II Barrier API — Archive 572 (2026-12-04)

- Added public `sync.brGen(barrierId)` and `sync.brState(barrierId)` probes.
  Any task with the handle may inspect the zero-based generation and
  `ACTIVE`/`BROKEN` state; participation is not required for observation.
- Added `sync.brClose(barrierId)`. Current safe-close policy rejects every
  ACTIVE barrier (`sync.br.close-busy`) and permits closing a BROKEN barrier
  only after all parked waiters have resumed. This conservatively protects
  handles that may still be held by the fixed live cohort; explicit per-task
  barrier handle reference tracking remains a possible refinement.
- Added `sync#022` covering probes, participant failure, permanent BROKEN,
  waiter `false` result, and close after cleanup.
- Validation: `make -j2` PASS; `sync#022` PASS; full `sync` suite 22/22 PASS;
  `make docs` PASS. Full FLVM and sanitizers were not run.


## Sync Phase II Barrier terminal fan-out — Archive 573 (2026-12-04)

- Added `sync#023`: explicit native PANIC in a cohort participant permanently
  breaks an active Barrier and wakes two parked participants with `false`;
  validated in cooperative and native worker-pool modes.
- Added `sync#024`: cancellation of a participant parked in `brWait` breaks the
  Barrier. A delayed remaining participant subsequently enters `brWait` and
  receives `false`; validated in native worker-pool mode.
- Added `sync#025`: `brClose` on ACTIVE returns `sync.br.close-busy` without
  mutating the Barrier. A subsequent participant failure still transitions it
  to BROKEN; waiters wake with `false`, and close succeeds after cleanup.
- Validation: `make -j2` PASS; focused `sync[23-25]` PASS; full `sync` suite
  25/25 PASS; `make docs` PASS (84 sections). Full FLVM suite and Barrier
  sanitizers not run.
- Next: Barrier multi-round stress, terminal-event races, mixed primitive
  wait-graph cycles, and ASan/UBSan/TSan; then no-pthreads shim/WASM validation.


## Sync Phase II Barrier stress — Archive 574 (2026-12-04)

- Added 4/8/16-participant multi-generation stress cases: 40/30/20 generations
  respectively, each repeated five times in cooperative and native worker-pool
  modes with exact Atomic arrival accounting.
- Added a multiple-cohort integration case covering two independent reusable
  barriers and Mutex, Resource Lock, RWLock, and Atomic interoperability.
- Validation results are recorded in the Archive 574 Plan 150 entry. One
  attempted stronger ordering that placed contended RWLock writer operations
  between Barrier arrivals exposed a `sync.br.deadlock` diagnostic. The accepted
  interoperability case keeps the lock critical sections outside the barrier
  wait interval; the writer-queue/Barrier composition remains an explicit
  follow-up rather than being represented as validated.


## Sync Phase II Barrier/RWLock wait-graph composition — Archive 575 (2026-12-04)

- Investigated the mixed Barrier + contended RWLock `sync.br.deadlock` from
  Archive 574 with two deterministic cases.
- Added `sync#030`: acyclic cross-cohort dependency chain
  Barrier A -> participant -> RWLock owner -> Barrier B -> final participant.
  The chain completes without a false deadlock in cooperative and native
  worker-pool schedulers; ten fresh runtime repetitions per mode.
- Added `sync#031`: real cycle where a Barrier participant owns an RWLock and
  waits for another cohort member that is blocked on that lock. `brWait` is
  rejected with `sync.br.deadlock`, the Barrier becomes BROKEN, the waiter is
  woken, recovers/unlocks the RWLock, and completes; ten fresh runtime
  repetitions per scheduler mode.
- No runtime wait-graph code change was necessary: the diagnostic in the
  cyclic ordering was correct, while the acyclic ordering is accepted.
- Validation: `make -j2` PASS; focused `sync[30-31]` PASS; full `sync` suite
  31/31 PASS; `make docs` PASS (84 sections). Full FLVM suite not run.
- Remaining before Barrier closure: dedicated ASan/UBSan/TSan runs, actual
  Emscripten/WASM validation when the toolchain/browser harness is available,
  final lifecycle/API/documentation audit, and any further terminal-event race
  coverage that emerges from sanitizer runs.


## Sync Phase II Barrier lifecycle — Archive 577 (2026-12-04)

Barrier close now accounts for live task references, not only parked waiters.
The fixed cohort retains references from `brCreate()` until each participant
becomes terminal; task-spawn arguments and Barrier API use also register users.
Terminal cleanup and spawn rollback release references. `brClose()` now requires
BROKEN state, no parked waiters, and no other live users. New `sync#033` covers
a live participant that has not yet arrived. Focused sync tests through #033 pass
in isolated ranges/cases. Full FLVM and complete Barrier sanitizer coverage remain
open.


## Sync Phase II Barrier validation — Archive 578 (2026-12-04)

Barrier runtime sanitizer coverage is now complete for the wait graph, state
machine, scheduler/lifecycle, 4/8/16-participant stress, independent cohorts,
Barrier/RWLock wait-chain and real-cycle cases, and the live-participant close
regression (`sync#019-031`, `sync#033`): ASan+UBSan+LeakSanitizer pass. TSan
passes native worker-pool stress (`sync#026`), cancellation/wakeup (`sync#024`),
and the real mixed-lock cycle (`sync#031`). TSan helped expose and fix a
`task.wait` race during cancellation cleanup. Runtime harness cleanup and the
`sync#024` cancellation precondition were tightened. Focused sync ranges through
`sync#033`, `make -j2`, and `make docs` pass. Full FLVM and actual Emscripten/browser
execution remain unrun.


## FLEditor WASM Barrier link fix — Archive 579 (2026-12-04)

The Emscripten source manifest omitted the new Barrier and typed wait-graph
translation units while including `flat_runtime.c`, producing undefined
references to `flat_runtime_barrier_*` and `flat_wait_graph_*`. Added
`src/common/flat_wait_graph.c` and `src/common/flat_runtime_barrier.c` to
`Makefile.wasm`'s `VM_SRC`. Also ensured `Makefile.wasm` is included in the
source archive. The WASM dry-run contains both units, the cooperative branch
build target compiles, and `sync[32]` passes. Actual `emcc` link/browser run
remains unverified in this environment.

## FLVM focused regression fixes — Archive 580 (2026-12-04)

- Fixed `flvm#015`'s standalone compile command to link `flat_runtime_barrier.c`
  and `flat_wait_graph.c`, resolving the undefined `flat_runtime_barrier_destroy`.
- On Linux, UDP receive now calls `recvmsg(..., MSG_TRUNC)` and checks both the
  returned original datagram length and `msg_flags`; oversized datagrams are
  therefore detected consistently by raw UDP, FlatRuntime UDP, and the tunnel
  UDP bridge.
- `flvm#156` now waits for relay pending/active peer state across nonblocking
  polls; `flvm#159` waits for the listener's accept queue after connector
  completion. These tests no longer assume the kernel exposes a just-completed
  connection on the first poll/accept attempt.
- `flvm#166` now copies the example config and applies `0600` before the first
  secret-bearing config check; the test's later `0644` rejection remains intact.
- Validation: focused `flvm[15,120,137,156,159,164,166]` 7/7 PASS;
  `flvm[137,156,159,164]` repeated five times, all PASS; `make -j2` and
  `make docs` PASS (84 sections). Full FLVM suite not rerun in this archive.


## In-process message queues — Archive 582 approved V1 design (2026-12-04)

- Plan 151 is now an approved V1 contract for a separate runtime-owned `mq`
  module. It remains documentation/design only; no `mq` native API or runtime
  implementation exists yet.
- ACK permanently deletes the queue-owned payload and frees capacity. NACK
  either requeues or discards. If a consumer task ends with OK, FAIL, PANIC or
  CANCEL without settling its deliveries, those messages become ABANDONED;
  they are not silently lost and are not automatically requeued.
- ABANDONED messages are listed by `mq.getAbandoned()`, payload copies are
  retrieved by `mq.getMessage(queue, messageId)`, and manual recovery/removal
  uses `mq.requeue()` / `mq.discard()`. Stable message IDs are preserved.
- Capacity counts READY + IN_FLIGHT + ABANDONED. `mq.count()` counts READY;
  `mq.get()` is a non-destructive FIFO snapshot including IDs; `mq.drop()`
  removes READY and ABANDONED while preserving IN_FLIGHT; `mq.state()` reports
  all message states, capacity, waiters and statistics.
- `mq.sendLock()` / `mq.sendUnlock()` pause/resume producers without closing
  the queue. `mq.close()` follows FlatL's resource-release convention and
  invalidates the handle; there is no `mq.destroy()` or graceful close/drain.
  Close is rejected while messages, waiters, lock ownership or other task
  references remain.
- Batch enqueue and atomic queue-to-queue move are later phases. Existing
  scheduler ready queue, `task.spawnFor()` event queues and Channel transactions
  retain their independent contracts.
- Next: implement the bounded queue core from the approved contract, then
  delivery settlement/abandonment, lifecycle stress and WASM/native validation.


## MQ V1 terminology refinement — Archive 583 (2026-12-04)

- Updated approved Plan 151 terminology: `ABANDONED` is now `NO_REPLY`. This
  describes an unsettled delivery whose consumer task terminated without an
  explicit ACK/NACK; it does not imply that the message payload is invalid.
- Renamed the metadata/ID listing operation to `mq.getNRs(queue, count)` and
  payload lookup to `mq.getById(queue, messageId)`. `mq.requeue()` and
  `mq.discard()` retain their approved behavior.
- This is a documentation-only revision to Archive 582's approved V1 design.
  No MQ runtime code or public native API has been implemented yet.


## Historical UIWeb architecture checkpoint — Plan 152 (2026-12-04; superseded by Archives 678–679)

The initial `uiweb` architecture is documented in Plan 152 as a design-only
checkpoint. At that checkpoint, the user had decided that UIWeb implementation should come
after MQ V1 (Plan 151). This sequencing decision was later superseded by Archive 678, which made UIWeb the next focus. No UIWeb runtime, API, backend or tests
are implemented in this checkpoint.

The approved direction is one explicit UI runtime/thread managing multiple
window handles, with nonblocking `start()` and explicit `stop()`, `wait()` and
`state()` lifecycle operations. Each window accepts user-provided HTML,
including CSS in `<style>` and user-authored JavaScript. UIWeb does not generate
JavaScript or provide DOM/control helpers in V1. Native WebView callbacks
publish navigation/page lifecycle events; `flat_emit(name, payload)` publishes
custom page events. Both are delivered through existing `task.spawnFor()`
with source kind `uiweb`. Native callbacks hand off copied event data and do not
execute VM code or synchronously wait for worker tasks.

The initial Plan 152 checkpoint also recorded a FLEditor/WASM browser backend:
separate tabs (not iframes), one `MessageChannel` per tab, and host-mediated
page ↔ WASM ↔ FlatL event/command routing without a server, FLT1, WebSocket or
`BroadcastChannel`. Because WASM initialization is asynchronous and the Run
click's browser activation may have expired before window requests arrive,
FLEditor collects pending windows and asks for one grouped approval. The
approval button's own click is the user gesture used to attempt all `window.open()`
calls. The dialog has a bounded-height scrollable window list, displays the total
count, uses caller-provided titles when present and otherwise assigns
`Window1`…`WindowN` in creation order. Browser popup-policy failures must be
reported and retriable; approval does not guarantee every tab opens. External
unrelated sites are not bridge-enabled.

That sequencing and the tab-based browser wording are historical only; the
current approved direction is recorded in Archives 678–679 and the current
Plan 152.


## UIWeb browser/WASM lifecycle clarification — Archive 586 (2026-12-04)

The initial browser lifecycle clarification distinguished the native desktop
GUI-thread backend from the FLEditor/WASM browser event loop and direct
JavaScript ↔ WASM bridge. The then-proposed tab-based popup handling is now
superseded: current Plan 152 requires separate popup-window requests, one
`MessageChannel` per popup, and grouped authorization from the user's click.

The grouped approval behavior, scrollable list, total count, optional custom
titles, deterministic `Window1`…`WindowN` fallback, whole-group rejection and
popup-block reporting/retry are documented. The batch-sealing point and final
title-setter API remain explicitly open for confirmation before implementation.
MQ V1 remains next; current Plan 151 terminology is `NO_REPLY`,
`mq.getNRs()` and `mq.getById()`. Historical Archive 582/583 notes using
`ABANDONED` and the earlier getter names are superseded. No UIWeb or MQ runtime
code was implemented in this documentation checkpoint.


## MQ V1 — Archive 587: Phase A1 bounded storage primitive

- Added `include/flat_mq.h` and `src/common/flat_mq.c` as the first internal
  bounded-queue storage layer. Queue storage owns independent collection and
  string pools and deep-copies accepted payloads.
- Implemented bounded FIFO send/try-send, receive/try-receive into consumer
  pools, READY count and indexed non-destructive snapshot, READY-only drop,
  state snapshot, and task-owned send-lock/unlock primitives.
- Receive records an IN_FLIGHT owner while retaining the queue-owned message;
  this prepares the storage model for Phase B settlement.
- Added focused `flvm#179` coverage for nested LIST ownership, capacity, FIFO,
  snapshot non-destructiveness, READY-only drop, IN_FLIGHT preservation,
  send-lock ownership and state accounting.
- Added the source to native and WASM build manifests.

**Not yet complete:** no public `mq` native module/API, runtime queue registry or
handle-reference tracking, scheduler-aware blocked send/receive waiters,
wait-graph edges, Channel-transaction guard, task terminal cleanup, full
close-busy lifecycle, or ACK/NACK/NO_REPLY implementation. These remain
explicit follow-up work; this archive must not be described as completed MQ
Phase A or V1.

Validation: `make -j2` PASS; `bin/run_tests flvm[179] -e` PASS (1/1).
- WASM build attempt: `make fleditor-wasm` could not start because `emcc` is
  not installed/available in this environment. The WASM manifest includes the
  new source, but actual WASM compilation remains unverified until Emscripten
  is available.

## MQ delivery envelope uses existing FlatL object type — Archive 591 (2026-12-04)

- User explicitly confirmed that `msg` is a standard FlatL `object`; no new
  language/VM value type is to be introduced for MQ messages or envelopes.
- The V1 envelope is `{messageId: NUMBER, payload: <any existing FlatL value>}`.
  The payload is not restricted to an object. Both pull receive APIs and the
  future `task.spawnFor(queue, 'mq', 'message', #handler, ...)` event source
  use this same ordinary object.
- Plan 151 records this as a type-system boundary and compatibility rule.
- Documentation checkpoint only: event-source/broker integration is still
  pending; this entry does not claim `task.spawnFor(..., 'mq', ...)` works yet.

## MQ Phase B2a — terminal event-handler deliveries become NO_REPLY (Archive 595)

- Added explicit `NO_REPLY` storage state and one-shot `flat_mq_no_reply()` transition.
- MQ `task.spawnFor()` handler tasks now retain their queue/message delivery identity. The shared terminal handler cleanup transitions unsettled `IN_FLIGHT` deliveries to `NO_REPLY` for completion, failure/panic and cancellation paths.
- Explicit ACK/NACK remains authoritative: terminal cleanup is harmless after a delivery has already been settled.
- `NO_REPLY` remains part of total capacity and prevents close. `mq.drop()` still removes READY only.
- Extended `flvm#179` core coverage for the one-shot transition and NO_REPLY capacity accounting.
- Public NO_REPLY inspection/recovery natives (`getNRs`, `getById`, `requeue`, `discard`) remain pending. Direct `mq.receive()` terminal tracking follows with the blocking receive implementation.


## Memory Telemetry Core — Archive 612 (2026-12-05)

- Added shared `FlatMemAllocatorStats` counters and attached them to the VM's string and collection pools. The shared sink is propagated through `FlatVmOptions` and the `FlatVm` handle, so cooperative scheduler tasks contribute to one run snapshot.
- Instrumented string-pool owner/payload allocations, append growth, release and teardown; instrumented collection-pool owner storage and dynamic LIST/OBJECT backing arrays, growth and teardown.
- Exported `flat_wasm_memory_stats_json()` and added it to the explicit Emscripten export list. The snapshot reports current/peak tracked bytes, cumulative allocation/free bytes, active/peak allocation counts, allocation/free counts, failures and string/collection breakdown.
- The snapshot scope is deliberately `value_storage_only`; it does not claim to measure the full WASM heap or all native allocations. The Memory panel now explains this scope. Dashboard rendering and timeline remain the next stage.
- Added `flvm#212` coverage for string allocation, append/reallocation, release, list/object backing storage, failure counters, balanced teardown, and propagation through the cooperative runtime scheduler.

Validation: `make -s flvm` PASS; `bin/run_tests flvm[212] -v` PASS (1/1); `make -s fleditor-monitoring-smoke` PASS. `emcc` is unavailable in this environment, so the actual WASM rebuild remains pending Emscripten validation.

### Archive 616 — FLEditor Runtime and Tasks Telemetry

- Added `FlatRuntimeTelemetry` and bounded `FlatRuntimeTaskTelemetry` snapshots to the WASM runtime bridge.
- Exported `flat_wasm_runtime_stats_json()` with runtime lifecycle, scheduler activity, task-state totals, Channel/MQ/subscription counts, and up to 128 per-task records.
- Replaced the Runtime and Tasks Monitoring placeholders with live dashboards. Task rows show lifecycle state, wait target, timer wait, MQ delivery, event-handler accounting, and cancellation requests.
- Runtime and Tasks poll only while selected; the last sampled snapshot remains displayed after the program stops.
- Added Monitoring smoke assertions for the bridge, WASM export list and both dashboards.
- Validation: `make -s all`, `node --check docs/fleditor_site/js/fleditor.js`, `make -s fleditor-monitoring-smoke`, and `./bin/run_tests flvm[210-212] --categ=all -e` passed. Emscripten is unavailable in this environment, so a fresh WASM build remains to be verified in the user's Emscripten environment.


## Archive 640 — MQ Wait Graph and Deadlock Checks

- Integrated MQ blocking waits with the existing typed `flat_wait_graph`; added
  `MQ_CAPACITY` and `MQ_MESSAGES` vertex kinds rather than creating a separate
  MQ-specific graph.
- Graph construction includes current MQ send/receive waiters, active
  IN_FLIGHT delivery owners, and cross-queue producer dependencies. Queue
  message availability points to blocked senders only when the queue is full
  and has no READY messages, avoiding false deadlocks for ordinary
  producer/consumer rendezvous.
- `mq.send()` / `mq.receive()` reject a proposed wait that closes a cycle with
  `mq.deadlock`. Graph construction failure is fail-closed. Waiting while
  owning a Channel transaction reports `mq.wait.channel-transaction`.
- Added `mq#216` for a deterministic cross-queue deadlock and expanded
  `sync#019` typed graph coverage. `mq#215` remains the normal blocking
  rendezvous regression.

Validation: `make -j2` PASS; `bin/run_tests flvm[215-216] -v -e` PASS
(2/2); `bin/run_tests sync[19] -v -e` PASS (1/1). Additional full-suite,
sanitizer, WASM and portability validation remains pending.


## MQ V1 — Archive 641: task handle ownership and close-busy

- Added runtime-owned task references for MQ handles. FlatL-created queues
  retain their creator; queue handles passed as direct task spawn arguments
  retain the child until terminal cleanup.
- Reference registration rolls back on spawn setup failure, and common task
  cleanup releases MQ references on terminal paths.
- `mq.close()` now rejects other live task holders and active MQ event
  subscriptions. Host-side close rejects all task-held references. Existing
  message/waiter/send-lock/dead-letter close checks remain in force.
- Added `mq#217` covering child reference retention, release after child
  termination and successful close by the remaining owner.

Validation: `make -j2` PASS; `bin/run_tests flvm[217] -v -e` PASS (1/1).

## MQ V1 — Archive 643: competing-consumer and settlement cleanup regression

- Added `mq#219`: two producers publish 64 total messages into a bounded
  capacity-three queue; four competing consumers each receive and ACK 16.
- Consumers send a completion marker only after all deliveries have been
  ACKed, then remain alive briefly. The parent consumes all four markers and
  cancels the consumers, verifying that post-ACK cancellation does not create
  NO_REPLY records for settled messages.
- The test verifies all four queue occupancy counters are zero and runs once
  cooperatively plus eight fresh four-worker native worker-pool runtimes.
- No runtime implementation or public API change was needed.

Validation: `make -j2` PASS; `bin/run_tests flvm[219] -v -e` PASS (1/1).
This deterministic ACK-before-cancellation ordering does not claim to cover
simultaneous ACK/cancellation at the exact settlement boundary. Allocation
fault sweeps, that race, sanitizer coverage for this workload and WASM remain
pending.

## MQ V1 — Archive 644: allocation-failure rollback hardening

- Added internal one-shot allocation fault points in `include/flat_mq_test.h`;
  the public FlatL native MQ API is unchanged.
- Added `flvm#220` for send node/copy failure, receive consumer-counter/copy
  failure, NO_REPLY-to-DLQ transfer failure, and READY cross-queue transfer
  failure. Each failure verifies unchanged source/destination accounting and
  successful recovery on retry.
- Fixed receive setup so a newly allocated consumer counter is linked into the
  queue only after the delivery payload copy succeeds; failed setup frees the
  uncommitted counter and leaves the message READY.

Validation: `make -j2 test-mq-allocation-failures TEST_BIN=/tmp/mq_alloc_test`
PASS; `bin/run_tests flvm[220] -v -e` PASS (1/1). Full MQ regression,
sanitizers and WASM/browser validation remain pending.

## MQ V1 — Archive 645: ACK/cancellation settlement boundary regression

- Added `flvm#221` to verify cancellation of a task holding an IN_FLIGHT
  delivery transitions it to NO_REPLY/CANCEL, while cancellation after a
  successful ACK does not rewrite the settled message.
- The test runs both orderings in 64 fresh four-worker runtimes and checks
  queue occupancy plus per-consumer ACK/cancellation counters and NO_REPLY
  metadata. No public MQ API change was needed.
- This is deterministic ordering coverage around the settlement boundary,
  not a forced same-instruction critical-section collision.

Validation: `bin/run_tests flvm[221] -v -e` PASS (1/1). Broader MQ regression,
sanitizer and WASM/browser validation remain pending.


## Archive 646 — Runtime test suite organization

- Split dedicated runtime subsystem regressions out of the general `flvm`
  suite without changing runtime implementation or public APIs.
- Added/used the suites `mq`, `task`, and `schedule`; added the three runtime
  lock integration cases to the existing `sync` suite.
- Preserved every original case ID and every `categ` value. MQ cases are now
  `mq` (40 cases); task cases are `task` (16); scheduler cases are `schedule`
  (3); synchronization is `sync` (36). General/cross-subsystem tests remain
  under `flvm`.
- Moved case directories to match their suite names and updated explicit
  Makefile source paths. Updated test and runtime documentation.
- No benchmark was added or moved; `categ = "bench"` remains independent of
  suite names.

Validation:
- `bin/run_tests mq -v -e`: PASS (40/40).
- `bin/run_tests task -v -e`: PASS (16/16).
- `bin/run_tests schedule -v -e`: PASS (3/3).
- `sync[1-15]`: PASS (15/15); `sync[16-31]`: PASS (16/16); `sync[32]`:
  PASS (1/1); `sync[33,176-178]`: PASS (4/4). All 36 synchronization cases
  passed in bounded runs. A monolithic `bin/run_tests sync` invocation did not
  finish within the execution window, so no single-run full-suite PASS is
  claimed.
- `make -j2`: PASS; `make docs`: PASS (85 sections); `bin/run_tests --list`
  reports `mq` 40, `task` 16, `schedule` 3 and `sync` 36.
- Case-path audit: no missing case paths in `case.toml` references.
- The full general `flvm` suite was not run. No benchmark was run or added.


## Archive 647 — MQ concurrent settlement correctness stress

- Added `mq#222`: four producers publish 256 messages into a bounded queue;
  eight competing consumers each receive and ACK 32 messages. The test checks
  that all task cohorts finish and the queue ends with READY, IN_FLIGHT,
  NO_REPLY and total all equal to zero.
- Runs once cooperatively and ten times with a fresh native four-worker pool.
  This is a functional correctness stress test, not a benchmark; no throughput
  or latency measurements are collected.
- Kept `suite = "mq"` and the existing default category. No runtime or public
  MQ API changes.

Validation: `bin/run_tests mq[222] -v -e` PASS (1/1); `bin/run_tests mq -v -e`
PASS (41/41); `make -j2` PASS; `make docs` PASS (85 sections).
Sanitizer and WASM/browser validation remain pending.

## Archive 648 — MQ concurrent NACK/requeue correctness

- Added `mq#223`: four bounded-capacity producers publish 32 messages while
  four consumers compete for deliveries. Each consumer NACKs its first
  delivery with requeue enabled, then ACKs eight further deliveries.
- Asserts per consumer: delivered 9, nacked 1, acked 8; final queue READY,
  IN_FLIGHT, NO_REPLY and total counts are all zero.
- Runs cooperatively and in ten fresh native four-worker runtimes. No
  throughput/latency measurements; `suite = "mq"`, default category.
- No runtime implementation or public API changes.


## Archive 649 — Native documentation API audit (first correction pass)

- Rebuilt `doc_src/natives/task.md` around the complete registered API surface:
  all 12 task natives now appear in a function summary table and have detailed
  behavioral documentation. Added task-state/termination enums, task result
  fields, spawn argument transfer rules, `task.sleep` timer semantics,
  `spawnFor` event-source and options contracts, and the distinctions between
  `stopFor`, `cancelFor`, `cancel` and graceful `shutdown`.
- Added the runnable `examples/task_lifecycle/observe_result.fl` and mirrored
  it under `docs/fleditor_site/examples/task_lifecycle/`.
- Added missing `mq.sendLock` / `mq.sendUnlock` entries and explained their
  producer-gate ownership and explicit-release contract.
- Added a complete public function-family index to `doc_src/natives/sync.md`.
- Added the missing executor-facing `vcx.bindCallParams` and
  `vcx.copyCallReturn` entries and explained their advanced executor contract.
- Added all four CSV format setter functions to a dedicated table with accepted
  values and behavior.
- Expanded `hash.md`, `enc.md` and `json.md` with individual function behavior
  sections. A registry cross-check found documentation mentions for all 479
  registered `META_SIG` function entries.
- Validation: `make docs` PASS (85 sections); `task` 16/16, `mq` 42/42,
  `csv` 36/36, `vcx` 30/30, `json` 50/50, `hash` 4/4 and `enc` 7/7 PASS;
  `bin/flc` compiled the new task result example. Direct `bin/flvm` execution
  of that example is intentionally not claimed because task natives require a
  runtime-owned scheduler. `make -j2` PASS.
- The complete native documentation audit is tracked in
  [Plan 155](155_NATIVE_DOCUMENTATION_API_AUDIT.md); this archive is the first
  correction pass and does not claim that every native page has been fully
  re-audited yet.


## Archive 650 — Native documentation completeness pass

- Re-audited all 30 native module documentation pages against the authoritative
  `META_SIG` registry: 479 registered function signatures across 30 modules.
- Completed the `dom.md` API overview with all 46 registered DOM functions.
  Existing grouped sections provide behavior contracts and practical examples
  for parsing/selection, metadata/navigation, form controls, node creation,
  fragments/cloning, tree mutation, attributes/properties, serialization and
  lifecycle.
- Added the missing `mq` reference to the native module catalog
  (`doc_src/natives/README.md`).
- Automated cross-check: every one of the 479 registered native functions is
  represented in its module's API table; all 30 modules resolve to a doc page.
- Documentation-only: no runtime/API behavior or test categorization changed.


## Archive 651 — Native documentation semantic audit, batch 1

- Audited `re`, `channel`, `executor`, `enc` and `hash` against native handlers,
  shared implementation, runtime paths and focused regression tests.
- `re.md`: clarified byte-oriented PCRE2 behavior, `match` versus `find`,
  positional captures, global replacement, split empty-field/zero-width
  behavior and limits.
- `channel.md`: tightened handle/key contracts and per-function failures;
  added an example showing that `revert` restores the transaction snapshot
  without releasing ownership, followed by a later commit.
- `executor.md`: documented no-argument runtime context requirements, unique
  versus global scope, LIFO begin/end pairing, the 32-frame limit and panic
  unwind.
- `enc.md` / `hash.md`: clarified exact case-sensitive names, URL encoding
  byte sets, shared RNG advancement and the non-CSPRNG guarantee.
- Focused validation: `re` 8/8, `hash` 4/4, `enc` 7/7,
  `flvm[027-029]` 3/3, `flvm[007]` 1/1; `make docs` PASS (85 sections).
- Documentation-only: no runtime implementation or public API changes.
- Follow-up work is tracked in
  [Plan 156](156_NATIVE_DOCUMENTATION_SEMANTIC_AUDIT.md).


## Archive 652 — Native documentation semantic audit, batch 2

- Audited `file`, `fs`, `path`, `env` and `bytes` against native handlers,
  shared runtime implementations, public headers and focused regression cases.
- `file.md`: documented exact open/create/append/truncate modes, partial reads
  and EOF, the 127-byte inline `readln` result constraint, cursor semantics,
  raw-byte vs formatted output, 64 live handle slots and retained CSV handles.
- `fs.md`: documented `stat`/symlink classification, false-on-stat-failure
  behavior, one-level mkdir, sorted name-only listing and its 512-entry limit,
  and non-recursive removal. Reorganized the page into individual function
  sections with examples.
- `path.md`: documented lexical-only behavior, Windows drive-relative handling,
  non-UNC-aware parsing, edge cases and implementation bounds.
- `env.md`: documented per-VM override/argv staging, empty values, staging
  limits and process-environment lookup truncation behavior.
- `bytes.md`: documented raw `tX` bytes, fixed-width and output limits, exact
  offset requirements, numeric range/float behavior and per-function errors.
- Focused validation: `file` 21/21, `fs` 15/15, `path` 9/9, `env` 14/14,
  `bytes` 32/32 PASS; `make docs` PASS (85 sections); `make -j2` PASS.
- Documentation-only: no runtime implementation or public native API changes.
- Tracked in [Plan 157](157_NATIVE_DOCUMENTATION_SEMANTIC_AUDIT_BATCH2.md).

## Archive 653 — Native documentation semantic audit, Batch 3

Completed a source-grounded semantic documentation pass for `date`, `clock`, `str`, `list`, `obj`, and `math`. Clarified conversion thresholds, timezone/run-offset boundaries, monotonic stopwatch lifecycle, byte-oriented STRING behavior, list index/range/COW rules, nested OBJECT path mutation/order, numeric aggregation descriptor constraints, and RNG result/range semantics. Added practical examples and a dedicated audit plan at `plans/156_NATIVE_DOCUMENTATION_SEMANTIC_AUDIT_BATCH3.md`.

Validation: `bin/run_tests date clock str list obj math -v -e` passed 161/161. Build/docs validation recorded after final execution. No runtime code or public native API changed.


## Archive 654 — Native documentation semantic audit, Batch 4

- Audited `math.trig`, `math.stats`, and `math.mdim` against their C handlers,
  native registry signatures, shared shape/type definitions, and focused tests.
- Corrected `math.trig` canonical/alias documentation to match per-file
  declaration semantics. Documented argument requirements, angle conversion,
  and libm floating-point behavior.
- Expanded `math.stats` contracts for direct numeric lists, bounds, mean/median
  calculation, explicit variance divisors, and non-finite values.
- Expanded `math.mdim` semantics for rank-4 metadata, trailing broadcasting,
  reductions, linear algebra constraints, reshape limits, numeric promotion,
  role tags, singularity tolerance, and errors.
- Added runnable examples for trigonometry, descriptive statistics, and
  multidimensional broadcasting/matrix multiplication.
- Validation: `native` + `math_mdim` 73/73 PASS; all three examples executed
  successfully; `make -j2` PASS; `make docs` PASS (85 sections).
- Documentation/examples only: no runtime implementation or public native API
  changed. Details: [Plan 158](158_NATIVE_DOCUMENTATION_SEMANTIC_AUDIT_BATCH4.md).

## Archive 655 — Native documentation semantic audit, Batch 5

- Audited `sockets`, `http` and `dom` against native handlers, runtime-owned
  transport and DOM resource code, registry metadata and focused regression
  cases.
- Corrected the `sockets.tcpConnect` registry signature to include the
  hostname-capable `host` argument and optional `timeoutMs`; reiterated that
  connection establishment is asynchronous and the returned handle is not an
  open-connection guarantee.
- Clarified UDP socket lifecycle and local acceptance semantics.
- Documented that `http.addFilePart` snapshots an entire file from offset zero
  at call time and restores the caller's file position; clarified repeated
  `http.send` and the non-freshness meaning of `requestInfo.sent`.
- Documented the `dom.formFields` disabled-fieldset behavior separately from
  the first-legend exception in `dom.disabled`, and clarified disabled-option
  behavior for `options` / `selectedOptions`.
- Validation details: [Plan 159](159_NATIVE_DOCUMENTATION_SEMANTIC_AUDIT_BATCH5.md).
- Validation: `http` + `dom` 55/55 PASS; socket/runtime regressions
  `flvm[071-121]` run as focused ranges 50/50 PASS; `make -j2` PASS;
  `make docs` PASS (85 sections). Restored the executable bit on the directly
  invoked WASM gate helper in `flvm#084`, fixing a packaging permission issue.


## Archive 656 — Native documentation semantic audit, Batch 6

- Audited `task`, `sync` and `mq` documentation against the native handlers,
  runtime bridge and queue state transitions.
- Corrected `task.spawnFor()` overflow defaults: the new options-based API
  defaults to `error`, while legacy `spawnForMode` / `spawnForLimit` retain
  `wait`. Documented the 127-byte inline diagnostic limit in `task.result()`.
- Removed duplicated introductory text in `sync.md`.
- Expanded `mq.md` with individual operation contracts and precise eligibility
  rules for payload inspection, ACK/NACK, requeue/discard, statistics, and
  queue close. Fixed the MQ event example to bind the queue handle into the
  isolated handler task.
- Corrected native registry metadata for `mq.getById` and `mq.getDLQById`:
  these functions raise `*.not-found` for missing/ineligible messages rather
  than returning NULL.
- Validation: `task` 16/16 PASS; `sync` 36/36 PASS in three bounded
  selections; `mq` 42/42 PASS; `make -j2` PASS; `make docs` PASS (85 sections).
- Details: [Plan 160](160_NATIVE_DOCUMENTATION_SEMANTIC_AUDIT_BATCH6.md).


## Archive 657 — Native documentation semantic audit, Batch 7

- Audited `vcx`, `executor` and `channel` against native handlers, VCX/executor/channel runtime code, registry metadata and focused tests.
- `vcx.md`: completed the API table with `dSchemaAllow` / `dSchemaList`; documented per-context defaults, fail-closed whitelist behavior, update atomicity, 32-schema limit, 63-byte schema names, 64-name copy lists, 16-parameter call metadata and exact glob matching.
- `executor.md`: documented bridge/begin/end failure paths, unique/global teardown differences, panic cleanup vs return propagation, and added a nested native-executor example.
- `channel.md`: clarified non-reentrant transactions, repeated revert semantics, no-suspend/wait-cycle restrictions, C API busy results, and Channel handle references acquired at spawn and first use.
- Added VCX context and dynamic-schema examples; updated the FLEditor example manifest and README, including the native executor helper block.
- Validation: `vcx` 30/30, schema policy tests 4/4, native executor `func[101-105]` 5/5, Channel regressions 8/8; all three new examples compiled and executed; `make -j2` and `make docs` PASS.
- Documentation/examples only: no runtime implementation or public native API changes. Details: [Plan 161](161_NATIVE_DOCUMENTATION_SEMANTIC_AUDIT_BATCH7.md).

## Archive 658 — Native documentation semantic audit, Batch 8

- Audited `json`, `csv`, `mem`, `io`, and native-module declaration guidance
  against native handlers, shared runtime code, registry metadata, constants,
  and focused regression tests.
- Corrected `mem.infoResId` documentation to include the `http` resource
  family, its `request` / `unknown` states, ID range and no-HTTP-build behavior;
  added a regression test for live and closed HTTP requests.
- Documented `csv.nextCells` column-cursor behavior and CSV/JSON text, field,
  object-column and nesting limits.
- Clarified `io.inln` whitespace behavior, per-read 4095-byte limit and
  non-accumulation of overlong input; added an I/O context regression test.
- Clarified that `use native` is a compile-time declaration, not a
  `native.*` runtime namespace.
- Added JSON Query, CSV object round-trip, memory resource audit and I/O
  capture examples; registered them for FLEditor.
- Validation: `mem` 3/3, `json` 50/50, `csv` 36/36, `io` 53/53,
  `io_ctx` 14/14, `native` 22/22 — 178/178 focused tests PASS. All four
  examples compiled and executed; `make -j2`, `make docs` (85 sections), and
  FLEditor manifest validation PASS.
- Documentation/examples/tests only: no runtime implementation or public
  native API changed. Details: [Plan 162](162_NATIVE_DOCUMENTATION_SEMANTIC_AUDIT_BATCH8.md).

## Archive 659 — Dynamic value-pool metadata allocation

- Replaced eager fixed-size STRING REF slot/free-list arrays with dynamically grown metadata tables.
- Replaced eager fixed-size LIST / OBJECT slot metadata arrays with on-demand tables, preserving existing slot ceilings.
- LIST / OBJECT bodies are individually allocated to keep body pointers stable when metadata directories grow during nested COW operations.
- Memory allocator statistics now account for dynamically allocated pool metadata and per-slot body structures.
- Added `values[010]` regression coverage for string, nested OBJECT, and nested LIST growth.
- Updated `mem.md` to clarify that slot maximums are ceilings, not startup reservations.
- Validation: `make -j2`; `bin/run_tests list obj values mem -v -e`.


## Archive 660 — Dynamic Pool Metadata Validation

- Hardened telemetry accounting for on-demand String/Collection Pool metadata
  allocations and zero-capacity attachment.
- Updated `flvm#212` to verify retained metadata, payload release, balanced
  allocation/free counters and deterministic failures across String, LIST and
  OBJECT reserve paths.
- Focused suites: 44/44 PASS; ASan/UBSan failure-injection harness: 10/10 PASS.
- Native build/docs and the host-compiler Emscripten single-thread branch pass.
  Actual Emscripten WASM build/browser validation remains pending (`emcc` absent).
- See `plans/163_DYNAMIC_POOL_METADATA_VALIDATION.md`.

## Archive 661 — Dynamic Pool Memory Footprint Workload

- Added `examples/memory_pool_footprint.fl`, a staged STRING / LIST / OBJECT
  allocation-and-release workload with explicit phase markers for the FLEditor
  Memory monitor.
- Registered the example in the FLEditor example manifest and README.
- The workload compiles and runs on the native CLI. `flvm#212` plus the memory
  suite passed 21/21.
- The existing `bench` category ran cases 1–11 successfully but timed out in
  case 12; this is recorded as incomplete, not as a passing full benchmark.
- No numeric before/after or WASM memory reduction is claimed: `emcc` and a
  browser runtime are unavailable here. The telemetry remains scoped to
  `value_storage_only`, not total WASM heap or RSS.
- See [Plan 164](164_DYNAMIC_POOL_MEMORY_FOOTPRINT_BENCHMARK.md).

## Archive 662 — Runtime-managed native CLI execution

- Added `-r` / `--runtime` and `-t N` / `--threads N` to `flatl run`, `flatl crun`, and `flvm`.
- Default standalone VM behavior is unchanged; `--threads` requires runtime mode and accepts 1..256.
- Added one-shot `flat_runtime_run_workers()` using the existing FlatRuntime worker pool and graceful DRAIN/join lifecycle.
- Added CLI integration cases for cooperative and native worker-thread execution.
- Documentation: `doc_src/TOOLCHAIN.md`; implementation plan: `plans/163_RUNTIME_CLI_EXECUTION_MODES.md`.
- Validation: build and focused CLI integration tests passed; broader runtime stress and sanitizer coverage remain follow-up work.

## Archive 663 — Runtime CLI test launcher migration

- Audited runtime-oriented C harnesses from archive 662 and distinguished true CLI-level execution coverage from white-box host/runtime API tests.
- Added `flvm/022_runtime_cli_channel_integration`: executes a real Task + Channel FlatL program through `flvm -r`, `flvm -r -t 4`, and `flatl crun -r -t 4`, comparing complete output. No C launcher is compiled.
- Documented why C harnesses for runtime lifecycle, shutdown state transitions, direct Channel ownership/transaction APIs, worker fault injection, and wait-graph inspection remain necessary.
- Established migration rule: future user-facing MQ/Sync/HTTP scenarios use the public CLI; retain C tests only for white-box/runtime API coverage.


## Archive 664 — Advanced MQ Worker Pool

- Added a runnable native example with three competing Task workers consuming
  messages from one bounded MQ queue and ACKing their own deliveries.
- Added independent `exs_mq#1` regression, executed through the public
  `flatl run -r -t 3` CLI after bytecode compilation; no C launcher is used.
- Added an independent FLEditor copy and registered it in the examples manifest.
- Added native usage instructions and clarified competing-consumer semantics.
- Validation: `bin/flatl crun -r -t 3 examples/advanced/mq/worker_pool.fl`;
  `bin/run_tests exs_mq -v -e`.
- See `plans/165_ADVANCED_MQ_WORKER_POOL.md`.

## Archive 665 — Advanced MQ subscribers and recovery

- Added a publisher/subscribers example using one independent queue per subscriber, explicitly documenting that a shared MQ queue implements competing consumers rather than broadcast.
- Added ACK/NACK recovery: a first worker NACKs with requeue; a second worker verifies the preserved message ID and payload and ACKs the delivery.
- Added independent `exs_mq` public-CLI regressions and FLEditor cooperative examples for both scenarios.
- See `plans/166_ADVANCED_MQ_PUBLISHER_SUBSCRIBERS_RECOVERY.md`.

## Archive 666 — HTTP to MQ job bridge

- Added a runnable HTTP-to-MQ example: fetch a JSON OBJECT, preserve and verify
  its correlation ID and job fields, process it in a Task and ACK the MQ
  delivery.
- Added a deterministic loopback HTTP integration runner. It compiles the
  FlatL example and executes it through the public `flatl run -r -t 2` CLI;
  no C launcher or external network dependency is used.
- Added a separate FLEditor example using cooperative WASM scheduling and
  registered it in the examples manifest.
- See `plans/167_HTTP_MQ_JOB_BRIDGE.md`.

## Archive 667 — MQ request/reply correlation

- Added concurrent request/reply example with two callers, one shared request
  queue, two competing workers, and per-caller reply queues.
- Uses OBJECT payload fields `correlationId`, `jobId`, `value`, and
  `replyQueue`; standard MQ `{messageId, payload}` envelope is unchanged.
- Added independent `exs_mq` CLI regression and FLEditor example registration.
- Blocking `mq.receive()` has no timeout argument; timeout/late-reply policy is
  explicitly deferred rather than implied by this example.

## Archive 668 — Timed MQ receive and request/reply timeout

- Added `mq.receiveUntil(queue, timeoutMs) -> {messageId, payload} | null`.
- The operation shares the existing FIFO MQ receiver waiters and uses the
  runtime monotonic clock; it parks FlatL tasks without blocking native workers.
- Timeout expiry unlinks the waiter before resuming the task. Deadline checks,
  message claims and sender wake arbitration share `scheduler_mutex`, so a late
  message cannot revive an expired receive.
- The original deadline survives spurious wakes. Zero timeout still attempts
  an immediate receive before returning NULL on an empty queue.
- Added `examples/mq_request_reply_timeout.fl`, the FLEditor copy and catalog
  entry, plus MQ API documentation and `mq#224` regression coverage.
- Validation: `bin/run_tests mq -v -e` (43/43 PASS),
  `make fleditor-examples-smoke`, `make docs`, and the request/reply example
  through `flatl crun -r`.
- See [Plan 169](169_MQ_RECEIVE_UNTIL.md).

## Archive 669 — Concurrent timed MQ receiver stress

- Added an eight-waiter `mq.receiveUntil()` stress case on one shared queue:
  four messages are delivered and ACKed, while four waiters expire to NULL.
- Verifies that four later messages remain READY after all timed waiters have
  completed, guarding against stale waiter wakeups and lost queue accounting.
- Runs once cooperatively and ten times with a four-worker native worker pool.
- No runtime code change was needed; Archive 668's timeout arbitration passed
  the expanded concurrency coverage.
- Validation: `bin/run_tests mq -v -e` (44/44 PASS).
- See [Plan 170](170_MQ_CONCURRENT_TIMED_RECEIVERS.md).

## Archive 670 — MQ timeout/delivery race stress

- Added `mq#226`, racing eight `receiveUntil(queue, 1)` waiters against eight
  near-deadline senders on one shared queue.
- The test accepts either valid arbitration winner: claimed deliveries become
  `NO_REPLY` through terminal task cleanup, while sends after expiry remain
  `READY`.
- Asserts exact accounting (`ready + noReply = 8`, `inFlight = 0`, `total = 8`)
  in one cooperative run and ten native worker-pool runs.
- No runtime change was required; existing timeout/delivery arbitration
  satisfies the tested invariants.
- See [Plan 171](171_MQ_TIMEOUT_DELIVERY_RACE.md).
- Archive 671 follow-up: extend `exs_mq` request/reply examples and matching
  FLEditor examples to use `mq.receiveUntil()` and validate timeout handling.

## Archive 671 — Timed MQ request/reply examples

- Updated `exs_mq#4` and the matching advanced example/FLEditor copy to use
  `mq.receiveUntil(replyQueue, 5000)` while preserving per-caller reply queues,
  correlation IDs and the existing OBJECT delivery envelope.
- Added `exs_mq#5` for two successful correlated callers and a third caller
  whose request has no responder; that caller exits through the timeout path.
- Updated advanced MQ documentation and the FLEditor example catalog. Both
  request/reply examples were already present in the FLEditor manifest.
- See [Plan 172](172_EXS_MQ_RECEIVE_UNTIL_EXAMPLES.md).

## Archive 672 — `exs_sync` parallel processing

- Started the agreed `exs_sync` example sequence with
  `001_parallel_processing.fl`.
- Four Task workers each process five items; `sync.at*` aggregates the twenty
  completed items and a closed `sync.wg*` WaitGroup joins all four workers.
- Added the independent CLI regression, advanced Sync README, native Sync
  documentation reference and matching FLEditor copy/catalog entry.
- Validation: compile PASS; cooperative `flatl crun -r` PASS; native worker
  pool `flatl crun -r -t 4` PASS; `bin/run_tests exs_sync -v -e` PASS (1/1).
- No runtime implementation changes were required.
- See [Plan 173](173_EXS_SYNC_PARALLEL_PROCESSING.md).

## Archive 673 — `exs_sync` resource locking

- Added `exs_sync#2`, demonstrating two inventory updates that atomically
  reserve overlapping product key sets with `sync.rlLock()` and protect the
  shared stock read/modify/write using a Channel transaction.
- Added the advanced example, FLEditor copy/catalog entry, README section,
  native Sync documentation reference and Plan 174.
- See [Plan 174](174_EXS_SYNC_RESOURCE_LOCKING.md).

## Archive 674 — `exs_sync` parallel pipeline

- Added `exs_sync#3`, a three-stage pipeline with separate Task workers.
  Bounded MQ queues carry OBJECT jobs between prepare, transform and aggregate
  stages; `sync.wg*` joins the stages, `sync.at*` counts stage completions,
  and a Channel transaction aggregates the final numeric value.
- Four input jobs are prepared (+10), transformed (×2), and aggregated. The
  expected stage counts are 4/4/4 and the final total is 100.
- Added the advanced example, independent CLI regression, FLEditor copy and
  manifest/catalog entry, advanced Sync README and Plan 175.
- Validation: `bin/flc` compile PASS; cooperative `bin/flatl crun -r` PASS;
  native worker pool `bin/flatl run -r -t 4` PASS; `bin/run_tests exs_sync
  -v -e` PASS (3/3).
- No runtime implementation changes were required.
- See [Plan 175](175_EXS_SYNC_PARALLEL_PIPELINE.md).

## Advanced HTTP examples — Archive 675

- Added `examples/advanced/http/001_http_health.fl` and the matching FLEditor
  example. It uses the existing synchronous native HTTP client API, checks
  transport success, requires a 2xx status, verifies HTTP 200, and closes the
  request resource.
- Added `exs_http#1` with a deterministic loopback fixture. The runner compiles
  the example and executes it through the public `flatl run -r -t 2` CLI.
- Documented the example and clarified that the current native `http` module is
  a client API, not an HTTP server/listener API.
- Validation is recorded in Plan 176.

## Archive 676 — `exs_http` work workflows, concurrency and statistics

- Added `exs_http#2` (`002_http_work_good.fl`) for a valid JSON work request
  and verified GOOD response.
- Added `exs_http#3` (`003_http_work_bad.fl`) for validation failure and HTTP
  422. It explicitly treats this as a successful transport with an application
  error response, not as a transport failure.
- Added `exs_http#4` (`004_http_concurrent.fl`) with four Task-owned HTTP
  request handles, atomic outcome counters and a WaitGroup join.
- Added `exs_http#5` (`005_http_stats.fl`) to count 2xx, 4xx and 5xx responses;
  404 and 503 do not fail `http.transportOk`.
- All four examples use a deterministic dynamic-port loopback fixture via
  `test/http/run_workflows.js`. No public network access or runtime change is
  required.
- Added matching FLEditor copies/catalog entries, advanced HTTP README and
  native HTTP documentation links. Existing `exs_http#1` and `exs_http#8`
  remain unchanged.
- See [Plan 177](177_EXS_HTTP_WORKFLOWS_CONCURRENCY_STATS.md).

## Archive 677 — `exs_http` graceful shutdown workflows

- Added `exs_http#6` (`006_http_shutdown.fl`): an HTTP worker completes, its
  terminal result is checked, and the application then requests graceful
  runtime shutdown.
- Added `exs_http#7` (`007_http_shutdown_busy.fl`): graceful DRAIN is requested
  while a synchronous HTTP request is still in flight; the active worker is
  allowed to complete and close its request handle.
- Extended the deterministic local Node fixture with quick and delayed
  shutdown endpoints. The busy regression verifies shutdown acceptance is
  printed before the HTTP worker completes.
- Added matching FLEditor copies/catalog entries, advanced HTTP README and
  native HTTP documentation links. Existing cases remain unchanged.
- See [Plan 178](178_EXS_HTTP_SHUTDOWN.md).


## Archive 678 — FLEditor WASM warning fix and UIWeb priority

- Fixed the `-Wunused-parameter` warning in `runtime_run_managed()` by explicitly marking `worker_count` unused for `FLAT_WASM_BUILD`; the browser build uses the cooperative scheduler and has no native worker pool. Native behavior is unchanged.
- `make -j2` passed. An actual `make fleditor-wasm` attempt could not run in this environment because `emcc` is not installed; therefore the warning fix still needs confirmation in the user's Emscripten build.
- Updated Plan 152 and the plans index to reflect the user's latest direction: UIWeb is now the next focus, beginning with the FLEditor/WASM browser backend. This supersedes the earlier sequencing preference to finish MQ V1 before starting UIWeb. UIWeb event delivery remains directly integrated with `task.spawnFor()` and does not depend on MQ.
- No UIWeb runtime/API implementation is claimed in this archive; this is the warning fix plus an explicit project-priority checkpoint.


## Archive 679 — UIWeb V1 architecture confirmation

- Confirmed the special logical FlatL UI Task as the intended execution context
  for UI setup and lifecycle calls such as `uiweb.create()` and `uiweb.start()`.
  The UI Task is not assumed to be a one-to-one OS thread: native backends must
  dispatch through the platform-required UI event loop, while WASM uses the
  browser main-thread host bridge.
- Confirmed one common FlatL API for native and WASM, with numeric `windowId`
  handles and explicit targeting for every window operation. The JavaScript
  execution API is `uiweb.evaljs(windowId, javascript)`; there is no implicit
  active window.
- Confirmed that FLEditor/WASM requests separate popup windows via
  `window.open()`; internal tabs and iframes are not substitutes. FLEditor
  displays one grouped authorization modal listing all pending windows and an
  **Open all windows** action that attempts the popup calls synchronously in
  the click handler. Browser popup policy may still block or redirect opens,
  so per-window failures and fresh-gesture retry are required.
- Confirmed authorization batching: `uiweb.start()` seals the initial group;
  later requests form subsequent groups, with new requests joining an already
  visible pending dialog until the user acts.
- Updated Plan 152 and its plans index. This is a design/architecture update
  only; no UIWeb runtime or backend implementation is claimed.


## Archive 680 — UIWeb FLEditor browser host first slice

- Implemented the FLEditor-side UIWeb host owner with numeric per-runtime
  `windowId` handles, lazy startup, initial authorization-group sealing and
  later pending-group batching.
- Added the FLEditor-owned grouped authorization modal. Its **Open all windows**
  click handler calls `window.open()` synchronously for each requested popup;
  blocked popups remain pending for an explicit fresh-gesture retry. Rejection
  rejects the whole current group. Popup bootstrap and channel-handshake timeouts
  are also surfaced as retryable failures.
- Added the popup bootstrap and one `MessageChannel` per popup. The host checks
  the exact popup source, origin, per-window nonce and same-origin document
  access before transferring the port.
- Added host-to-popup HTML/`evaljs` routing, page-to-host `flat_emit()` event
  transport, popup closure handling and runtime cleanup. The popup clears
  `window.opener` after channel setup so page JavaScript uses only its private
  MessageChannel to communicate with FLEditor. FLEditor initializes
  the host without opening anything; programs that do not request UIWeb have no
  popup/dialog side effects.
- This is not yet the FlatL `uiweb` API or WASM bridge: host events currently
  terminate at an FLEditor callback. `task.spawnFor()` delivery, the WASM
  command bridge and native desktop WebView backend remain future slices.
- Added `make fleditor-uiweb-smoke` with fake-window/MessageChannel lifecycle
  tests and popup bootstrap protocol tests; extended the FLEditor serve smoke.
- Validation: `make fleditor-uiweb-smoke` and `make fleditor-smoke` passed.
- See [Plan 152](152_UIWEB_DESIGN.md), section 14.

## Archive 681 — UIWeb browser-to-WASM event ingress

- Added `FleditorUiWebWasmBridge`, which forwards host events to the exported
  `flat_wasm_uiweb_event(windowId, name, payloadJson)` entry point. FLEditor
  now routes popup `flat_emit()` events and window-close notifications into
  this bridge instead of leaving them at a debug callback.
- Added a bounded WASM runtime ingress queue (256 events, 1 MiB aggregate,
  64 KiB per JSON payload). The browser callback only copies strings; the
  cooperative scheduler parses JSON, constructs the event envelope and
  publishes through the existing generic runtime event broker using source
  kind `uiweb` and numeric source ID `windowId`.
- Event handler payloads include both `windowId` and the caller's original
  payload. The reserved `close` event closes the source lifecycle; page-authored
  `flat_emit()` is not allowed to forge it. Event subscription dispatch still
  uses the existing `task.spawnFor()` path; no MQ intermediary was added.
- The public FlatL `uiweb` native functions and WASM-to-host command dispatch
  are not implemented yet, so a complete FlatL-created popup/event example is
  still pending. Archive 681 completes only the inbound event-ingress slice.
- Added `test/fleditor/uiweb_wasm_bridge_smoke.mjs` and extended the host smoke
  to cover close notifications and the reserved event. `make fleditor-uiweb-smoke`,
  `make fleditor-smoke`, `make docs`, and `make -j2` passed. Seven targeted
  runtime event/socket cases passed (`flvm[058-063,065,071]`).
- The WASM-conditional runtime and export translation units passed compile
  checks with a local Emscripten-header stub. No real `emcc` build or browser
  popup validation was available, so neither is claimed.
- See [Plan 152](152_UIWEB_DESIGN.md), section 15.


## Archive 682 — UIWeb FlatL/WASM native API bridge

- Registered the V1 `uiweb` API (`create`, `start`, `html`, `evaljs`, `close`,
  `stop`, `wait`, `state`) and connected it through the existing
  `FlatTaskNativeBridge` to FLEditor's browser host. The module is listed by the
  WASM build only; standard native `flvm` does not acquire a WebView dependency
  and does not advertise UIWeb until its native desktop backend is implemented.
- `windowId` remains an explicit positive numeric handle for every window
  operation. The WASM host returns runtime-local IDs and resets its session at
  the beginning of each new program run.
- `uiweb.wait(ui)` now parks a runtime task in a dedicated UIWeb wait state;
  `uiweb.stop(ui)` closes windows and wakes those waiters. It does not busy-spin.
  Any remaining windows are silently closed when the FlatL runtime exits.
- Added native API documentation and updated the module availability matrix.
- Validation passed: `make -j2`, `make fleditor-uiweb-smoke`,
  `make fleditor-smoke`, `make docs`, `make fleditor-examples-smoke`, and seven
  targeted runtime event tests (`flvm[058-063,065,071]`).
- `make fleditor-wasm` was attempted but Emscripten `emcc` is unavailable in
  this environment; a real WASM link and browser end-to-end validation remain
  outstanding. Native desktop WebView backends and dedicated UI-task role
  enforcement are not claimed as implemented.
- See [Plan 152](152_UIWEB_DESIGN.md), section 16.

## Archive 683 — UIWeb first FlatL two-window application

- Added `examples/advanced/uiweb/001_two_windows.fl` and the matching FLEditor
  example/manifest entry. An ordinary child task named `#uiTask` is dedicated
  by application convention to creating two windows, loading their HTML,
  starting UIWeb and waiting for shutdown.
- Dashboard emits `dashboard.increment`; `task.spawnFor()` dispatches the
  event to a FlatL handler task, which updates the explicit Details `windowId`
  through `uiweb.evaljs()`. Details emits `ui.stop`; its handler calls
  `uiweb.stop(ui)`, waking the UI task from `uiweb.wait(ui)`.
- Added advanced UIWeb README run instructions and linked the example from
  `doc_src/natives/uiweb.md`.
- Fixed the WASM compiler's `use native` whitelist: `uiweb` is now recognized
  under `FLAT_WASM_BUILD`, matching its WASM-only native module availability.
  Native `flc` remains unchanged and does not advertise UIWeb.
- The scheduler-level special UI Task role is not yet implemented; this
  example uses the existing `task.spawn()` API and makes the dedicated role
  explicit by naming/convention only. No new task API is invented.
- Browser popup interaction still requires a real FLEditor/WASM run. A real
  Emscripten build/browser end-to-end run is not claimed where `emcc` is absent.

## Archive 684 — scheduler-level UI Task role

- Added `task.spawnUi(#block, ...)` to the native `task` module. It uses the
  same block/arity validation and deep-copied positional arguments as
  `task.spawn()`, while reserving one UI Task slot per runtime. A second UI
  Task is rejected with `task.spawnUi.exists`, including after the first UI
  Task has completed.
- Added a runtime task-record role marker and enforced that
  `uiweb.create()`, `uiweb.start()` and `uiweb.wait(ui)` are owned by the UI
  Task. Ordinary tasks and `task.spawnFor()` handlers may still issue window
  updates, close windows and request `uiweb.stop(ui)`.
- Documented `task.spawnUi()` in `doc_src/natives/task.md`, including argument
  semantics, single-instance behavior, role ownership, examples and the
  distinction between a logical FlatL task role and platform OS UI-thread
  affinity. Updated `doc_src/natives/uiweb.md` and the advanced two-window
  example plus its FLEditor copy to use `task.spawnUi()`.
- Added task suite cases 102 and 103 for successful UI-role creation alongside
  ordinary tasks and duplicate-role rejection after the first UI Task exits.
- The native UI backend remains unimplemented. This change does not pin the
  logical UI Task to a worker thread; future WebView backends must marshal
  operations to the platform-required UI thread/event loop. A real Emscripten
  link/browser run remains dependent on an environment with `emcc`.


## Archive 685 — UIWeb presentation modes and mobile tabs

- Added persisted FLEditor UIWeb preferences: `Embedded` (default) or `Popup`; no `Auto` mode and no automatic fallback. Settings changes apply to the next FlatL run.
- Implemented the embedded browser host with one sandboxed iframe and one dedicated `MessageChannel` per `windowId`. Iframes use `sandbox="allow-scripts allow-forms"` without `allow-same-origin`; host commands/events stay on the transferred per-window channel.
- Added desktop Embedded layouts: `Tabs` shows one selected iframe, while `Window panels` shows all iframe windows. Mobile always uses horizontally scrollable tabs and a single visible iframe; switching tabs preserves each iframe's DOM and JavaScript context.
- Added `uiweb.title(windowId, title)` across the native registry, task bridge, WASM host call and popup/iframe browser host. The title is used in FLEditor tab/panel labels.
- Updated the two-window example, FLEditor copy, UIWeb documentation and Plan 152.
- Added host tests for embedded iframe handshake, sandbox flags, isolated channels, HTML/evaljs/title routing, desktop tabs/panels, mobile tabs, close cleanup, and persisted settings.
- Browser tests use deterministic fake DOM/MessageChannel objects; no real browser automation or Emscripten link is claimed in this environment.


### Archive 686 — UIWeb Native Windows Backend Foundation

- Established Plan 153 for the optional Windows/WebView2 backend using upstream `webview/webview`.
- Documented the native thread-affinity model, per-window UI threads, command dispatch, event ingress, dependency boundary and validation plan.
- Updated `doc_src/natives/uiweb.md` and Plan 152.
- No WebView dependency or native backend code is linked yet; standard native and WASM builds remain unchanged.

### Archive 687 — UIWeb native backend ABI boundary

- Added a platform-neutral C ABI for native UIWeb backends.
- Added an inert default stub so ordinary native builds remain free of WebView2/C++ dependencies.
- Routed non-WASM runtime UIWeb callbacks through the new backend contract.
- Added focused FLVM case 171 for disabled-backend behavior.
- Windows WebView2 adapter and real Windows validation remain pending.

### Archive 688 — UIWeb Windows adapter manager

- Added `src/platform/flat_uiweb_native_windows.cpp` using the upstream
  `webview::webview` API. Each WebView is created, run, dispatched to and
  destroyed on its owning thread; FlatL commands are marshalled with
  `dispatch()`.
- Implemented logical window registration before `start()`, dynamic window
  creation after start, initial HTML/title, JavaScript evaluation, individual
  close, stop/wait/join, state and per-window close notifications.
- Native `uiweb.stop(ui)` now wakes the UI Task after backend stop/join, and
  `flat_runtime_destroy()` shuts down the native backend before releasing the
  runtime.
- Added `test-uiweb-native-manager-mock` for deterministic manager lifecycle
  coverage and `uiweb-native-windows-compile` for compiling against real
  WebView/WebView2 headers on Windows.
- The C++ adapter is not yet linked into `flvm`; opt-in build integration,
  native FlatRuntime event ingress for `flat_emit()`, and real Windows/MSYS2
  WebView2 validation remain pending.

## Archive 703 — Native HTTP cancellation safe points

- Added a task-native cancellation query so synchronous native operations can
  observe request state without taking VM ownership or performing cleanup.
- Native libcurl HTTP now polls the owning task cancellation request with
  `CURLOPT_XFERINFOFUNCTION`; active transfers abort and release curl resources
  before scheduler-owned task cancellation completes.
- FLEditor/WASM host-wide CANCEL now aborts active Fetch requests through a
  runtime-owned `AbortController` registry before scheduler cleanup.
- Added `http[33]` transport cancellation coverage and `flvm[181]` worker/runtime
  cancellation coverage; retained `flvm[45]` concurrent HTTP regression.
- Focused FLEditor shutdown modal (25 checks), diagnostics (15 checks), and UIWeb
  smoke tests pass. Emscripten is unavailable in this environment, so WASM
  compilation/browser execution remains to be verified on the user's toolchain.
- Remaining native cancellation work: raw TCP/UDP, WebSocket, and DNS resolver
  operations require transport-specific interruption/ownership contracts.

## Archive 758 — Sync Atomic Swap API naming

- Renamed the public atomic replacement operations to `sync.atSwap(id, value)`
  and `sync.atSwapIf(id, expected, desired)`. `atSwap` returns the previous
  value; `atSwapIf` returns BOOL and only stores `desired` on a match.
- Updated the native registry, native IDs, dispatch, handlers, runtime bridge,
  diagnostics, and normative sync documentation. The former names are no
  longer registered.
- Strengthened `sync#006` to assert both `atSwapIf` outcomes and the old-value
  result from `atSwap` in cooperative and native-worker modes.
- See [Plan 198](198_SYNC_ATOMIC_SWAP_NAMING.md).


## Archive 759 — TLS Client Runtime Readiness Review

- Audited the public `tls.connect()` path for context/stream ownership, SNI and
  hostname verification, trust roots, DNS/address fallback, shared deadline,
  cancellation, event lifecycle, graceful `close_notify`, and plain TCP
  compatibility. No production TLS runtime defect was found in the reviewed
  paths.
- Fixed the standalone TLS listener/peer-stream test link setup by adding a
  test-only stub for the outbound TCP attachment symbol omitted by those unit
  targets. Production runtime behavior is unchanged.
- Aligned the Phase I sync plan with the Archive 758 public names
  `sync.atSwap` / `sync.atSwapIf`.
- Validation: TLS-enabled and TLS-disabled FLVM builds passed; full native
  `make -j2` and `make docs` passed (85 sections); all 10 TLS cases registered
  in `bin/run_tests 'tls[1-21]'` passed; direct focused targets for TLS engine,
  stream, bridge, loopback, ownership, handshake, publication, records and
  shutdown passed. The focused `tls[14-21]` sweep passed 8/8.
- Windows/MSYS2, Termux/Android and real Emscripten/WASM builds were not run
  in this environment. No claim is made for those platforms.
- See [Plan 199](199_TLS_CLIENT_RUNTIME_READINESS_REVIEW.md).

## Archive 760 — Public TLS Server Listener API

- Exposed the existing runtime TLS listener as `tls.listen(host, port,
  certificateFile, privateKeyFile, backlog?)`; plain `sockets.tcpListen()` is
  unchanged.
- Added native argument validation, task-bridge wiring and runtime creation of
  the PEM server context. The runtime snapshots the context into the listener,
  then performs the accepted-peer TLS handshake automatically.
- Added `examples/tls/server_echo.fl`, the public TLS API documentation and
  `tls[22]` end-to-end coverage. The test verifies a real TLS client connection
  and plaintext echo over the ordinary TCP APIs.
- Validation: `make -j2` passed; `make -B -j2 tls=0 flvm` passed;
  `make -B -j2 tls=1 flvm flc` passed; `make docs` passed (85 sections);
  `bin/run_tests 'tls[19-22]' -v -e` passed 4/4; `bin/run_tests 'sync[6]' -v -e`
  passed 1/1. Full test suite not run.
- Windows/MSYS2, Termux/Android and Emscripten/WASM builds were not run.
- See [Plan 200](200_PUBLIC_TLS_SERVER_LISTEN.md).


## Archive 761 — Public WSS Client API

- Added the explicit `wss.connect(url, connectTimeoutMs?, maxFrameBytes?)`
  native. It requires `wss://` and reuses the existing WebSocket client bridge,
  so TLS handshake and HTTP Upgrade remain transport-managed.
- Kept `sockets.wsConnect()` unchanged and scheme-selectable; existing
  `sockets.wsSend()`, `sockets.wsSendBinary()`, and `sockets.wsClose()` remain
  the client data/lifecycle operations for both schemes.
- Added `examples/wss/client_echo.fl`, documentation, and `flvm#222` compile
  coverage.
- `wss.listen()` is intentionally deferred: the current server registry reads
  and writes raw descriptors directly. A TLS stream adapter must be integrated
  before secure HTTP Upgrade/frame processing can be exposed safely.
- Validation: `make -j2 flvm flc` passed; `make docs` passed (85 sections);
  HTTP-disabled and HTTP-enabled builds both passed; `flvm[222-223]` passed
  2/2; existing WebSocket transport `flvm[72]` passed; TLS regressions
  `tls[19-22]` passed 4/4. Full suite not run; live WSS endpoint and browser
  WASM execution remain to be checked.
- See [Plan 201](201_PUBLIC_WSS_CLIENT_CONNECT.md).

## Archive 762 — WSS Server Transport Adapter Design

- Inspected the Stage 761 WebSocket registry, incremental HTTP Upgrade path,
  reactor integration, frame reader and outbound queue against the existing
  bounded `FlatTlsStream` API.
- Confirmed that the WSS server requires a TLS-aware per-peer transport
  abstraction. The current registry stores raw descriptors and its Upgrade,
  frame receive and send-flush paths call raw socket I/O directly.
- Defined the listener TLS-policy ownership model, per-peer TLS stream
  lifecycle, reactor handshake state, plaintext Upgrade/frame boundaries,
  backpressure/readiness requirements, and graceful WebSocket-close followed
  by TLS `close_notify` sequence.
- No source code or public API was changed. `wss.listen()` remains deferred
  until the transport abstraction is implemented and its focused tests pass.
- See [Plan 202](202_WSS_SERVER_TRANSPORT_ADAPTER.md).

## Archive 763 — WSS Peer Transport Adapter Foundation

- Added `FlatWsPeerTransport`, a plaintext-facing TCP/TLS peer transport
  abstraction. TCP delegates to the existing nonblocking socket helpers; TLS
  delegates to the bounded `FlatTlsStream` plaintext queues and exposes
  explicit ciphertext feed/pump/drain hooks for the future reactor integration.
- The WebSocket server registry now creates a TCP transport per accepted peer
  and routes frame reads and queued frame writes through that abstraction.
  The incremental HTTP Upgrade parser remains TCP-only; no `wss.listen()` API
  is exposed in this stage.
- Added `flvm#224`: real Memory-BIO TLS client/server handshake plus plaintext
  exchange in both directions through the peer transport abstraction.
- Validation: `make -j2 flvm flc` passed; `flvm[224]` passed 1/1;
  `flvm[076-079]` passed 4/4 after updating the registry unit-test link to
  include the adapter and TLS engine; `flvm[088]` passed 1/1;
  `flvm[222-223]` passed 2/2. Full suite not run.
- Windows/MSYS2, Termux/Android and Emscripten/WASM builds were not run.
- See [Plan 203](203_WSS_PEER_TRANSPORT_ADAPTER.md).


## Archive 764 — WSS HTTP Upgrade Transport Adapter

- Added `flat_ws_server_upgrade_begin_io()` so the incremental RFC 6455 HTTP
  Upgrade parser can use borrowed read/write callbacks while retaining the
  legacy raw-descriptor entry point for TCP-only callers.
- Routed the WebSocket registry asynchronous Upgrade through
  `FlatWsPeerTransport`; accepted peer sockets are nonblocking before the
  callback-driven parser starts.
- The parser still consumes exactly through `CRLFCRLF` one byte at a time.
  `flvm#224` now verifies a real Memory-BIO TLS handshake, HTTP Upgrade over
  TLS plaintext, the `101` response and accept hash, and preservation of a
  frame pipelined after the HTTP headers.
- Validation: `flvm[224]`, `flvm[077]`, `flvm[079]`, and `flvm[086]` passed;
  `make -j2` passed after decoupling the low-level parser from concrete peer
  transport symbols. Full suite not run.
- No TLS socket reactor integration or public `wss.listen()` API is included.
  Windows/MSYS2, Termux/Android and Emscripten/WASM builds were not run.
- See [Plan 204](204_WSS_HTTP_UPGRADE_TRANSPORT_ADAPTER.md).


## Archive 765 — WSS Nonblocking TLS Handshake Driver

- Added `flat_ws_peer_transport_tls_handshake_io()`, a socket-facing,
  readiness-driven TLS handshake step for TLS WebSocket peer transports.
  It reads bounded ciphertext, feeds/pumps the `FlatTlsStream`, retains
  backpressured input, and buffers partial ciphertext socket writes until the
  next WRITE readiness notification.
- Extended `flvm#224` with a real nonblocking socketpair handshake between
  client/server TLS streams. The existing Memory-BIO HTTP Upgrade and
  pipelined-frame checks remain in the same test.
- Validation: `make -j2 flvm` passed; `make -B -j2 tls=0 flvm` passed;
  `make -B -j2 tls=1 flvm` passed; `bin/run_tests 'flvm[224]' -v -e` passed
  1/1; `bin/run_tests 'flvm[077,079,086,088,222,223]' -v -e` passed 6/6;
  `bin/run_tests 'tls[019-022]' -v -e` passed 4/4. Full suite not run.
- This is the handshake driver foundation only. It does not yet attach TLS
  contexts/streams to WSS registry listener/peer records or integrate TLS
  handshake readiness into the runtime WebSocket reactor. `wss.listen()` is
  still not exposed. Windows/MSYS2, Termux/Android and Emscripten/WASM builds
  were not run.
- See [Plan 205](205_WSS_NONBLOCKING_TLS_HANDSHAKE_DRIVER.md).


## Archive 766 — WSS Registry TLS Handshake Integration

- Added `flat_ws_server_registry_listen_tls()` with a cloned immutable server
  TLS policy per listener and one independent server-role `FlatTlsStream` per
  accepted peer.
- Added internal `flat_runtime_ws_server_listen_tls()` using the existing
  runtime listener lifecycle and reactor registration.
- Added readiness-aware `flat_ws_server_registry_upgrade_step_io()`. The
  runtime callback now advances TLS before HTTP Upgrade and keeps WRITE-only
  readiness active while the peer is still in handshake/Upgrade.
- HTTP Upgrade starts only after TLS OPEN. The peer is marked upgraded only
  after the encrypted `101 Switching Protocols` response has flushed.
- Added `flvm#225` real loopback TLS + HTTP Upgrade integration coverage.
- Validation: `flvm#225` passed 1/1; WebSocket regressions `flvm[077,079,086,088,222-224]`
  passed 7/7; TLS regressions `tls[019-021]` passed 3/3 and `tls[022]` passed
  1/1. TLS-enabled and TLS-disabled builds passed. Full suite not run.
- Post-upgrade encrypted frame I/O, graceful TLS shutdown and public
  `wss.listen()` remain pending. Windows/MSYS2, Termux/Android and
  Emscripten/WASM builds were not run.
- See [Plan 206](206_WSS_REGISTRY_TLS_HANDSHAKE_INTEGRATION.md).


## Archive 767 — WSS Post-Upgrade TLS Reactor I/O

- Added `flat_ws_server_registry_peer_transport_step_io()` for established
  peers. TLS peers now continue the readiness-driven ciphertext feed, TLS pump
  and ciphertext drain after HTTP Upgrade; TCP peers retain READ-only behavior.
- Updated the runtime WebSocket I/O callback to advance established TLS peers
  before frame reads, flush TLS ciphertext after queued frame writes, and retain
  WRITE interest while TLS ciphertext remains pending.
- Added a transport-local mutex around TLS stream and transport I/O state so the
  receive path, outbound flush path and reactor cannot concurrently mutate one
  `FlatTlsStream`.
- Accounted for TLS ciphertext in queued-send backpressure and CLOSE flush
  readiness. Legacy synchronous registry send/receive now reject TLS peers
  rather than accidentally writing or parsing raw ciphertext as WebSocket data.
- Extended `flvm#225` with encrypted client-to-server masked text frame delivery
  and server-to-client queued text frame delivery after HTTP Upgrade.
- Validation: `bin/run_tests 'flvm[225]' -v` passed 1/1; focused regressions
  `flvm[077,079,086,088,222-225]` passed 8/8; `make -j2` passed. Full suite not
  run. No `tls=0` rebuild test was added, no periodic rebuild was configured,
  and existing `bin/` artifacts were not deleted.
- Graceful TLS `close_notify` and public `wss.listen()` remain pending. Platform
  validation on Windows/MSYS2, Termux/Android and Emscripten/WASM was not run.
- See [Plan 207](207_WSS_POST_UPGRADE_TLS_REACTOR_IO.md).


## Archive 768 — WSS Graceful TLS Shutdown and Public Listener API

- Added idempotent `flat_ws_peer_transport_tls_shutdown_begin()` and a query
  for the started state. The peer transport serializes shutdown with all other
  TLS stream operations.
- The registry now starts TLS `close_notify` only after the queued WebSocket
  CLOSE frame and all preceding ciphertext have drained. It retains WRITE
  readiness until the alert ciphertext is sent.
- Updated the runtime peer callback to continue output-driven closing peers,
  stop parsing additional WebSocket frames after CLOSE is queued, and abort
  graceful output on ERROR/HANGUP.
- Exposed `wss.listen(host, port, certificateFile, privateKeyFile, backlog?)`
  through the WSS native module and runtime task bridge. It reuses the existing
  WebSocket event source and server send/close APIs; `ws.listen()` remains TCP.
- Added `examples/wss/server_echo.fl`, `flvm#226`, and native WSS server docs.
- Extended `flvm#225` to keep one WSS peer open while a second independent
  peer completes TLS handshake and HTTP Upgrade on the same listener.
- `flvm#226` now executes `wss.listen()` on an ephemeral port, resolves the
  normal WebSocket listener event source, stops the listener, and compiles the
  WSS echo example.
- Validation: focused WebSocket regressions
  `flvm[077,079,086,088,222-226]` passed 9/9; TLS regressions
  `tls[019-022]` passed 4/4; `make -j2 flvm flc` and `make docs` passed.
  Full suite not run.
- Graceful close sends local `close_notify` after the WebSocket CLOSE frame and
  waits only for local ciphertext flush; it does not wait indefinitely for the
  peer's reciprocal close-notify. Windows/MSYS2, Termux/Android and actual
  Emscripten/WASM builds were not run. No periodic rebuild, destructive
  `tls=0` test, or `bin/` cleanup was performed.
- See [Plan 208](208_WSS_GRACEFUL_TLS_SHUTDOWN_AND_PUBLIC_LISTEN.md).


## Archive 769 — WSS Public API End-to-End Audit

- Added `flvm#227`, a public FlatL `wss.listen()` loopback server and an
  independent OpenSSL WSS client harness. Two simultaneous clients verify
  independent peer routing, TEXT and BINARY echo (including embedded NUL and
  non-UTF-8 bytes), PING/PONG, client CLOSE, server `wsServerCloseAll()`, and
  TLS `close_notify`. A partial ClientHello disconnect is followed by valid
  clients to verify listener recovery.
- The end-to-end PING check exposed a reactor bug: queuing automatic PONG/CLOSE
  could have WRITE interest overwritten by the subsequent frame-reader EAGAIN
  path. The runtime now preserves WRITE interest for queued control responses.
- Updated `examples/wss/server_echo.fl` to echo both TEXT and BINARY frames.
  Updated `doc_src/natives/sockets.md` with the public server validation and
  the libcurl protocol capability requirement. Added Plan 209.
- The current linked libcurl does not advertise `ws` or `wss` in
  `curl-config --protocols`; therefore `wss.connect()` could not be exercised
  end-to-end on this build. Its public API compilation and rejection of `ws://`
  remain covered by `flvm#222` and `flvm#223`. The new E2E test validates the
  public FlatL WSS server using a separate OpenSSL client.
- No periodic rebuild or `tls=0` rebuild test was added. Existing `bin/`
  artifacts are preserved in the archive. Full suite not run.
- See [Plan 209](209_WSS_PUBLIC_API_END_TO_END_AUDIT.md).


## Archive 770 — Native WSS Client Transport

- Added `src/http/flat_wss_transport.c`, an OpenSSL-backed WSS client transport
  dispatched by the existing `flat_ws_connect()` entry point. Native `wss://`
  no longer depends on libcurl advertising `ws` or `wss`; plain `ws://` remains
  on the existing libcurl backend.
- The WSS client performs TCP connect, TLS 1.2+ handshake, default CA trust
  verification, SNI and hostname verification, then validates the RFC6455
  HTTP Upgrade response and `Sec-WebSocket-Accept`. Client frames are masked
  with OpenSSL secure random bytes.
- Preserved the existing runtime-owned socket registry and background reader,
  so the public `wss.connect()` API retains its asynchronous `open`, `receive`,
  `error`, and `close` event lifecycle. Added `flvm#228` transport-level and
  `flvm#229` public FlatL client end-to-end coverage.
- Updated `doc_src/natives/sockets.md` and
  `doc_src/WEBSOCKET_TRANSPORT.md`; added Plan 210.
- Validation: `make -j2 flvm flc` passed; `flvm[222-229]` passed 8/8;
  `flvm[072]` passed 1/1; `make docs` passed (85 sections). The full suite was
  not run. The native tunnel WebSocket loopback test requires libcurl `ws`
  support and is not runnable on this host's linked libcurl build.
- Windows/MSYS2, Termux/Android and Emscripten/WASM builds were not run. The
  POSIX native WSS E2E cases explicitly skip on Windows shell. Existing `bin/`
  artifacts are preserved in the archive; rebuild after extraction.
- See [Plan 210](210_NATIVE_WSS_CLIENT_TRANSPORT.md).


## Archive 771 — Native WSS Client Deadlines and Robustness

- Kept native WSS sockets nonblocking after TCP connection establishment and
  added OpenSSL readiness loops for `SSL_connect`, `SSL_read` and `SSL_write`.
- Applied monotonic deadlines across TCP address attempts, TLS handshake and
  HTTP Upgrade, and across each complete WebSocket receive call. Incomplete TLS
  records and WebSocket frames no longer hold the event reader in a blocking
  TLS read beyond its receive deadline. DNS resolution remains a synchronous
  platform `getaddrinfo()` call and is not cancellable by this deadline.
- Preserved readable bytes when a POSIX socket reports `POLLIN|POLLHUP`.
- Extended `flvm#229` so the WSS peer sends PING and verifies the public FlatL
  client automatically returns PONG before continuing with TEXT echo. Added
  `flvm#230` for incomplete-frame timeout, stalled TLS handshake timeout,
  hostname mismatch rejection and invalid HTTP Upgrade accept rejection.
- Updated `sockets.wsSupported()` documentation to distinguish libcurl `ws://`
  capability from the independent native OpenSSL `wss://` backend.
- Validation: `make -j2 flvm flc` passed; `flvm[222-230]` passed 9/9;
  `flvm[072]` passed 1/1; `tls[019-022]` passed 4/4. Full suite not run.
  Windows/MSYS2, Termux/Android and Emscripten/WASM builds were not run.
- Existing `bin/` artifacts are preserved in the archive; rebuild after
  extraction. See [Plan 211](211_NATIVE_WSS_CLIENT_DEADLINES_AND_ROBUSTNESS.md).


## Archive 772 — Native WSS Client Message and Close Lifecycle Hardening

- Added native WSS fragmented-message reassembly for TEXT/BINARY messages,
  including continuation sequencing and control-frame interleaving. The
  configured `maxFrameBytes` bounds both individual frames and the assembled
  logical message.
- Updated the public WSS event reader to echo a received CLOSE payload exactly,
  preserving the peer's close status and reason. Transport cleanup now avoids
  sending a duplicate WebSocket CLOSE while still completing TLS shutdown.
- Extended `flvm#230` with interleaved PING, fragmented TEXT, a 128 KiB
  fragmented BINARY payload integrity check, and non-default CLOSE status/reason
  preservation.
- Validation: `make -j2 flvm flc` passed; `flvm[222-230]` passed 9/9;
  `flvm[072]` passed 1/1; `tls[019-022]` passed 4/4; `make docs` passed
  (85 sections). Full suite and benchmarks were not run.
- Windows/MSYS2, Termux/Android and Emscripten/WASM builds were not run.
  Existing `bin/` artifacts are preserved; rebuild after extraction.
- See [Plan 212](212_NATIVE_WSS_CLIENT_MESSAGE_AND_CLOSE_LIFECYCLE.md).


## Archive 773 — Native WSS Client Shutdown Lifecycle

- Changed native WSS cleanup from a single best-effort `SSL_shutdown()` call
  into a nonblocking, deadline-bounded two-phase TLS `close_notify` exchange.
  The shutdown loop handles `WANT_READ` and `WANT_WRITE` using socket readiness
  and stops when the caller's close timeout expires, after which local SSL,
  context, socket and receive/fragment buffers are released.
- The WebSocket CLOSE write now uses the caller's timeout instead of a fixed
  100 ms. This keeps both protocol-close and TLS-close work bounded by explicit
  caller policy. The existing event reader's 100 ms receive deadline allows
  the stop flag to be observed before the connection is destroyed.
- Extended `flvm#230` with an idle-peer close timing assertion and documented
  native WSS shutdown behavior in `doc_src/natives/sockets.md`.
- Validation: `make -j2 flvm flc` passed; `flvm[222-230]` passed 9/9;
  `flvm[072]` passed 1/1; `tls[019-022]` passed 4/4; `make docs` passed
  (85 sections). Full suite and benchmarks were not run.
- Windows/MSYS2, Termux/Android and Emscripten/WASM builds were not run.
  Existing `bin/` artifacts are preserved; rebuild after extraction.
- See [Plan 213](213_NATIVE_WSS_CLIENT_SHUTDOWN_LIFECYCLE.md).


## Archive 774 — Native WSS Runtime Ownership and Shutdown

- Added runtime-wide cleanup for remaining WebSocket client entries. Runtime
  CANCEL includes client WS/WSS readers in the raw-transport shutdown
  participant; common run teardown also closes remaining clients for normal
  completion and DRAIN paths.
- Cleanup detaches each registry entry under `socket_mutex`, then stops and
  joins its event reader outside the lock so terminal event publication cannot
  deadlock against the socket registry. Explicit `sockets.wsClose()` remains
  unchanged.
- Added `flvm#231`: three public native `wss.connect()` clients are opened and
  intentionally left registered when the FlatL program returns. The TLS peer
  verifies a masked WebSocket CLOSE with status 1000 on every connection.
- Validation: pending final focused test/build/doc run for this archive. Full
  suite and benchmarks are not part of this stage.
- Windows/MSYS2, Termux/Android and Emscripten/WASM builds are not run in this
  environment. Existing `bin/` artifacts are preserved in the archive; rebuild
  after extraction. See [Plan 214](214_NATIVE_WSS_RUNTIME_OWNERSHIP_AND_SHUTDOWN.md).


## Archive 876 — DBLM Explicit Transactions

- Added `dblm.begin(db, mode?)`, `dblm.commit(tx)` and `dblm.abort(tx)`. The default mode is write; `"read"` creates a read-only snapshot. Existing KV operations accept DB or transaction handles as their first argument.
- Transaction handles are separated from DB handles by a reserved high-bit range, are bound to their creating FlatL task and OS thread, and hold their own reference to the shared LMDB environment. Read-only transactions reject writes.
- VM teardown aborts outstanding transactions before releasing DB handles. The focused cleanup case leaves a write transaction uncommitted, then opens the same environment in a second VM process and verifies that the write was rolled back.
- Added tests `dblm[9-12]` for commit/abort, read snapshot stability, environment retention after DB-handle close, and VM teardown rollback.
- Updated `make rebuild` recipe output to include `dblm+` by default and propagated `dblm` through recursive Native/WASM build invocations. WASM LMDB compilation suppresses the upstream sign-compare and unused-parameter warning classes without editing vendored LMDB source.
- Validation: Native build passed; focused `dblm[1-5,7-12]` passed 11/11; `make -n rebuild` showed `dblm+` and propagated `dblm=1`. Host compiler check confirms the configured warning classes are suppressed. Selected upstream LMDB Native probes for Stage870, Stage872 and Stage874 also passed. Actual Emscripten build was not run in this environment because `emcc` is unavailable; user-side Termux rebuild remains the WASM confirmation. Full FlatL suites were not run by design.
- See [Stage876 DBLM transaction plan](stage876-dblm-transactions.md).


## Archive 877 — DBLM Ordered Cursors

- Added `dblm.cursor`, `first`, `last`, `next`, `prev`, `seek`, `cursorKey`, `cursorValue` and `cursorClose` for ordered LMDB traversal. `seek` uses LMDB range positioning (first key >= target).
- DB-backed cursors own a read-only snapshot and retain the shared environment independently of the originating DB handle. Transaction-backed cursors borrow the explicit transaction; commit/abort is rejected until the cursor is closed.
- Cursor handles are task/thread-owned and use a separate numeric handle range. Key/value access copies bytes into FlatL-owned values. VM teardown closes cursors before aborting transactions and releasing DB handles.
- Added focused tests `dblm[13-18]` for ordered forward/backward iteration, range seek, transaction-backed cursors, empty DBs, environment retention after DB-handle close, and rejection of commit while a borrowed cursor remains open.
- Validation: Native build passed; focused `dblm[1-5,7-18]` passed 17/17. Full FlatL suites and actual Emscripten/WASM build were not run in this environment.
- See [Stage877 DBLM cursor plan](stage877-dblm-cursors.md).


## Archive 878 — DBLM Key Selectors and JSON_QUERY

- Added selector grammar: `*` (all keys), `=literal` (exact), `prefix*` (literal prefix) and `[lower..upper]` (inclusive bytewise range). Escaped selector metacharacters are treated literally.
- Added `dblm.find(dbOrTransaction, keysSelector, query, limit, offset)` returning `{key,value}` objects with parsed JSON values, and overloaded `dblm.count(dbOrTransaction, keysSelector, query)` while preserving the original raw `dblm.count(dbOrTransaction)`.
- Reuses the existing JSON_QUERY parser/evaluator through a shared compiled-query interface; no second query language was introduced. Each matching DB record is counted once using JSON_QUERY ANY semantics. Malformed/non-JSON and binary values are excluded from JSON filtering.
- Exact, prefix and range selectors use LMDB cursor positioning. `find` applies offset to matching records and stops when the result page is full; limit is 0–1024. Candidate JSON parsing uses temporary value pools.
- Query operations accept DB handles and explicit transaction handles, including uncommitted writes in a write transaction.
- Added focused tests `dblm[19-27]` for prefix/exact/range/all selectors, escaped metacharacters, JSON filtering, malformed values, pagination, transaction visibility, invalid selector/query and wildcard semantics.
- Validation: Native build passed; combined `dblm[1-5,7-27]` passed 26/26; existing `json[44-50]` JSON_QUERY regression cases passed 7/7; `make docs jwt=0 tls=0` passed (89 sections). Full FlatL suites and actual Emscripten/WASM build were not run in this environment.
- See [Stage878 DBLM query/selectors plan](stage878-dblm-query-selectors.md).


## Archive 879 — DBLM Secondary Index Contract

- Defined the initial opt-in JSON-path secondary-index contract before implementation: proposed `indexCreate`, `indexDrop`, `indexList` and exact `indexLookup` APIs; supported scalar types; path grammar; typed index-key representation; unique/non-unique semantics; named DBI/catalog layout; backfill and lifecycle rules.
- Specified that all primary/index mutations must share one LMDB write transaction, including convenience writes and explicit write transactions. Unique conflicts must leave both primary data and all index entries unchanged.
- Explicitly kept automatic JSON_QUERY planner acceleration, array/multi-value and compound indexes, online rebuild, and FLEditor persistence out of scope. The APIs are documented as planned, not implemented.
- Updated the Stage861 roadmap, Native DBLM reference and plans index. No runtime source or test behavior changed in this design-only archive.
- Validation: `make docs jwt=0 tls=0` and documentation consistency checks.
- See [Stage879 DBLM secondary-index contract](stage879-dblm-secondary-index-contract.md).


## Archive 880 — DBLM Persistent Index Catalog

- Added the reserved named DBI `__flat_dblm_index_catalog_v1` and configured capacity for up to 64 named DBIs before environment open. The LMDB descriptor record is hidden from primary KV reads/writes, cursors, scans and counts. The catalog is separate from the primary default DBI and is closed with the shared environment.
- Added `dblm.indexDefine(db, name, jsonPath, unique?)`, `dblm.indexDrop(db, name)` and `dblm.indexList(db)`. Definitions persist across close/reopen (maximum 32); list returns deterministic `{name,path,unique}` objects.
- Validated names and the initial simple dot-path grammar. Duplicate definitions fail rather than overwrite; malformed catalog records fail closed. Schema operations use their own write transaction and reject a nested same-thread explicit writer.
- This stage stores schema metadata only. It does not create per-index data DBIs, backfill, maintain writes or expose lookup. The next implementation stage must add backfill and `set`/`del` maintenance together before index reads are made available.
- Added tests `dblm[28-31]` for catalog persistence/list/drop, invalid definitions, duplicate definitions and active-writer guard.
- Validation: Native build passed; focused DBLM `dblm[1-5,7-32]` passed 31/31; JSON_QUERY regression `json[44-50]` passed 7/7; `make docs jwt=0 tls=0` passed (89 sections); host compiler `__EMSCRIPTEN__` syntax check passed and `make -n fleditor-wasm` confirmed the DBLM source is in the WASM source list. Actual Emscripten/WASM build and full FlatL suites were not run in this environment.
- See [Stage880 DBLM index catalog](stage880-dblm-index-catalog.md).


## Archive 881 — DBLM Index Materialization & Atomic Maintenance

- Added `dblm.indexBuild(db, name)`. It creates a named index DBI, backfills JSON scalar values from the primary DBI, and publishes the catalog READY marker in one LMDB write transaction. Rebuilding an already READY index is idempotent. A duplicate value in a unique index aborts the build and leaves the definition not READY.
- Index keys are typed so STRING, NUMBER and BOOL values do not collide. JSON dot paths traverse objects; unsupported or missing leaves are omitted. Non-unique DBIs use `MDB_DUPSORT` with the primary key as duplicate data; unique DBIs reject duplicate scalar values.
- `dblm.set` and `dblm.del` now maintain all READY indexes in the same LMDB transaction as the primary record. Unique collisions are preflighted before index mutations and fail with `dblm.index.unique`. Definitions can be listed with a `ready` flag. Dropping a READY definition also drops its named DBI.
- Extended reserved descriptor filtering and primary count handling for all internal index DBIs.
- Added runnable example `examples/dblm/06_index_build.fl` and tests #33–#39 for unique build/write enforcement, duplicate-build rollback, set/delete maintenance, READY persistence after reopen, explicit-transaction abort/commit and drop/rebuild.
- Exact index lookup and JSON_QUERY planner acceleration remain deferred to Stage882.
- Validation: Native build passed; focused DBLM `dblm[1-5,7-39]` passed 38/38; JSON_QUERY regression `json[44-50]` passed 7/7; `make docs jwt=0 tls=0` passed (89 sections); host compiler `__EMSCRIPTEN__` syntax check passed and `make -n fleditor-wasm` confirmed the DBLM sources are included. Actual Emscripten/WASM build and full FlatL suites were not run in this environment.
- See [Stage881 DBLM index materialization](stage881-dblm-index-materialization.md).


## Archive 882 — DBLM Exact Secondary-Index Lookup

- Added `dblm.indexLookup(dbOrTransaction, name, value, limit?, offset?) -> LIST<STRING>`. It accepts STRING, NUMBER or BOOL values and uses the same typed encoding as index build and write maintenance.
- Unique indexes return at most one primary key; non-unique indexes traverse all duplicate values in LMDB bytewise order. `limit` defaults to 1024, `offset` to zero, and both are validated as non-negative integers. A zero limit still validates index existence/readiness.
- Lookup supports DB handles and explicit read/write transaction handles. It reads through the transaction snapshot, including uncommitted secondary-index changes in a write transaction. Primary keys are copied into FlatL-owned STRING values before the LMDB cursor closes.
- Added stable errors for missing, not-ready and catalog-READY-but-missing-DBI indexes, and rejects non-scalar query values.
- Added runnable example `examples/dblm/07_index_lookup.fl` and tests #40–#47 for non-unique results/order/pagination, typed values, explicit read/write transaction snapshots, not-ready/missing indexes, reopen persistence and invalid query values.
- JSON_QUERY planner acceleration, range/prefix index lookup, array/multi-value and compound indexes remain deferred.
- Validation: Native build passed; focused DBLM `dblm[1-5,7-47]` passed 46/46; JSON_QUERY regression `json[44-50]` passed 7/7; `make docs jwt=0 tls=0` passed (89 sections); host compiler `__EMSCRIPTEN__` syntax check passed and `make -n fleditor-wasm` confirmed the DBLM sources are included. Actual Emscripten/WASM build and full FlatL suites were not run in this environment.
- See [Stage882 DBLM exact index lookup](stage882-dblm-index-lookup.md).


## Archive 883 — DBLM JSON_QUERY Secondary-Index Planner

- Added conservative JSON_QUERY hint extraction for scalar equality (`=`) on direct dot-separated property paths. A hint is selected only through AND nodes; the recognizer does not descend into OR or NOT branches. Supported constants are STRING, NUMBER and BOOL.
- `dblm.find` and filtered `dblm.count` now consult READY index definitions and use one exact-value index to narrow candidates when the query contains a compatible predicate. The original complete JSON_QUERY plan is still evaluated for every candidate, and the original key selector is enforced before match pagination/counting.
- The index cursor and primary-value reads share one LMDB transaction snapshot. Index catalog listing now accepts explicit transaction handles, so query planning works inside write/read transaction snapshots, including uncommitted index updates.
- Unsupported predicates, wildcard/array paths, OR/NOT-only expressions, missing indexes and stale/unavailable index metadata retain the authoritative primary-key scan fallback. No index intersection/union, range/prefix planning or multi-value indexes were added.
- Added runnable example `examples/dblm/08_query_index_planner.fl` and tests #48–#53 for STRING equality plus AND/selector filtering, NUMBER/BOOL typed equality, OR/wildcard fallback, pagination ordering, explicit write-transaction visibility and before/after scan-index equivalence.
- Validation: Native build passed; focused DBLM `dblm[1-5,7-53]` passed 52/52; JSON_QUERY regression `json[44-50]` passed 7/7; docs generation passed (89 sections); runnable planner example compiled and executed; host `__EMSCRIPTEN__` syntax check and `make -n fleditor-wasm` source-manifest check passed. Actual Emscripten build and full FlatL suites were not run in this environment.
- See [Stage883 DBLM JSON_QUERY index planner](stage883-dblm-json-query-index-planner.md).


## Stage884 — DBLM multi-index intersection

Implemented conservative intersection of up to eight READY scalar JSON-path indexes for safe equality predicates under AND-only ancestry. Catalog reads, index lookups and primary values share one LMDB read snapshot; explicit transactions reuse their own snapshot. Candidate keys are intersected, restored to bytewise primary-key order, and checked by the full JSON_QUERY evaluator.

- Validation Stage884: Native build passed; DBLM focused regression `dblm[1-5,7-58]` passed 57/57; JSON_QUERY regression `json[44-50]` passed 7/7. Actual Emscripten linking and full FlatL suites were not run.


## Stage885 — DBLM selectivity-aware index planning

Added a cheap equality-cardinality probe using LMDB `mdb_cursor_count()` on the matching secondary-index key. For two or more candidate indexes, the planner estimates each set in the same snapshot and orders intersection from smallest to largest. Unique indexes naturally estimate at most one result. Single-index lookup retains its streaming path without an estimate. If the estimate cannot be safely obtained, the planner falls back to the primary-key scan. Full JSON_QUERY evaluation remains authoritative.

- Added runnable example `examples/dblm/10_selectivity_aware_query.fl`.
- Added tests #59–#62 for differing cardinalities, zero matches, explicit write snapshots and unique-index participation.
- Validation: Native build passed; focused DBLM `dblm[1-5,7-62]` passed 61/61; JSON_QUERY regression `json[44-50]` passed 7/7; `make docs jwt=0 tls=0` passed (89 sections); example compiled and executed; host `__EMSCRIPTEN__` syntax check and `make -n fleditor-wasm` source-manifest check passed. Actual Emscripten linking and full FlatL suites were not run in this environment.
- See [Stage885 DBLM selectivity-aware index planning](stage885-dblm-selectivity-aware-planner.md).


## Stage886 — DBLM Adaptive Intersection & Early Termination

- A zero-cardinality equality estimate now short-circuits a multi-index AND query before opening lookup cursors or allocating candidate storage.
- Intersection candidates now retain only primary keys; JSON payloads are fetched after reduction through the same effective LMDB transaction snapshot. This avoids copying every payload into temporary heap allocations.
- Subsequent index posting scans stop as soon as every current candidate has been observed. Each intersection pass compacts the candidate array and frees rejected keys immediately.
- The public DBLM API, full JSON_QUERY verification, selector/order/pagination semantics, candidate cap and transaction snapshot behavior remain unchanged.
- Added DBLM test #63 for skewed posting sets, large JSON payloads, final-value retrieval and pagination.
- Validation: Native build and plugin shared-library build passed; focused DBLM `dblm[1-5,7-63]` passed 62/62; JSON_QUERY regression `json[44-50]` passed 7/7; `make docs jwt=0 tls=0` passed (89 sections); host `__EMSCRIPTEN__` syntax check and `make -n fleditor-wasm` source-manifest check passed. Actual Emscripten linking and full FlatL suites were not run in this environment.
- See [Stage886 DBLM adaptive intersection plan](stage886-dblm-adaptive-intersection.md).


## Stage887 — DBLM Merge-Based Intersection

- Replaced per-posting binary search with a forward merge cursor over LMDB's bytewise-sorted duplicate keys and the already-sorted candidate array.
- The merge scan stops as soon as it passes the final candidate or has found every candidate, avoiding unnecessary duplicate traversal.
- Replaced the per-candidate integer membership flag with a compact bitset for each intersection pass. The candidate struct now stores only the key pointer and key length; the bitset is released after compaction.
- Candidate order remains bytewise sorted through compaction; full JSON_QUERY evaluation, selector semantics, pagination and transaction snapshots remain unchanged.
- Added DBLM test #64 for late-position candidates, ensuring the merge cursor advances correctly across posting keys before matching and preserves result order/count.
- See [Stage887 DBLM merge-based intersection](stage887-dblm-merge-intersection.md).


## Stage888 — DBLM Packed Candidate Arena

- Replaced one heap allocation per candidate key with a geometrically grown packed byte arena and offset/length descriptors.
- Removed redundant candidate sorting because LMDB duplicate traversal already provides bytewise order; merge intersection and final record reads resolve keys through the arena.
- Added test #65 with 50 long keys to exercise arena growth, multi-index results, ordering and count.
- Validation: Native build and plugin shared-library build passed; focused DBLM `dblm[1-5,7-65]` passed 64/64; JSON_QUERY regression `json[44-50]` passed 7/7; documentation generation passed (89 sections).
- Host `__EMSCRIPTEN__` syntax check and `make -n fleditor-wasm jwt=0 tls=0` source-manifest check passed. Actual Emscripten linking and full FlatL suites were not run.


## Stage890 — DBLM adaptive intersection strategy

- Added three membership strategies for multi-index intersections: inline 64-bit bitmap for at most 64 candidates, heap bitmap for dense larger sets, and a compact survivor arena for very sparse passes.
- Representation selection uses the candidate count, average key length, and the actual survivor ratio observed in the previous pass, bounded by the next index's exact posting cardinality. The first pass conservatively uses bitmap membership because no overlap observation exists yet.
- Sparse survivors are copied into a compact key arena with offset descriptors; dense survivors are marked in a bitmap and compacted in place. Allocation or overflow failure retains the safe primary-scan fallback.
- Added DBLM tests #66–#68 for tiny, dense and skewed/long-key intersections. Added `test/bench/dblm_adaptive_intersection.sh` and performance case #34 for uniform, dense and highly skewed distributions.
- No public API or persistent index format changes. Native and WASM compile the same planner source.

### Stage891 — DBLM intersection cost-model calibration

- Reworked the adaptive membership cost comparison to model the allocations and descriptor work that actually differ between sparse and bitmap passes. Sparse cost includes its bounded geometric position-vector capacity plus survivor descriptor compaction; bitmap cost includes bitmap bytes plus a full candidate-descriptor pass.
- Removed primary-key-length weighting: both modes share the same packed key arena, so key bytes are not a per-pass membership allocation. The first intersection remains conservative (bitmap) because no observed overlap ratio is available; later passes use the measured survivor ratio and exact posting cardinality bound.
- Added DBLM test #69: three correlated indexes with long primary keys. It exercises a dense first pass followed by a selective sparse pass and verifies exact find/count results and ordering.
- Added `test/bench/dblm_intersection_matrix.sh` and performance case #35. The matrix compares 2/4/8 indexes with short keys and 2/4 indexes with long keys; it reports result counts and five-query elapsed times.
- Validation: focused DBLM tests through #69, JSON_QUERY regressions, performance cases #34/#35, native build, docs generation and Emscripten-conditional syntax/source-manifest checks. No full FlatL suite; no actual Emscripten build unless `emcc` is available.


### Stage892 — DBLM intersection runtime telemetry

- Added opt-in `dblm_trace=1` diagnostics for Native and WASM builds. Default builds compile all telemetry counters and output code out.
- With runtime variable `FLAT_DBLM_TRACE=1`, multi-index queries report selected index count, initial/final candidates, pass count, inline/sparse/heap-bitmap strategy counts, peak estimated temporary candidate storage, and fallback status. The memory figure covers candidate descriptors, packed key arena, and membership storage; it is not process RSS.
- Added `test/bench/dblm_intersection_telemetry.sh` to verify both sparse and bitmap strategies and peak memory reporting against the 2/4/8-index matrix.
- No public API or persistent format changes.

## DBLM JSON_QUERY planner explain — Archive 893

- Added opt-in `DBLM-EXPLAIN` diagnostics to diagnostic DBLM builds. It reports
  safe equality hints, matching index status, selected index order and exact
  posting cardinality estimates, per-pass candidate counts and selected
  sparse/inline-bitmap/heap-bitmap strategy, and selected primary-scan/empty
  result decisions.
- Explain is enabled with `make rebuild dblm_trace=1` plus
  `FLAT_DBLM_EXPLAIN=1`; output goes to stderr. Existing
  `FLAT_DBLM_TRACE=1` summary remains independent.
- No public API, persistent format, planner eligibility or query semantics
  changed. Full JSON_QUERY evaluation remains authoritative.
- Added DBLM test #70 and runnable example
  `examples/dblm/11_query_planner_explain.fl`.

## Stage894 — DBLM structured query planner explanation

- Added `dblm.explain(dbOrTransaction, keysSelector, query) -> OBJECT`.
- The structured result reports `plan`, `reason`, and selected `indexes`; each
  index entry includes its name, JSON path, planner order, and posting estimate.
- Multi-index estimates are gathered from one read snapshot and sorted using
  the same selectivity ordering as query execution. Single-index plans report
  estimate `-1` because the normal path streams its posting list.
- The API validates the selector but does not execute the query or scan
  primary records. Full JSON_QUERY evaluation remains authoritative in
  `find`/filtered `count`.
- Added test #71 and runnable example
  `examples/dblm/12_query_planner_explain_api.fl`; retained diagnostic test #70.
- No persistent format changes.

## Stage895 — DBLM secondary-index integrity check

- Added `dblm.indexCheck(dbOrTransaction, name) -> OBJECT`, a read-only two-pass consistency check using one LMDB snapshot.
- The report includes `valid`, checked primary records, expected and actual posting totals, missing postings, and orphan/stale postings. A stale posting can be counted in both directions.
- The check validates READY catalog state and expected LMDB DUPSORT configuration, supports DB and explicit transaction handles, and sees uncommitted writes in a write transaction.
- Added DBLM test #72 and runnable example `examples/dblm/13_index_integrity_check.fl`.
- No automatic repair and no persistent format changes.


## Stage896 — DBLM atomic secondary-index rebuild

- Added `dblm.indexRebuild(db, name) -> BOOL` for an existing READY secondary index.
- Rebuild clears and repopulates the existing named DBI in one LMDB write transaction; the catalog definition and READY marker remain intact.
- Readers retain their old LMDB snapshot while rebuild is in progress and observe the replacement only after commit.
- Any failure aborts the transaction, preserving the previously committed index contents, including on unique-key conflicts.
- `dblm.indexBuild()` remains idempotent and continues to leave READY indexes unchanged.
- Added DBLM test #73 for unique/non-unique rebuilds, lookup results, integrity checks, and continued set/delete maintenance.
- No persistent format changes and no automatic repair in `indexCheck()`.


## Stage897 — DBLM transaction-local index catalog cache

- Explicit write transactions lazily cache validated secondary-index definitions from their own LMDB snapshot on the first `set`/`del`.
- Subsequent writes in the same transaction reuse the cache instead of rescanning the catalog.
- Cache storage is allocated on demand and released on commit, abort, or runtime teardown.
- The cache is transaction-local, avoiding stale cross-transaction definitions after index schema changes.
- No public API or persistent format changes.
- Added DBLM test #75 covering batch writes, updates/deletes, integrity, schema changes between transactions, and abort behavior.


## Stage901 — DBLM range and prefix index lookup

- Added `dblm.indexLookupPrefix(dbOrTransaction, name, prefix, limit?, offset?)` and `dblm.indexLookupRange(dbOrTransaction, name, start, end, limit?, offset?)`. Both return primary keys from READY secondary indexes and preserve the caller's LMDB transaction snapshot.
- Prefix lookup uses `MDB_SET_RANGE` and stops as soon as the ordered index key no longer begins with the requested STRING prefix. An empty prefix matches all STRING postings.
- Range lookup is inclusive and bytewise over STRING index values. Results follow encoded index-value order and primary-key duplicate order. Numeric and BOOL range comparisons remain unsupported; exact typed lookups are unchanged.
- Both APIs support pagination and multi-value indexes without scanning primary records.
- Added DBLM test #80 for prefix/range boundaries, ordering, pagination, empty prefix, multi-value postings and write-transaction visibility/rollback. Added `examples/dblm/16_range_prefix_index_lookup.fl`.
- Validation: Native build passed; DBLM tests `dblm[1-77,79-80]` passed 78/78. Test #78 was not rerun in this environment because its integration target requires the TF-PSA Crypto archive; it had passed in the user's previous Stage900 validation. Actual Emscripten/WASM build was not run.
- See [Stage901 — DBLM Range and Prefix Index Lookup](stage901-dblm-range-prefix-index-lookup.md).


## Archive 902 — DBLM Index Union Planning

- Added conservative union planning for a single OR node under AND-only ancestry when both OR arms have a safe direct-property scalar equality and matching READY indexes.
- Candidate primary keys from both posting lists are sorted and deduplicated before full JSON_QUERY evaluation; selectors, ordering, pagination and count semantics remain unchanged.
- Explicit transaction snapshots are reused. Missing branch indexes or unsupported OR shapes fall back to the primary scan.
- `dblm.explain()` reports `multi_index_union`; tests #81 and #82 cover union, overlap deduplication and fallback.
- See [Stage902 — DBLM Index Union Planning](stage902-dblm-index-union-planning.md).


## Stage903 — DBLM online secondary-index rebuild (approved design checkpoint)

- User-approved API: `dblm.indexRebuildStart(db, name)` creates a new online rebuild or resumes the persisted incomplete rebuild; repeated calls are create-or-resume and do not reset progress or create duplicate shadow indexes.
- `dblm.indexRebuildStep(db, name, batchSize)` advances a bounded batch under caller control.
- `dblm.indexRebuildStatus(db, name)` is optional/read-only and can be called at any time. With an active READY index and no pending rebuild it reports `READY`, `rebuilding: false`, `progress: 100`; an incomplete rebuild reports its persisted state/progress; a missing index is distinct.
- `dblm.indexRebuildStop(db, name)` stops an active rebuild and cleans temporary resources. `dblm.indexRebuildDrop(db, name)` discards a persisted incomplete/paused rebuild. Both preserve the active READY index and are idempotent.
- Existing synchronous `dblm.indexRebuild(db, name)` remains compatible and resumes/drives an incomplete online rebuild to completion; otherwise it performs a complete rebuild.
- `dblm.open()` discovers and retains incomplete rebuild state but does not automatically process batches. The application controls resume and scheduling.
- The active READY index remains readable and maintained during shadow construction. Durable delta journaling captures concurrent inserts/updates/deletes; finalization replays deltas and atomically publishes the shadow index through catalog metadata.
- Stage903 was delivered as the design checkpoint and froze the user-approved contract; implementation was subsequently delivered in Stage904 below. See [Stage903 — DBLM Online Secondary-Index Rebuild](stage903-dblm-online-index-rebuild.md).


## Stage904 — DBLM online secondary-index rebuild implementation

- Implemented the Stage903-approved API: `indexRebuildStart`, `indexRebuildStep`, `indexRebuildStatus`, `indexRebuildStop`, and `indexRebuildDrop`; the existing synchronous `indexRebuild` now create-or-resumes and drives the online workflow to completion.
- Added persisted LMDB rebuild metadata, generation-scoped shadow/source/delta DBIs, scan cursor checkpoints, same-transaction write journaling, bounded delta replay, unique-index validation, and atomic catalog publication using catalog format v3 physical DBI names. Legacy catalog v1/v2 entries remain readable.
- Normal writes continue maintaining the active index and append latest-value/tombstone journal entries while a rebuild is pending. Old reader snapshots continue resolving the prior physical DBI; new readers resolve the published generation. Unique shadow indexes use DUPSORT during construction and are validated before publication.
- Fresh environment open marks persisted rebuilds PAUSED without advancing batches and reclaims unreferenced internal index generations. `Stop` accepts active BUILDING work; `Drop` also accepts PAUSED work. Both preserve the active READY index.
- Added `test/cases/dblm/083_online_index_rebuild` and `examples/dblm/18_online_index_rebuild.fl`; updated native DBLM docs and generated docs.
- Targeted validation: Stage904 native build completed with `jwt=0`; DBLM tests 1–40 passed (39/39), 41–72 passed (32/32), and 73–77 plus 79–83 passed (10/10), for 81/81 DBLM tests passing. Test #78 could not link because the local TF-PSA archive `bin/tf-psa-crypto-native/core/libtfpsacrypto.a` is unavailable. Test #83 also passed five consecutive runs after reader-snapshot and transaction-snapshot status, restart-recovery, unique-index post-rebuild writes, incremental Step completion, count checks, and catalog-v3 index-drop checks were added.
- `make -s jwt=0 tls=0 docs` passed and regenerated the documentation site (89 sections). The runnable example `examples/dblm/18_online_index_rebuild.fl` compiled and ran; `indexCheck` reported a valid rebuilt index. Full DBLM suite was not completed in this environment because test #78 requires the missing TF-PSA archive. WASM validation remains pending because `emcc` is unavailable in this environment.
- See [Stage903 plan](stage903-dblm-online-index-rebuild.md) for the approved contract.


## Stage905 — DBLM cost-based linear query planner

- Added read-only JSON_QUERY AST inspection APIs so the DBLM planner can traverse boolean nodes and retrieve safe scalar-equality predicates without duplicating parser logic.
- Added recursive lowering into a post-order linear instruction stream: `index_scan` creates a candidate slot; `union` and `intersection` combine two input slots into a new slot. AND may retain one indexed child as a safe superset when the other side is unindexed; OR requires safe plans for both sides. NOT and unsupported predicates remain residual evaluator work.
- Added iterative slot execution shared by `dblm.find()` and filtered `dblm.count()`. Candidate sets are sorted, deduplicated and combined while preserving primary-key ordering. Consumed child slots are released after their parent operation. Each slot is limited to 262,144 keys and all live slots share a 64 MiB candidate-memory budget; unavailable metadata, allocation failure, or limit overflow falls back to primary scan.
- Equality-leaf cardinalities are exact posting counts from the active LMDB snapshot. Composite estimates use `left * right / totalRecords` for AND and `left + right - left * right / totalRecords` for OR, clamped to valid bounds. These are cost/explain estimates only; full JSON_QUERY evaluation remains authoritative. The total record count is read only when a composite operation exists.
- Extended `dblm.explain()` with `operations` and `estimatedCount`, retaining the existing `plan`, `reason`, and `indexes` compatibility fields. Operation records expose `op`, `slot`, `left`, `right`, `index`, `path`, and `estimate`.
- Added DBLM test #84 for `(A OR B) AND (C OR D)` and `A OR (B AND C)`, explain operation order and slot dependencies, find ordering, and filtered count. Added runnable example `examples/dblm/19_cost_based_linear_query_plan.fl` and the Stage905 design note.
- Validation: native `bin/flvm` and `bin/flc` builds passed with `jwt=0`; DBLM tests 1–47 passed (46/46), and tests 48–77 plus 79–84 passed (36/36), for 82/82 available DBLM tests passing. Test #78 remains unavailable locally because `bin/tf-psa-crypto-native/core/libtfpsacrypto.a` is absent. The runnable Stage905 example compiled and executed successfully. `make -s jwt=0 tls=0 docs` passed and generated 89 documentation sections. WASM was not validated because `emcc` is unavailable in this environment.
- See [Stage905 — DBLM Cost-Based Linear Query Planner](stage905-dblm-cost-based-linear-query-planner.md).


## Stage906 — DBLM EXPLAIN ANALYZE

- Added `dblm.explainAnalyze()` as a JSON-only query-analysis API. It executes the query once and reports the chosen plan, estimated and actual candidate cardinalities, final match count, and execution metrics without returning records or keys.
- The plan and execution share one LMDB read snapshot; explicit transactions reuse the caller's snapshot.
- Added DBLM test #85 and `examples/dblm/20_query_planner_explain_analyze.fl`.
- Stage906 targeted validation covered tests #71, #84, and #85 (3/3), Native build and documentation generation. The full DBLM suite and WASM build were not completed in that stage.

## Stage907 — DBLM bulk delete and database lifecycle APIs

- Added `dblm.delWhere()`, `dblm.delPrefixKeys()`, `dblm.clear()`, and `dblm.reset()` with transactional deletion and secondary-index maintenance. `clear()` preserves index definitions and READY status; `reset()` removes public records, index definitions, and rebuild metadata while keeping the same environment path usable.
- Added tests #86–#90 for bulk deletion, index consistency, clear/reset persistence, busy-handle/transaction rejection, and reset during online rebuild.
- Stage907 deferred planner-backed `delWhere()` candidate selection and all Native/FLEditor usage examples to subsequent stages.

## Stage908 — DBLM planner-aware bulk delete

- Integrated `dblm.delWhere()` with the Stage905 cost-based linear planner. READY scalar equality indexes can produce `index_scan` candidates and compose them through `union`/`intersection`; the complete JSON_QUERY evaluator remains authoritative.
- Planning, posting reads, primary-record verification, candidate-key collection, and deletions share the same write transaction. Candidate keys are collected before mutation so index cursors are not invalidated during posting traversal.
- The key selector is applied to candidates. If no complete safe plan exists or bounded candidate materialization cannot complete, partial candidates are discarded and the operation falls back to a primary scan in the same write transaction.
- Deletion still uses the normal `flat_dblm_del()` path, so READY secondary indexes are maintained atomically. Any failure aborts the write transaction.
- Added tests #91 and #92 for nested AND/OR linear plans, selector isolation, index consistency, residual predicates, and unsupported-OR primary-scan fallback.
- Validation: Native `bin/flvm` rebuild passed; focused DBLM tests `dblm[71,84-92]` passed 10/10; `make -s docs jwt=0 tls=0` passed and generated 89 documentation sections. The broader suite and WASM build were not run.
- See [Stage908 plan](stage908-dblm-planner-aware-bulk-delete.md).

## Stage920 — DBLM online rebuild journal telemetry

- Extended `dblm.indexRebuildStatus()` and `dblm.indexRebuildStep()` status objects with `journalEntries` and `journalBytes`.
- `journalEntries` counts distinct primary keys in the active rebuild's delta DBI. `journalBytes` is the exact logical encoded footprint (primary-key bytes plus journal-value bytes, including update/delete markers), not an estimate of LMDB page or filesystem usage.
- Stage920 initially computed telemetry by scanning the delta DBI. Stage921 persisted the exact counters in rebuild metadata v2, so new-format status reads are O(1); old v1 metadata is scanned once when resumed/upgraded.
- Repeated writes to the same primary key replace its journal value; deletes remain one-byte tombstones until replay. No journal entry is discarded and no write-pressure limit is introduced in this measurement stage.
- Added DBLM test #111 and matching Native/FLEditor example `24_rebuild_journal_telemetry.fl`. Updated native DBLM docs, generated docs, Stage915 audit follow-up, and the roadmap.
- Validation: `gcc -std=c11 -D_GNU_SOURCE -Iinclude -Iexternal/lmdb/liblmdb -fsyntax-only src/lib/mod_dblm.c src/lib/flat_dblm_runtime.c` passed; `make -j2 flvm`, `make -j2 flc`, and `make -j2 tools` passed; focused `dblm[111]` passed; `dblm[73,83,90,104-111]` passed 11/11; `make docs` and `node --check docs/doc_site/js/doc-data.js` passed. Full suite and WASM/browser validation were not run; `emcc` availability was not established in this stage.
- Stage921 follow-up: persisted journal counters and optional per-rebuild entry/byte caps now provide synchronous lossless write rejection. Physical LMDB page/storage amplification, aggregate multi-index budgets, and map-full recovery remain separate work.

## Stage921 — DBLM bounded online rebuild journal

- Added `rebuildJournalMaxEntries` and `rebuildJournalMaxBytes` to `dblm.open(path, options?)`. Both default to `0` (unlimited) to retain compatibility; explicit limits are environment-wide and must match across shared handles.
- Added transactionally persisted journal counters in rebuild metadata v2, with backward decoding and lazy accounting upgrade for v1 in-progress rebuilds.
- Writes/deletes preflight all affected pending rebuild journals before mutating active indexes or primary records. Over-limit operations fail with `dblm.rebuild.journal_limit`; no journal entry is dropped, and the rejected operation leaves an explicit transaction unchanged.
- Latest-value-wins replacement is accounted by subtracting the previous delta footprint and adding the new encoded value; delete tombstones are counted. Replay refreshes the counters atomically with its batch.
- Added tests #112–115 and `examples/dblm/25_rebuild_journal_limits.fl` plus FLEditor mirror. Updated native docs, FLEditor example index, Stage915 audit follow-up and roadmap.
- Validation: `make -j2 tools` passed; `gcc -std=c11 -D_GNU_SOURCE -Iinclude -Iexternal/lmdb/liblmdb -fsyntax-only src/lib/mod_dblm.c src/lib/flat_dblm_runtime.c test/cases/dblm/078_registry_concurrent_first_open/dblm_registry_concurrency_test.c` passed; `bin/run_tests 'dblm[73,83,90,104-115]' -v -e -b -c` passed 15/15; `bin/run_tests 'dblm[78]' -v -e -b -c` passed 1/1; final focused `dblm[112-115]` passed 4/4; `make docs` and `node --check docs/doc_site/js/doc-data.js` passed; `examples/dblm/25_rebuild_journal_limits.fl` compiled and ran successfully. Full suite and WASM/browser validation were not run; `emcc` availability was not established.

## Stage922 — DBLM LMDB storage and map-capacity telemetry

- Added `dblm.storageStats(db)` returning `mapSize`, `dataFileBytes`, `usedBytes`, `freeMapBytes`, `pageSize`, `lastPage`, `lastTxnId`, `maxReaders`, `numReaders`, and primary-DB-only `mainBranchPages`, `mainLeafPages`, `mainOverflowPages`, and `mainEntries`.
- `dataFileBytes` is the logical length of `data.mdb`; `usedBytes` estimates the LMDB page extent `(lastPage + 1) * pageSize`; `freeMapBytes` is remaining map extent clamped at zero. These are distinct from live payload bytes and from the logical `indexRebuildStatus().journalBytes` counter.
- Audited map-full recovery boundaries: DBLM still propagates `MDB_MAP_FULL` and does not transparently retry implicit writes or explicit transactions. Automatic map growth is intentionally deferred because environments are shared process-wide and remapping requires coordinated quiescence of active transactions/cursors/readers and cross-process handling.
- Added DBLM test #116 for the new telemetry before and after primary-record writes.
- Validation: C syntax check passed for `mod_dblm.c`, `flat_dblm_runtime.c`, `native_registry.c`, and `native_dispatch.c`; Clang Native `flvm` rebuild passed; focused `dblm[116]` passed 1/1. The first GCC `make -j2 tools` attempt exceeded the 300-second execution window; it was not counted as a successful build. Full suite and WASM/browser validation were not run.
- Added `examples/dblm/26_storage_stats.fl` and the matching FLEditor example/README entry; the Native example compiled and ran with `dblm-storage-stats-ok`.

## Stage923 — DBLM safe process-local LMDB map growth

- Added `dblm.mapGrow(db, newMapSize) -> BOOL`. It permits equal-size no-op and larger mappings, rejects shrinking with `dblm.mapGrow.not_larger`, and rejects remapping with any active LMDB transaction using `dblm.mapGrow.busy`.
- Added transaction lifecycle wrappers for every runtime LMDB begin/commit/abort. The registry tracks active transactions and a temporary environment reference. `mapGrow` holds the registry mutex over the no-active check and `mdb_env_set_mapsize()`, preventing a new transaction from racing into the remap interval.
- Multiple DBLM handles for the same process-wide environment are supported. The shared-handle test verifies all handles observe the new map; a later successful write persists the larger capacity across close/reopen.
- Explicitly retained manual recovery semantics: no automatic retry/replay after `MDB_MAP_FULL`. `mapGrow` is process-local; other processes must adopt persisted growth after `MDB_MAP_RESIZED` using LMDB's zero-size map-size adoption. DBLM cross-process refresh remains unimplemented.
- Added tests #117–120 for shared-handle growth/persistence, active explicit transaction rejection, no-shrink behavior, and active implicit cursor rejection. Added Native/FLEditor example `27_map_grow.fl`.
- Validation results are recorded below after the final focused regression and docs checks.

### Stage923 validation results

- Rebuilt Native `flvm` with Clang and DBLM enabled: PASS. (`make flvm CC=clang CFLAGS='-O0 -g0 -std=c11 -Iinclude -D_GNU_SOURCE -pthread -Wall -Wextra -DFLAT_WITH_DBLM=1 -DFLAT_WITH_DBSL=1 -DFLAT_WITH_DOM=1 -DFLAT_WITH_RE=1'`)
- Focused new and adjacent rebuild/storage regression: `bin/run_tests 'dblm[112-120]' -v -e -b -c` — PASS 9/9.
- Existing transaction, cursor, map-size option and shared-environment regressions: `bin/run_tests 'dblm[1,9,11,12,15,18,88,89,94-103,106,107]' -v -e -b -c` — PASS 20/20.
- Concurrent first-open regression: `bin/run_tests 'dblm[78]' -v -e -b -c` — PASS 1/1 (28.1 seconds).
- Native example `examples/dblm/27_map_grow.fl`: compiled and ran; output ended with `dblm-map-grow-ok`.
- `make docs`: PASS; `node --check docs/doc_site/js/doc-data.js`: PASS.
- Full suite, WASM build, browser/FLEditor runtime validation, and cross-process `MDB_MAP_RESIZED` adoption were not run/implemented.


## Stage924 — DBLM coordinated map-growth policies

- Extended `dblm.mapGrow(db, newMapSize, mode?, timeoutMs?)`. Mode `0` (`noActivity`) preserves immediate busy failure; mode `2` (`wait`) waits for process-local transactions to finish normally without blocking new begins, then performs the remap under the registry mutex. Mode `1` (`force`) is reserved and currently returns `dblm.mapGrow.force_not_implemented` until safe invalidation is implemented.
- Added timeout handling (`0` means indefinite wait), `dblm.mapGrow.timeout`, caller-owned transaction/cursor detection (`dblm.mapGrow.self_busy`), and a safe unsupported result for blocking waits on single-threaded Emscripten when transactions remain active.
- Added a cross-platform timed condition-wait primitive to `flat_sync.h`.
- Added tests #121–124; #124 uses two independent DBLM runtime instances and a real native thread to validate timeout and normal wait completion. Stage923 tests #117–120 remain regression coverage.
- Cross-process `MDB_MAP_RESIZED` adoption, `force` invalidation, and expanded occupancy telemetry remain follow-up work. Validation results will be appended after focused tests and docs generation.

### Stage924 validation results

- Rebuilt Native `flvm` and `flc` with Clang and DBLM enabled: PASS. The LMDB source emitted its existing unused-parameter warning in `mdb_env_close_active`; no DBLM build errors.
- Rebuilt `bin/run_tests`: PASS.
- Focused DBLM regression `bin/run_tests 'dblm[112-124]' -v -e -b -c`: PASS 13/13.
- Test #124 uses two independent `FlatDblmRuntime` instances sharing one process-wide LMDB environment and real native threads. It verifies a timed-out wait leaves the map size unchanged, a later wait succeeds after transactions commit, and another transaction can begin while wait mode is waiting: PASS.
- Native examples `examples/dblm/27_map_grow.fl` and `examples/dblm/28_map_grow_modes.fl` compiled and ran successfully; outputs ended with `dblm-map-grow-ok` and `dblm-map-grow-modes-ok`.
- `make docs`: PASS (89 sections); `node --check docs/doc_site/js/doc-data.js`: PASS.
- WASM/FLEditor build and browser validation were not run because `emcc` is unavailable in this environment. Full test suite was not run.


## Stage925 — DBLM force map growth and transaction invalidation

- Implemented `dblm.mapGrow(db, newMapSize, 1)` as a destructive process-local force strategy. It discovers all registered `FlatDblmRuntime` instances sharing the global LMDB environment, closes their cursors, aborts explicit transactions, and discards uncommitted writes before resizing.
- Added a short DBLM native-operation gate: force blocks new DBLM native calls and waits for calls already in progress to leave before invalidating handles. This is not a task pause/resume mechanism. Runtime destruction/registration is coordinated with the force window.
- Added transaction and cursor invalidation tombstones. Later operations on invalidated handles return `dblm.resize.force.started`. A preflight count compares registered runtime transactions/cursor-owned transactions with the process-wide active transaction count; if any transaction cannot be accounted for, force fails with `dblm.mapGrow.force.busy` before aborting the known set.
- Added test #125 covering transactions in separate runtime instances and a separate native thread, cursor invalidation, rollback of uncommitted writes, and successful map growth. Added test #126 covering the public FlatL panic reason. Test #127 verifies the in-flight native-operation gate. Test #128 verifies safe rejection of a foreign-thread write transaction and successful retry after its owner commits.
- Added Native/FLEditor example `29_map_grow_force.fl`.
- Cross-process `MDB_MAP_RESIZED` adoption and additional occupancy percentage telemetry remain follow-up work. Validation results will be appended after focused regression and documentation generation.

### Stage925 validation results

- Rebuilt Native `flvm` with Clang and DBLM enabled: PASS. The only emitted compiler warning remains the existing unused `excl` parameter in vendored LMDB `mdb_env_close_active`.
- Rebuilt/used `bin/run_tests`; focused DBLM tests `bin/run_tests 'dblm[112-128]' -v -e -b -c`: PASS 17/17.
- Core transaction/cursor regression `bin/run_tests 'dblm[1-20]' -v -e -b -c`: PASS 19/19.
- Force integration #125 repeated 10 times: PASS. Native-operation gate #127 repeated 5 times: PASS. Foreign-thread writer safety #128 repeated 5 times: PASS.
- Native examples `27_map_grow.fl`, `28_map_grow_modes.fl`, and `29_map_grow_force.fl` compiled and ran successfully; their outputs ended with `dblm-map-grow-ok`, `dblm-map-grow-modes-ok`, and `dblm-map-grow-force-ok`.
- `make docs`: PASS (89 sections); `node --check docs/doc_site/js/doc-data.js`: PASS.
- WASM/FLEditor build and browser validation were not run because `emcc` is unavailable in this environment. Full test suite was not run.

## Stage926 — DBLM resize lifecycle events and state snapshot

- Added process-wide, generation-scoped event-source identities for DBLM environments. `task.spawnFor(db, 'dblm', event, #handler)` resolves the local DB handle to that identity, so task VMs that open the same environment subscribe to the same event source within their owning FlatRuntime.
- `dblm.mapGrow()` now records one lifecycle snapshot and publishes `started` followed by exactly one terminal `finished` or `error` event for each non-no-op attempt that passes handle/size validation. All events use the common payload `{resizeId, mode, status, oldMapSize, newMapSize, errMsg}`; `newMapSize` is the requested size and `errMsg` is null when no error occurred.
- Added `dblm.resizeState(db)` to read the current/most-recent snapshot without blocking. Concurrent resize requests for one environment are rejected with `dblm.mapGrow.resize_busy`.
- Added regression #129 and Native/FLEditor example `30_resize_events.fl`.
- `dblm.waitResize(db, timeoutMs?)` remains a follow-up because it needs a scheduler-native wait/wakeup protocol with lost-wakeup protection. Event delivery in this stage uses the existing event broker in the FlatRuntime owning the resize task; cross-FlatRuntime fan-out and cross-process refresh remain out of scope.
- Validation results are recorded below after the final focused suite and documentation generation.

### Stage926 validation results

- Rebuilt Native `flvm` and `flc` with Clang and DBLM enabled; existing vendored LMDB warning remains the only compiler warning.
- Focused DBLM regression `bin/run_tests 'dblm[112-129]' -v -e -b -c`: PASS 18/18.
- Core transaction/cursor regression `bin/run_tests 'dblm[1-20]' -v -e -b -c`: PASS 19/19.
- Resize lifecycle integration #129 repeated five additional times: PASS 5/5.
- Native `dblm.resizeState()` smoke program verified `idle` before resize and `finished` afterward, with the old/new byte sizes and `errMsg = null`.
- `make docs`: PASS (89 sections); `node --check docs/doc_site/js/doc-data.js`: PASS.
- WASM/FLEditor build and browser validation were not run because `emcc` is unavailable. Full suite was not run. `dblm.waitResize()` remains unimplemented pending scheduler-native wait/wakeup integration.


## Stage927 — DBLM fully qualified resize event names

- Updated DBLM lifecycle publication to use event names `resize.started`, `resize.finished`, and `resize.error` under source kind `dblm`. The payload `status` remains `started`, `finished`, or `error`.
- Updated regression #129, Native/FLEditor examples, and DBLM documentation to subscribe using the qualified names.
- Validation results are recorded below after the focused test and docs runs.

### Stage927 validation results

- Rebuilt Native `flvm` and `flc` with Clang and DBLM enabled: PASS. The only compiler warning remains the existing unused `excl` parameter in vendored LMDB.
- Focused DBLM lifecycle regression `bin/run_tests 'dblm[129]' -v -e -b -c`: PASS 1/1; the test subscribes using all three fully qualified event names and confirms delivery of `resize.started` and `resize.finished`.
- `make docs`: PASS (89 sections); `node --check docs/doc_site/js/doc-data.js`: PASS.
- WASM/FLEditor browser validation and the full test suite were not run.


## Stage928 — DBLM scheduler-native waitResize

- Added `dblm.waitResize(db, timeoutMs?)` with a task-record waiter keyed by environment event source ID and `resizeId`.
- Waiters park through the scheduler and wake on a direct terminal-resize signal or a scheduler-managed timeout; this is independent of `task.spawnFor()` event queue delivery.
- Added a bounded, generation-keyed terminal completion history checked atomically during waiter registration, plus per-task terminal snapshot storage. This prevents lost completion notifications and preserves the exact result if a later resize starts before the waiter resumes.
- Timeout returns the common resize snapshot with `status = "timeout"` and does not cancel the underlying resize.
- Regression #130 covers a timed wait followed by successful terminal wakeup while `mapGrow(..., wait)` is coordinated with an external transaction thread.
- Validation results are recorded below after the final focused suite and documentation generation.

### Stage928 validation results

- Rebuilt Native `flvm`, `flc`, and `run_tests` with Clang and DBLM enabled: PASS. The only compiler warning remains the existing unused `excl` parameter in vendored LMDB.
- Compiled `examples/dblm/31_wait_resize.fl` with Native `flc`: PASS.
- Scheduler integration regression #130 repeated five times: PASS 5/5. It verifies immediate `idle`, timeout with `errMsg = null`, and terminal `finished` delivery while the resize is waiting on a transaction owned by a separate native thread. The test subscribes only to `resize.started`, so the waiter's wakeup does not depend on a terminal application event subscription.
- Focused DBLM resize/query regression `bin/run_tests 'dblm[112-130]' -v -e -b -c`: PASS 19/19.
- Core DBLM transaction/cursor regression `bin/run_tests 'dblm[1-20]' -v -e -b -c`: PASS 19/19.
- `make docs`: PASS (89 sections); `node --check docs/doc_site/js/doc-data.js`: PASS.
- WASM/FLEditor browser validation was not run because `emcc` is unavailable. The full suite was not run.


## Stage929 — DBLM WASM warning cleanup and cross-thread force audit

- Guarded the wait-only monotonic clock helper and locals so Emscripten single-thread builds do not compile unused declarations. Emscripten pthread builds use `clock_gettime(CLOCK_MONOTONIC)` for timeout accounting.
- Audited foreign-thread write `force`: LMDB `MDB_NOTLS` permits synchronized read-only transactions to span threads but does not transfer write-transaction ownership. Retained `dblm.mapGrow.force.thread_busy`; cooperative owner-thread cancellation is not a guaranteed force if the owner does not reach a safe point. A pinned writer actor would require a separate architecture change.
- No new `storageStats()` fields were added because the current API already exposes map capacity, file length, page extent, reader metadata, and primary-DB statistics. Cross-process resize/adoption remains out of scope.

### Stage929 validation results

- `make rebuild-native CC=clang -j2`: PASS. The only compiler warning is the existing unused `excl` parameter in vendored LMDB.
- Emscripten single-thread macro compile probe for `src/lib/flat_dblm_runtime.c`: PASS with no warnings. Emscripten pthread macro compile probe: PASS with no warnings. These are host Clang preprocessor/syntax probes, not a real `emcc` link/build.
- `CC=clang bin/run_tests 'dblm[128]' -v -e -b -c`: PASS 1/1.
- `CC=clang bin/run_tests 'dblm[124-130]' -v -e -b -c`: PASS 7/7.
- `make docs`: PASS (89 sections); `node --check docs/doc_site/js/doc-data.js`: PASS.
- Full suite not run. Actual Emscripten build/browser validation not run because `emcc` is unavailable.


## Stage930 — DBLM storage statistics percentages

- Added `usedPercent` and `freePercent` to `dblm.storageStats()`, derived from the existing `usedBytes`, `freeMapBytes`, and `mapSize` snapshot without additional LMDB calls. Percentages are complementary and bounded to 0–100; both are `null` if `mapSize` is zero.
- Added DBLM regression #131 and updated Native/FLEditor storage-stats examples, native API metadata, and DBLM documentation.

### Stage930 validation results

- `make rebuild-native CC=clang -j2`: PASS. The only compiler warning remains the pre-existing unused `excl` parameter in vendored LMDB (`mdb.c:6583`).
- `CC=clang bin/run_tests 'dblm[131]' -v -e -b -c`: PASS 1/1.
- `CC=clang bin/run_tests 'dblm[116-131]' -v -e -b -c`: PASS 16/16.
- Native and FLEditor `26_storage_stats.fl` examples: compile PASS; Native example runtime PASS.
- `make docs`: PASS (89 sections); `node --check docs/doc_site/js/doc-data.js`: PASS.
- Full suite not run. Actual Emscripten build/browser validation not run because `emcc` is unavailable in this environment.


## Stage931 — DBLM storage statistics FLEditor discovery

- Added `dblm/26_storage_stats.fl` to the FLEditor example picker manifest and kept the editor copy byte-identical to the Native example.
- Updated the FLEditor examples index and DBLM README to explain `usedPercent` / `freePercent` as page-extent indicators, not live payload occupancy.
- Added `fleditor-dblm-docs-smoke` and included it in `test-mjs`; the existing examples smoke also requires the storage statistics sample.

### Stage931 validation results

- `make fleditor-dblm-docs-smoke`: PASS.
- `make fleditor-examples-smoke`: PASS (79 manifest files; imported TCP handlers and Stop control checked).
- `node --check test/fleditor/dblm_docs_smoke.mjs`: PASS.
- FLEditor examples manifest JSON parse: PASS.
- Built `flc`, `fbdump`, and `flatl` with Clang to run the example-picker smoke; the only compiler warning was the existing unused `excl` parameter in vendored LMDB (`mdb.c:6583`).
- No runtime or WASM behavior changed; browser/WASM execution was not run.


## Stage932 — DBLM broad regression and boundary validation

- Extended `test/bench/dblm_planner_vs_scan.sh` to cover 1%, 10%, 49%, 50%, 51%, and 90% selectivity. Each indexed and primary-scan path continues to be checked independently against the generated expected count through `explainAnalyze()`, `recordsMatched`, and `dblm.count()`. The benchmark now opens each environment with an explicit 64 MiB map by default, configurable through `FLAT_DBLM_COMPARE_MAP_SIZE`, so larger benchmark datasets do not measure the 1 MiB new-environment default.
- Added DBLM regression #132: nested JSON_QUERY wildcard expansion over 1,024 values, including 600 matching scalar values in one record; `dblm.count()` and `dblm.find()` must return the record once, not once per matching nested value.
- Added `test/fleditor/wasm_dblm_smoke.mjs` and `fleditor-wasm-dblm-smoke`; the focused test is also included in `fleditor-wasm-test` and exercises DBLM KV, transactions, indexes, wildcard expansion, find, bulk deletion, storage statistics, map growth, clear, and reset in the actual Emscripten module.
- No runtime/API behavior, planner budgets, LMDB map semantics, cross-process behavior, or persistence architecture changed.

### Stage932 validation results

- Native build: `make -j2 CC=clang all`: PASS. Existing vendored LMDB warning remains (`mdb.c:6583`, unused `excl` parameter).
- DBLM cases #1–#131 and #132: PASS when run in focused ranges (`1–39`, `40–77`, `78–131`, and `132`); 131 discovered DBLM cases total. A single unpartitioned `bin/run_tests dblm -v -e` invocation stalled after case #77 in this environment, so all cases were rerun successfully in separate ranges.
- JSON suite: PASS 52/52, including nested wildcard expansion beyond 1,024 values.
- DBLM planner benchmark `perf[36]`: PASS across 1%, 10%, 49%, 50%, 51%, and 90%; indexed and scan actual counts, `recordsMatched`, and independent `dblm.count()` values matched the exact expected counts (40, 409, 2007, 2048, 2088, 3686 for 4,096 rows). An 8,192-row run also passed all six selectivities (81, 819, 4014, 4096, 4177, 7372). The initial 8,192-row attempt with the LMDB 1 MiB default hit `MDB_MAP_FULL` during index build; setting the benchmark map to 64 MiB resolved the setup limit. An exploratory 16,384-row run passed through 50% but exceeded the 300-second execution window before all selectivities completed, so it is not counted as a full pass.
- DBLM adaptive-intersection and cost-matrix benchmarks `perf[34–35]`: PASS.
- Native LMDB probe suite (`CC=clang sh test/lmdb/run_all_probes.sh native`): PASS, including standard/WRITEMAP transactions, map growth, clean-close recovery, forced-process crash recovery, transaction-phase crash matrix, mmap/msync, and file locking.
- Concurrent registry-open case #78: PASS 10/10 repeated runs. DBLM lifecycle cases #124–#130: PASS 5/5 repeated runs each (35/35 executions). Native C integration tests for mapGrow wait/force/gate/foreign-writer and resize event/waitResize: PASS.
- `node --check test/fleditor/wasm_dblm_smoke.mjs`: PASS; `make -n fleditor-wasm-dblm-smoke dblm=1 jwt=0 tls=0`: PASS for source-manifest/target wiring. Actual Emscripten/Node and browser/WASM execution was not run here; user will perform it with their `emcc` toolchain. LMDB IndexedDB persistence and cross-process resize remain out of scope.

## Stage935 — DBLM primary-key tags and typed key indexes (planned)

The approved design is recorded in [Stage935 plan](stage935-dblm-key-tag-indexes.md). This is a planning checkpoint only; Stage934 does not contain the implementation. The plan specifies persistent `keyTagMode` compatibility, Boolean/Integer/String key-segment syntax, `#` opt-out keys, one typed `MDB_DUPSORT` key-tag DBI, ordered integer range lookup, collision-verified string hashing, `$key` integration in DBLM JSON_QUERY, native `json.*` rejection reason `json.query.key.not_supported`, resumable backfill, atomic index maintenance, and million-key benchmarks. Remaining format details (integer width/canonicalization, field byte rules, empty/repeated segments, and exact binary encoding) must be finalized before implementation.

## Stage941 — DBLM primary-key Key Tags segment parser

Implemented a standalone typed primary-key segment parser in `src/lib/flat_dblm_key_segments.[ch]`. It validates Boolean (`field`), signed-int64 (`field=integer`), and UTF-8 String (`field:value`) segments; enforces the Stage940 ASCII field grammar; rejects empty segments/values, malformed integer forms, invalid UTF-8, embedded NUL, and reserved `*`; deduplicates repeated identical typed tags; and supports leading-`#` opt-out after global NUL/wildcard validation. The parser retains up to 256 distinct tags and does not impose a new total primary-key length cap. DBLM write integration, LMDB index maintenance, backfill, and query execution remain unimplemented.

Tests: DBLM case 137 (`test-dblm-key-segments`) is added. See [Stage941 plan](stage941-dblm-key-segment-parser.md) for finalized rules and validation status.

## Stage942 — DBLM Key Tags AST matcher

Implemented `src/lib/flat_dblm_key_match.[ch]`, a standalone evaluator joining Stage940 expressions with Stage941 parsed key tags. Predicates are type-specific; `exists` checks any tag type; Boolean tags represent presence/true; Integer and String positive comparisons use any matching typed value; and `!=` is defined as absence of an equal typed value for multi-valued fields. AND/OR/NOT use short-circuit logic. Invalid tag structures, AST node references/shapes, and excessive/cyclic evaluation depth return stable evaluator errors. No DBLM API, scan, planner, LMDB index, or backfill integration is included. See [Stage942 plan](stage942-dblm-key-tags-matcher.md).

## Stage943 — DBLM Key Tags query integration (scan-only)

Implemented the first DBLM integration for the Stage940–942 components. `dblm.find(db, keyQuery, jsonQuery, limit, offset)` and filtered `dblm.count(db, keyQuery, jsonQuery)` now dispatch no-filter aliases (`*`, `=*`), exact selectors (`=name`), prefix selectors (`=name/*`), inclusive ranges (`=[a..z]`), and Key Tags expressions. Key Tags expressions are evaluated against primary-key segments by the Stage941 parser and Stage942 matcher during a correctness-first primary scan. The outer combination is always Key Tags AND JSON_QUERY; `jsonQuery == '*'` bypasses JSON_QUERY predicate evaluation so key-only queries can count non-JSON values. Existing JSON-only index planning remains active. Legacy selector spellings `prefix*` and `[a..z]` remain accepted as aliases to avoid breaking existing scripts. No persistent `keyTagMode`, Key Tags DBI, posting maintenance, backfill, or Key Tags index planner is included. DBLM case 139 covers dispatch, selectors, key-only queries, hybrid AND semantics, pagination/result order, and `#` opt-out. See [Stage943 plan](stage943-dblm-key-query-integration.md).

### Stage943 validation results

- Native DBLM regression suite: PASS 138/138, executed in three bounded ranges (`1–26`, `27–77`, `78–139`). The split avoids the long single-invocation stall previously observed in this environment.
- New DBLM case 139: PASS; exercises `*` / `=*`, exact / prefix / inclusive range dispatch, Key Tags-only predicates, nested Boolean logic, Key Tags + JSON_QUERY outer-AND behavior, find result ordering, and `#` opt-out. It also confirms key-only count/find over a non-JSON UTF-8 value.
- Stage940 parser, Stage941 segment parser, and Stage942 matcher standalone tests: PASS under Clang `-std=c99 -Wall -Wextra -Werror`.
- Native `flatl` and `flvm` build: PASS for the Stage943 integration. The repository still emits unrelated existing warnings in `native_dispatch.c`, `mod_dbsl.c`, and vendored LMDB; the new DBLM integration's format-truncation warnings were removed.
- Emscripten/WASM build and runtime were not run in this environment. No Key Tags persistent metadata, LMDB tag index, backfill, or Key Tags query planner was added.


## Stage944 — DBLM Key Tags write validation and keyTagMode foundation

Implemented `keyTagMode` 0/1 as a persistent DBLM environment setting in the reserved `__flat_dblm_keytag_settings_v1` DBI. Mode 0 is the default; mode 1 validates all existing primary keys when first enabled and validates each new `dblm.set()` key with the Stage941 segment parser before any write transaction begins. A leading-`#` key remains an opt-out. Reopening a mode-1 database with mode 0 is rejected, and handles sharing an active environment must request the same mode. The settings record is versioned and persists mode 0 as well as mode 1. No Key Tags posting DBI, backfill, READY state, or planner was added; Stage943 scan evaluation remains the query path. Cases 140–147 cover valid mode-1 persistence, invalid writes, valid/invalid legacy-key upgrade, mode mismatch, reset persistence, option bounds, and shared-environment mismatch. See [Stage944 plan](stage944-dblm-key-tag-write-validation.md).


## Stage945 — DBLM Key Tags index foundation and atomic posting maintenance

Advanced the settings record from Stage944 `FKT1`/version 1 to `FKT2`/version 2 (with in-place upgrade support and safe rejection by older binaries) and implemented three persistent internal DBIs: `__flat_dblm_keytags_v1` (`MDB_DUPSORT` postings), `__flat_dblm_keytag_hash_v1` (`MDB_DUPSORT` 128-bit hash buckets), and `__flat_dblm_keytag_records_v1` (full canonical tag values by stable ID). Hash buckets are collision-checked against complete canonical bytes, including long String values. With `keyTagMode: 1`, `set` adds idempotent postings, `del` removes them, and streaming `delPrefixKeys`/`delWhere`/`clear` remove postings in their existing write transaction. Explicit transaction abort rolls back primary records, postings, and dictionary allocations together. `reset` recreates the three DBIs and resets IDs while preserving mode configuration. Mode 0 remains unchanged; `#` opt-out keys produce no postings. Updated internal descriptor accounting to six DBIs. Stage943 scans remain the query source of truth; no backfill, READY state, or posting-based planner was added. Cases 148–153 exercise atomic maintenance/abort, indexed and streaming bulk deletion, clear/reset, mode-0 isolation, no-backfill upgrade behavior, canonical values larger than LMDB maximum key size, and the Stage944 settings-record upgrade. See [Stage945 plan](stage945-dblm-key-tag-posting-maintenance.md).

## Stage946 — DBLM Key Tags incremental backfill and READY publication

Implemented the persistent Key Tags backfill workflow. `dblm.keyTagRebuildStart(db)` creates or resumes KTB1 metadata; `dblm.keyTagRebuildStep(db, batchSize)` advances a bounded primary-key scan and atomically commits postings, cursor and counters; `dblm.keyTagRebuildStatus(db)` reports NOT_FOUND/BUILDING/READY. The cursor survives close/reopen and Start resumes it. Existing Stage945 write/delete posting maintenance runs throughout backfill, making the scan an idempotent repair pass without a second delta journal. READY is published in the final batch transaction. Reset removes the backfill metadata together with the postings generation while preserving `keyTagMode`. Cases 154–155 cover restart/resume, live writes/deletes, raw-LMDB posting verification, atomic READY, and reset/rebuild.

### Stage946 validation results

- DBLM regression suite: PASS 154/154 available cases, run in bounded ranges (`1–77`: 76/76; `78–100`: 23/23; `101–125`: 25/25; `126–155`: 30/30). Case #6 is absent from the suite.
- New case #154: PASS; upgrades legacy mode-0 records to mode 1, starts a one/two-row bounded backfill, mutates records while rebuilding, closes/reopens the environment, resumes from the durable cursor, and verifies posting/dictionary counts and READY metadata directly through LMDB.
- New case #155: PASS; verifies `dblm.reset()` clears the backfill metadata and a new rebuild can publish READY again in the same mode-1 environment.
- Native Clang build: PASS (`bin/flc`, `bin/flatl`, `bin/flvm`). Existing vendored LMDB warning remains (`mdb.c:6583`, unused `excl`).
- GCC strict syntax checks: PASS for `flat_dblm_runtime.c` and `mod_dblm.c` with POSIX/XOPEN feature macros and `-Wall -Wextra -Werror` (suppressing the pre-existing unused-parameter warning).
- Documentation generation: PASS (`make docs CC=clang`, 89 sections).
- Emscripten/WASM build and runtime were not run; `emcc` is unavailable in this environment.

### Stage951 — DBLM Adaptive Cross-Index Intersection

Implemented adaptive intersection for sorted, unique DBLM candidate sets. When one set is at least eight times larger than the other, the planner probes the larger set by binary search while compacting the smaller set in place, avoiding a third candidate descriptor array and key arena. Balanced sets retain the linear sorted-merge path. The shared helper is used by Key Tags AND planning, JSON linear-plan intersections, and Key Tags/JSON cross-index intersection. `dblm.explainAnalyze()` adds an operation-level `strategy` field (`sparse_binary_probe` or `sorted_merge` for cross-index intersection; `none` for other operations). Complete residual predicates and selector checks remain authoritative. Case #160 covers a 1:10 skew and verifies find/count/delWhere; case #158 now also asserts the balanced merge strategy.


### Stage952 — DBLM Streaming Multi-Way Index Intersection

Implemented a bounded streaming cross-index path for conjunctions of positive Key Tags atoms. The planner materializes the JSON secondary-index candidate set once, then streams each eligible Key Tags posting list and binary-probes posting keys against that sorted set using a temporary bitmap. Surviving descriptors are compacted in place after each atom, so no complete Key Tags candidate array or third intersection result is allocated. Streaming supports `exists`, Boolean true, Integer comparisons except `!=`, inclusive Integer `between`, and String equality under AND-only trees. OR, NOT, Boolean false, and unsupported expressions preserve the Stage950/951 materialized planner and fallback. `find`, filtered `count`, and `delWhere` share the helper under one LMDB snapshot. `explainAnalyze()` reports `mixed_index_streaming_intersection`, `streaming_posting_probe`, posting keys examined, candidates before/after, temporary bitmap bytes, and `estimateKnown=false` for the deliberately unmaterialized Key Tags source. Cases #157–159 cover compatibility and tight candidate budgets, #160 retains sparse-probe coverage, #161 tests multi-atom streaming, and #162 tests balanced sorted-merge fallback.

### Stage952 validation results

- DBLM suite: PASS 161/161 available cases, executed in bounded ranges (`1–77`: 76/76; `78–120`: 43/43; `121–162`: 42/42). Case #6 is absent.
- New case #161: PASS; two Key Tags AND atoms stream into JSON candidates and are checked through find/count/explainAnalyze/delWhere.
- New case #162: PASS; balanced non-streamable Key Tags OR retains the sorted-merge path.
- Regression #27 selector escaping: PASS.
- Native Clang build: PASS. WASM link/runtime not executed because `emcc` is unavailable.


### Stage953 — DBLM Cursor-to-Cursor Streaming Intersection

Added a runtime primitive that opens two READY JSON equality-index posting cursors in the same LMDB snapshot and merge-walks their sorted primary-key values. Matching keys are fetched from the primary DBI only after the two cursors agree, then passed to the existing complete query evaluator in primary-key order. This avoids materializing either posting list and bypasses `queryMaxCandidates` for a two-leaf AND plan; `find`, filtered `count`, offset/limit, selector checks and residual JSON evaluation retain their existing semantics. More complex/deeper plans continue using the bounded Stage905+ candidate executor. `dblm.explainAnalyze()` reports plan `cursor_streaming_intersection`, reason `two_sorted_index_cursors_merged`, operation `cursor_intersection`, and strategy `cursor_merge`. Case #163 exercises ordered results, pagination, count, explain telemetry, and a candidate cap of one.

### Stage953 validation results

- DBLM suite: PASS 162/162 available cases, executed in bounded ranges (`1–77`: 76/76; `78–120`: 43/43; `121–163`: 43/43). Case #6 is absent.
- New case #163: PASS; two JSON equality cursors intersect without candidate materialization under `queryMaxCandidates: 1`; verifies result order, offset/limit, count, and `explainAnalyze()` strategy.
- Regression cases #27 and #64: PASS.
- Native Clang build: PASS. Strict GCC syntax validation and documentation generation are recorded with the archive validation.
- Emscripten/WASM build and runtime were not run because `emcc` is unavailable in this environment.


### Stage954 — DBLM Multi-Way Cursor Merge

Extended Stage953's two-cursor primitive to N-way merge for pure AND trees of READY JSON scalar equality indexes. `flat_dblm_index_intersect_many()` opens one duplicate-posting cursor per leaf in the same LMDB snapshot, advances every stream below the current maximum primary key, and emits a primary record only when all cursor values agree. It stops when any stream is exhausted or the query callback requests early termination. The planner uses this path only when the complete lowered plan is a pure intersection tree of index scans; OR, Key Tags, and mixed operations retain the bounded executor. Memory is O(number of cursors), independent of candidate cardinality, and the path bypasses `queryMaxCandidates`. `find()` and filtered `count()` preserve ordering, selectors, residual JSON evaluation, offset/limit, and explicit transaction semantics. `explainAnalyze()` reports `cursor_streaming_intersection` for two inputs and `cursor_streaming_multiway_intersection` for three or more; each leaf exposes `cursorReads`, and the root exposes `mergeSteps`. Cases #163–164 verify two- and three-cursor execution, including the candidate cap of one.

### Stage954 validation results

- DBLM suite: PASS 163/163 available cases, executed in bounded ranges (`1–77`: 76/76; `78–120`: 43/43; `121–151`: 31/31; `152–164`: 13/13). Case #6 is absent.
- Case #164: PASS; three READY equality cursors, ordered results, pagination, count, zero-match behavior, explicit transaction visibility/abort, and per-cursor telemetry.
- Case #163: PASS; two-cursor regression plus cursor read and merge-step telemetry.
- Native Clang build: PASS; existing vendored LMDB warning at `mdb.c:6583` (`unused parameter excl`).
- GCC strict syntax validation: PASS (`-Wall -Wextra -Werror`, with the pre-existing vendored warning suppressed).
- Documentation generation: PASS (`make gen_doc_site`, 89 sections).
- Emscripten/WASM build and runtime were not run because `emcc` is unavailable in this environment.


### Stage956 — DBLM Key Tags Multi-Way JSON Cursor Merge

Extended Stage955's direct mixed-index cursor path to positive Key Tags atoms that resolve to multiple canonical tag IDs. `flat_dblm_keytag_intersect_indexes_atom()` enumerates matching tag records, opens one sorted DUPSORT posting cursor per ID, and merges the streams with a bounded min-heap. Primary keys appearing in multiple matching tag streams are deduplicated before JSON membership checks. Each unique candidate is probed against all READY JSON equality-index cursors with `MDB_GET_BOTH` in the same LMDB snapshot; primary values are fetched only for final intersections. Supported standalone atoms are `field exists`, Boolean true, positive Integer comparisons, inclusive Integer BETWEEN, and String exact equality. Boolean false, `!=`, NOT, OR, compound Key Tags expressions, and JSON plans other than pure AND equality-index leaves retain the existing safe planner/fallback paths. The merge is capped at 256 tag streams; candidate and memory budgets remain enforced by the existing collector. `explainAnalyze()` reports posting entries read, unique Key Tags candidates before JSON filtering, survivors, JSON index probes, and zero temporary candidate bytes. Case #167 covers multiple tag IDs, duplicate primary keys across streams, exists, Boolean true, Integer BETWEEN/comparison predicates, ordering, find/count/explain, and explicit transaction visibility/abort.

### Stage956 validation results

- DBLM suite: PASS 166/166 available cases (`1–77`: 76/76; `78`: 1/1; `79–167`: 89/89). Case #6 is absent.
- New case #167: PASS; multi-stream heap merge, deduplication, exists, integer BETWEEN and comparison, plus explicit transaction commit/abort visibility.
- Stage955 regression cases #158, #165 and #166: PASS.
- Native Clang build: PASS; existing vendored LMDB warning at `mdb.c:6583` (`unused parameter excl`).
- Strict GCC syntax validation: PASS (`-Wall -Wextra -Werror`, DBLM runtime and native module).
- Documentation generation: PASS (`make gen_doc_site`, 89 sections).
- Emscripten/WASM build and runtime were not run because `emcc` is unavailable in this environment.


### Stage957 — DBLM Multi-Atom Key Tags Cursor Candidate Filtering

Stage957 extends the direct Key Tags + JSON equality-cursor path to selected compound `AND` expressions. A bounded AST walk selects one positive indexable atom as a safe candidate superset; a new callback parses each candidate primary key and evaluates the complete Key Tags AST before collection. This enables direct cursor probing for compounds such as `stock exists AND active = true` without weakening exact semantics. The existing Stage952 multi-String-atom streaming executor remains in place for compound trees whose selected seed is String equality. This is not yet a full N-way intersection of every Key Tags atom's posting streams; non-indexable siblings are residual AST checks.

Validation: Native Clang build PASS; DBLM tests PASS 167/167 available cases (#6 absent), in bounded ranges; Emscripten/WASM not run because `emcc` is unavailable. Case #168 covers multi-atom AND filtering and a NOT sibling. Case #161 retains the Stage952 multi-String streaming path and now uses valid FlatL intermediate-variable property access.


### Stage958 — DBLM True N-Way Key Tags Posting Cursor Intersection

Stage958 replaces Stage957's single positive Key Tags cursor seed with a true N-way intersection across all positive indexable atoms in a pure AND expression. The runtime creates a sorted posting-stream heap per atom, merges/deduplicates canonical tag-ID postings into one ordered union per atom, and uses leapfrog advancement to emit only primary keys present in every atom group. Each emitted key is then checked against every READY JSON equality-index cursor in the same LMDB snapshot. Primary values are fetched only after all groups and JSON cursors match. Working memory is bounded by the Key Tags atom count and a total 256 posting-stream cap, not candidate cardinality. Same-field conjunctions (for example `stock >= 20 AND stock <= 30`) are supported, including keys with multiple values for that field.

Only complete positive AND trees are eligible. OR, NOT, Boolean false, `!=`, unsupported leaves, more than 32 atoms, or more than 256 total matching canonical tag streams retain safe fallback behavior. The full Key Tags AST is still rechecked before candidate collection. `explainAnalyze()` retains the direct cursor plan and telemetry, with zero temporary candidate bytes.

Validation: Native Clang build PASS; strict GCC syntax validation (`-Wall -Wextra -Werror`) PASS; DBLM tests PASS 168/168 available cases in bounded ranges (#1–77: 76/76; #78: 1/1; #79–120: 42/42; #121–154: 34/34; #155–169: 15/15). Case #6 is absent. The project owner separately confirmed that the Stage959 WASM/Emscripten build and runtime pass; this environment does not have `emcc` for an independent rerun. Cases #161 and #169 cover two- and three-atom intersections; #169 also covers two JSON equality indexes, same-field multi-value predicates, ordering, counts, and explicit transaction abort.

### Stage959 — DBLM Key Tags OR Branch Cursor Union

Stage959 extends the direct Stage958 cursor executor to root `OR` expressions. The planner flattens the OR tree into disjuncts and requires every branch to have a complete safe cursor plan. Each branch independently intersects all positive Key Tags posting atoms in a pure AND tree with every eligible READY JSON equality-index cursor. Branch results are primary-key sorted and are combined through a bounded linear sorted union, deduplicating keys shared across branches without a post-merge sort. Candidate and memory budgets account for branch buffers and the merged output. Every branch's full Key Tags AST is rechecked, while existing JSON and selector validation remains authoritative. If any branch is unsupported, not fully indexable, or exceeds limits, all partial branch work is discarded and the established safe fallback is used.

`explainAnalyze()` reports strategy `keytag_json_cursor_union` under the mixed cursor-intersection plan. The telemetry distinguishes the sum of unique Key Tags candidates emitted by each branch before JSON membership filtering from the final deduplicated survivor count. Case #170 covers two branches with multi-atom Key Tags predicates, two JSON equality indexes, overlapping primary keys, ordering, find/count, explain telemetry, unsupported-branch fallback, explicit write transaction visibility/abort, and `delWhere`. Case #162 now validates the balanced OR cursor-union plan; case #160 retains sparse-probe coverage with an AND/NOT expression.

Validation: Native Clang build PASS. DBLM suite PASS 169/169 available cases (#6 absent): #1–40 = 39/39; #41–150 = 110/110; #151–170 = 20/20. OR planner regressions #81–82 PASS. The project owner separately confirmed that the Stage959 WASM/Emscripten build and runtime pass; this environment does not have `emcc` for an independent rerun.


## Stage960 — DBLM Key Tags direct hash equality lookup

Implemented direct collision-checked hash resolution for positive Boolean-true, Integer-equality, and String-equality Key Tags atoms in the single-atom and true N-way Key Tags + JSON cursor paths. Missing canonical tags yield an empty candidate group without dictionary enumeration. `field exists` and Integer range/comparison predicates retain dictionary enumeration. Persistent DBI layout and canonical encoding are unchanged. Added DBLM case #171 for String/Integer/Boolean equality, compound intersections, absent canonical tags, mixed equality/range behavior, and OR union. Validation: Native Clang build PASS; strict GCC syntax check of `flat_dblm_runtime.c` PASS; DBLM cases available in this archive PASS 170/170 (#6 is absent from this archive snapshot, while the project owner confirms it passes in their local suite); documentation generation PASS (89 sections). The Stage960 WASM/Emscripten rebuild was not independently run here because `emcc` is unavailable; the project owner confirms the existing WASM/Emscripten workflow works, and this stage changes the shared runtime source.


## Stage961 — DBLM Key Tags dictionary diagnostics

Added read-only `dblm.keyTagStats(dbOrTransaction)`. It reports Key Tags mode, canonical dictionary record count, hash dictionary entry count, posting count, canonical tags with no postings, and postings whose primary key is missing. Database handles use a read-only LMDB snapshot; transaction handles reuse their active transaction snapshot. Mode 0 is rejected. The API does not repair or mutate dictionary state. DBLM case #172 verifies retained dictionary records after deletes and explicit transaction visibility/abort.

Validation: Native Clang `make all` PASS; DBLM tests available in the uploaded archive PASS 171/171 (#6 absent from this archive snapshot; project owner confirms it passes locally); documentation generation PASS. WASM/Emscripten was not independently rebuilt here because `emcc` is unavailable; the project owner confirms the existing workflow works.


## Stage962 — DBLM Key Tags dictionary prune

Added `dblm.keyTagPrune(dbOrWriteTransaction)`. It atomically removes posting entries whose primary/tag record is missing, canonical dictionary records with no remaining postings, and stale hash mappings whose tag ID is absent or whose canonical bytes do not hash to the stored key. Returns `dictionaryRecordsRemoved`, `hashEntriesRemoved`, and `orphanPostingsRemoved`. Database handles use one owned write transaction; explicit write transactions retain ownership of commit/abort. Read-only transactions and Key Tags mode 0 are rejected. No schema, tag-ID, encoding, or READY/backfill metadata changes are made. The sweep is idempotent but scans all three Key Tags DBIs and holds the LMDB writer slot for its duration; use it as explicit maintenance rather than on the hot path. DBLM case #173 covers unused dictionary pruning, exact hash cleanup, idempotence, and explicit transaction abort. Validation: Native Clang build PASS; DBLM suite 172/172 available tests PASS (case #6 is absent from this archive snapshot; the project owner confirms it passes locally); GCC strict syntax PASS; `make gen_doc_site` PASS (89 sections). WASM/Emscripten was not rebuilt in this environment because `emcc` is unavailable; the project owner should confirm this exact stage on their WASM build.

### Stage965 — DBLM JSON Index Long Values

Stage965 makes JSON scalar-index string-key handling respect the actual LMDB environment limit returned by `mdb_env_get_maxkeysize()`. The encoded STRING key includes its one-byte type tag, so the string payload must fit with that tag inside the LMDB key-size ceiling. Oversized values are rejected with the stable diagnostic `dblm.index.value_too_long`; they are never truncated or silently omitted from a READY index.

The check is applied during scalar extraction for ordinary writes, initial index backfill, online rebuild scan/replay, and index integrity checks. A rejected `dblm.set` is detected before any index posting, rebuild journal, Key Tags posting, or primary-record mutation. A failed initial `indexBuild` aborts its write transaction and leaves the definition not READY. An online rebuild encountering an oversized value remains BUILDING until stopped or dropped. Public exact lookup keys and prefix/range lower seek bounds are checked before passing them to LMDB. Internal equality planning treats an over-limit key as impossible in a READY index (zero estimate/empty posting stream) or selects a correctness-preserving fallback for cursor intersections. The persistent catalog format and encoding of values within the LMDB limit are unchanged.

Cases #176–180 cover initial-build rollback, indexed-write atomicity, exact lookup, prefix seek, and range lower-bound rejection. Case #181 confirms that a 600-byte value still indexes and looks up successfully when it fits the environment's actual limit. Cases #176 and #177 restart the VM after the expected failure and verify the persisted primary/index state.

### Stage965 validation results

- DBLM suite: PASS 180/180 available cases, executed in bounded ranges (#6 is absent from the Stage964 source archive). Ranges: #1–32 (31/31); #33–76 (44/44); #77 (1/1); #78 (1/1); #79–80 (2/2); #81–120 (40/40); #121–144 (24/24); #145–181 (37/37).
- New cases #176–181: PASS 6/6. The failed-build test confirms the catalog definition remains not READY; the failed-write test confirms the previous primary value and index lookup remain intact.
- Native Clang `flvm` build with DBLM enabled: PASS. The only build warning is the existing vendored LMDB unused-parameter warning at `mdb.c:6583`.
- GCC strict syntax validation for `flat_dblm_runtime.c` and `mod_dblm.c` (`-Wall -Wextra -Werror`, with the existing LMDB unused-parameter warning suppressed): PASS.
- Documentation generation: PASS (`make gen_doc_site`, 89 sections).
- WASM/Emscripten build and runtime were not run because `emcc` is unavailable in this environment.


## Stage966 — DBLM Posting Intersection Optimization

The N-way Key Tags cursor intersection now uses `MDB_GET_BOTH_RANGE` to leapfrog lagging DUPSORT posting streams directly to the current maximum candidate. Each lagging atom group seeks every active tag-ID stream, removes streams that have no remaining duplicate at or after the target, and rebuilds its bounded min-heap. The sorted union, duplicate elimination, AST verification, JSON membership probes, and primary-key order are unchanged.

The intersection executor also returns borrowed primary-key views from the active LMDB read transaction instead of allocating/copying a buffer for every distinct candidate. It consumes each view before advancing that atom group again and removes the additional per-candidate copy around JSON membership and primary-record lookup. The persistent DBI layout, canonical tag IDs, posting encoding, and public APIs are unchanged.

Cases #182 and #183 cover a highly skewed exact-atom intersection and a multi-stream integer-range union with duplicate primary keys and a no-match seek termination path. The informational benchmark `test/bench/dblm_keytag_posting_seek.sh` reports both query time and `postingKeysRead`.

### Stage966 validation results

- DBLM cases #145–183: PASS 39/39.
- New skewed exact-atom case #182: PASS.
- New multi-stream range-union case #183: PASS.
- Same-build Stage965/Stage966 benchmark (seven repeated queries): 10k rows, `postingKeysRead` 10,002 → 3 (2,201 → 2,637 µs); 50k rows, 50,002 → 3 (5,700 → 2,241 µs); 100k rows, 100,002 → 3 (10,865 → 1,443 µs). The 10k result shows the fixed seek cost; at 50k and 100k the avoided posting traversal dominates. Timings are informational; posting-read counts are deterministic.
- Native GCC `flvm` and `flc` build with `jwt=0`: PASS.
- WASM/Emscripten validation was not run because `emcc` is unavailable in this environment.


## Stage967 — DBLM write-path optimization

`dblm.set()` now parses primary-key Key Tags once and reuses the owned segments for posting maintenance. Existing-key overwrites skip Key Tags dictionary/hash/posting work only after the persistent backfill state is READY; while backfill is absent, BUILDING, or PAUSED, overwrites still maintain postings so a cursor that has already passed a legacy key cannot leave it missing. Secondary-index maintenance parses old and new JSON documents once each and extracts every READY index from the shared short-lived Flat value/collection pools. The standalone extractor remains for rebuild/query paths. No public API or persistent LMDB format changes. Case #184 exercises the legacy upgrade and in-progress backfill edge case as well as repeated READY overwrites. `test/bench/dblm_write_path.sh` measures indexed overwrite batches. In five 20k-record runs per build with four READY indexes, median overwrite time was 84.42 µs on Stage966 and 49.38 µs on Stage967 (about 41.5% lower); host-load variance was visible. All 183 DBLM cases present in this archive (#1–5 and #7–184) pass; #6 is absent from this archive snapshot. Strict GCC/Clang syntax checks and the Native GCC `flvm` build pass. WASM/Emscripten was not run because `emcc` is unavailable.


## Stage968 — DBLM multi-value extraction allocation reduction

`DblmExtractedKeys` now tracks descriptor capacity separately from its live key count. The pointer and length arrays start with a small capacity and grow geometrically (doubling, with overflow guards), replacing the former pair of `realloc()` calls for every distinct extracted scalar. Per-key encoded buffers and duplicate-value semantics are unchanged; the optimization specifically reduces descriptor-array allocation/reallocation churn for array-valued JSON index paths. No public API, LMDB schema, posting encoding, or index semantics change.

Case #185 exercises a 32-distinct-value multi-value index, duplicate values within one array, overlap across records, overwrite removal/insertion, delete, and index integrity checks. `test/bench/dblm_multivalue_extraction.sh` measures repeated overwrites of a record with a configurable array (8–512 distinct values). On this host, five runs at 128 values and 2,000 overwrites measured 184.15–194.78 µs per overwrite (median 190.71 µs); this is an informational Stage968 baseline, not a before/after speedup claim.

Validation: all 184 DBLM cases present in the archive pass (#6 is absent): ranges #1–5 and #7–40 (39/39), #41–80 (40/40), #81–120 (40/40), #121–144 (24/24), and #145–185 (41/41). New case #185 passes. Native GCC `flvm`/`flc` builds pass; the required native TF-PSA-Crypto test dependency was built before rerunning cases #78 and #121–130. Strict GCC and Clang syntax checks for `flat_dblm_runtime.c` pass. WASM/Emscripten was not run because `emcc` is unavailable.


## Stage969 — DBLM multi-value hash deduplication

`DblmExtractedKeys` now uses a temporary open-addressed hash table to deduplicate encoded array-index values in expected O(1) lookup time rather than scanning all previously extracted keys. Hash matches are verified by exact length and bytes; the key array retains insertion order. The hash table grows geometrically with a 75% maximum load factor. Per-key buffers remain individually owned, and the persistent Key Tags hash/encoding, LMDB schema, and public APIs are unchanged.

Case #186 exercises 512 distinct array values plus duplicates and checks index integrity/cardinality and lookups. Targeted DBLM cases #79 and #182–186 pass (6/6). Native GCC `flvm`/`flc` builds and strict GCC/Clang syntax checks pass. The existing 128-value/2,000-overwrite benchmark measured a Stage969 median of 152.48 µs over five runs versus the recorded Stage968 median of 190.71 µs on this host (informational, approximately 24.2% lower). A broader DBLM test run exceeded the execution time limit, so no full-suite pass is claimed. WASM/Emscripten was not run because `emcc` is unavailable.


## Stage971 — DBLM Numeric Key Index Backfill & Atomic Maintenance

Completed the Stage970 numeric Key Tags foundation. Added `dblm.numericIndexBuild()`, `dblm.numericIndexBuildStep()`, and `dblm.numericIndexBuildStatus()` with persistent NIB1 cursor/progress metadata and bounded resumable batches. Integer Key Tags are encoded into the ordered `__flat_dblm_numeric_keytags_v1` DUPSORT DBI using field + zero separator + signed-order int64 bytes; primary keys are duplicate values. `set`, `del`, streaming bulk deletion, and `clear` maintain postings in the same LMDB transaction as primary records. During BUILD_REQUIRED/BUILDING, writes keep postings current so the scan is an idempotent repair pass; final READY state and metadata are committed atomically with the last batch. Explicit transaction abort rolls postings back. `clear` preserves READY; `reset` recreates the numeric DBI and resets backfill state. Query planner integration for numeric range/BETWEEN is intentionally deferred to Stage972.

Validation: DBLM #1–77 PASS 76/76 (#6 absent); #78–144 PASS 59 cases, while #78, #124, #125, #127–130, and #133 could not link due to missing `bin/tf-psa-crypto-native/core/libtfpsacrypto.a`; #145–195 PASS 51/51. Total 186 DBLM cases passed; eight auxiliary cases were blocked by the missing dependency. Native GCC `make flvm flc jwt=0` PASS. GCC and Clang strict syntax checks for runtime/native dispatch PASS. WASM/Emscripten was not run because `emcc` is unavailable.


## Stage972 — DBLM Numeric Range Query Planner Integration

Integrated ordered numeric Key Tags B-tree seeks into the query planner for signed-int64 `>`, `>=`, `<`, `<=`, and inclusive `between`. Integer equality remains on the collision-checked Key Tags hash dictionary. Numeric lookup reads the NIB1 READY marker from the caller's LMDB transaction snapshot; disabled, absent, BUILDING, or PAUSED numeric indexes return to the existing dictionary-based Key Tags path. The range cursor seeks directly to the lower bound (or the field's signed minimum for upper-only scans), checks the exact field prefix and composite-key length, and stops at the inclusive/exclusive upper boundary. Duplicate primary keys from multi-valued fields are deduplicated by the candidate set. The same numeric lookup is used by materialized Key Tags plans and the streaming Key Tags/JSON-index intersection. Existing AND/OR safety rules remain: AND may retain a safe indexed superset, OR requires both branches, and NOT remains residual. The full Key Tags AST and JSON_QUERY are re-evaluated for every candidate.

Case #196 covers signed negative/zero/positive values, all four comparison operators, inclusive BETWEEN boundaries, strict boundaries, multi-value duplicate candidates, field-prefix separation (`stock` vs `stock2`), OR union, AND with residual NOT, mixed JSON-index intersection, explicit write transaction visibility/abort, and live set/delete after READY. Cases #156, #167, #194, and #195 were rerun as regression coverage.

Validation: Native Clang `make -j2 CC=clang flvm flc jwt=0` PASS. Strict GCC and Clang syntax checks for `flat_dblm_runtime.c` and `mod_dblm.c` (`-Wall -Wextra -Werror`) PASS. Documentation generation PASS (`make docs`, 89 sections). Targeted DBLM cases #156, #167, and #194–196 PASS 5/5. A full DBLM run before the final streaming-path reuse change passed 187 cases and had 8 cases blocked by the missing native TF-PSA-Crypto archive (`bin/tf-psa-crypto-native/core/libtfpsacrypto.a`); the final streaming-path change was covered by targeted #196 and regression #156/#167. WASM/Emscripten was not run because `emcc` is unavailable.


## Stage973 — DBLM Numeric Index Benchmark & Optimization

Added `test/bench/dblm_numeric_keytag_range.sh`, comparing identical integer Key Tags datasets with numeric indexing disabled/enabled across 1%, 10%, 50%, and 90% range selectivities. It rebuilds Key Tags in both environments, builds the numeric DBI only in the enabled environment, warms each query path, validates known result counts, and reports planner/execution counters and average query latency. The benchmark showed a selectivity/cardinality crossover rather than a stable threshold: at 100k rows and five measured rounds, numeric B-tree averaged 9.21 ms vs 10.63 ms at 1%, 19.34 ms vs 18.53 ms at 10%, 62.92 ms vs 56.84 ms at 50%, and 97.84 ms vs 102.35 ms at 90%. A separate 20k run showed different crossover behavior. No fixed adaptive threshold was introduced because no reliable range-cardinality estimate exists and a heuristic could regress other distributions.

Optimized numeric range lookup: shared `FLAT_DBLM_KEY_TAG_FIELD_MAX` (255 bytes) across stored Key Tags parsing and query parsing; uses a bounded stack seek buffer instead of heap allocation for field prefix/seek buffers; pre-encodes the inclusive BETWEEN upper bound once per lookup; and avoids a redundant 8-byte comparison for lower-bound-only `>`/`>=` scans. Added case #197 for `INT64_MIN`, `INT64_MAX`, strict/inclusive endpoints, and full-range BETWEEN. Numeric indexing remains opt-in and exclusive to primary-key Key Tags; no JSON Index or persistent DBI format changes.

Validation: cases #156, #167, #194–197 PASS 6/6; benchmark ran at 4,096, 20,000, and 100,000 rows with all expected counts verified. Strict GCC and Clang syntax checks for runtime and Key Tags parser sources PASS. Native Clang `flvm`/`flc` build PASS (one pre-existing unused-parameter warning in bundled LMDB). WASM/Emscripten not run because `emcc` is unavailable.

The full DBLM suite was also attempted with `bin/run_tests dblm -e -b -c`, but this execution session reached its 20-minute tool limit while the runner was entering the next case after #77; it produced no final suite summary, so no complete-suite result is claimed for Stage973. The targeted regression set above completed normally. The user's external Native/WASM validation remains the platform confirmation.


## Stage974 — DBLM Numeric Index Planner Observability

Added a top-level `keyTags` object to `dblm.explainAnalyze()` with `strategy`, `numericIndexUsed`, `numericIndexState`, `postingsRead`, `candidatesBefore`, `candidatesAfter`, and `fallbackReason`. Numeric range lookup now returns its snapshot-local state (DISABLED, NOT_FOUND, BUILDING, PAUSED, READY) alongside the existing execution/fallback return code. Candidate telemetry is preserved through Key Tags AND intersections and OR unions. Posting counts include the actual posting entries visited by the selected numeric B-tree or dictionary fallback; candidatesBefore is the pre-dedup posting count and candidatesAfter is the unique Key Tags candidate count. The analyzer collects these counters during the existing execution and does not rerun the query.

Corrected a Stage972 planner dispatch gap: the internal BETWEEN opcode (`compare == 6`) was not included in the numeric-range dispatch condition, so inclusive BETWEEN used dictionary postings even when the numeric index was READY. Both materialized Key Tags planning and streaming Key Tags filtering now route BETWEEN through the numeric B-tree. Case #198 verifies READY BETWEEN and strict-greater numeric execution, NOT_FOUND/BUILDING/disabled-index dictionary fallbacks, and a READY mixed JSON cursor-stream plan that reports numeric-index READY while accurately showing `numericIndexUsed = false`. It also verifies posting/candidate counters and identical query results across paths. When the direct JSON cursor stream is chosen, a separate state-only read uses the same planner transaction snapshot rather than opening a second transaction.

Validation: case #198 PASS. Native Clang build PASS. GCC/Clang strict syntax checks PASS. Documentation generation PASS. Targeted regression set #156, #167, #194–198 is run before packaging. WASM/Emscripten validation depends on the user's available toolchain.

Final Stage974 targeted regression run: cases #85, #156–158, #167, and #194–198 PASS 10/10. Native Clang and GCC build targets completed; strict GCC and Clang syntax checks passed for the modified DBLM runtime/module sources; `make docs` passed (89 sections). The full DBLM suite was not rerun in this stage; the user confirmed the previous stage's full suite passes. WASM/Emscripten is not available in this environment.


## Stage975 — DBLM Numeric B-tree + JSON Cursor Intersection

Integrated the READY numeric Key Tags B-tree into the direct mixed Key Tags/JSON cursor path for a single positive signed-int64 range or inclusive BETWEEN atom. Numeric postings are ordered by `(field, numeric value, primary key)`, so the executor collects the bounded numeric-side primary keys, sorts them bytewise, deduplicates multi-valued duplicates, and probes the READY JSON equality cursors. It fetches each surviving primary record from the same LMDB transaction snapshot and re-evaluates the complete Key Tags AST and JSON query. The numeric temporary buffer and candidate result set share the caller's candidate/byte budget; overflow abandons the direct plan for the established safe fallback. Disabled, NOT_FOUND, BUILDING, and PAUSED states continue to use dictionary postings. Multi-atom Key Tags intersections remain on their existing dictionary-stream executor and accurately report `numericIndexUsed=false` while exposing the snapshot-local READY state.

Case #198 now verifies READY numeric/JSON cursor intersection, all three numeric-index fallback states, and the multi-atom dictionary-stream fallback. New case #199 verifies numeric BETWEEN, strict range endpoints, duplicate primary keys from multi-valued numeric tags, JSON membership probes, and posting/candidate telemetry.

Validation: DBLM cases #85 and #156–199 PASS 45/45, including the direct numeric/JSON cursor path and dictionary fallbacks. Strict GCC and Clang `-Wall -Wextra -Werror` syntax checks pass for `flat_dblm_runtime.c` and `mod_dblm.c` with the full DBLM/DBSL/RE/DOM feature defines. Native Clang `flvm`, `flc`, `run_tests`, and the `list` plugin build pass with DBLM enabled (HTTP/DOM/RE/DBSL modules disabled for this focused build); the layout, monitoring, and monitoring-settings Node smokes pass using the uploaded Linux Node resolver. `make docs` passes (89 sections). `emcc` is unavailable here, so no WASM or full `test-mjs` result is claimed; the user's Makefile and Linux Node resolver changes are preserved unchanged.


## Stage976 — DBLM Numeric B-tree for Multi-Atom JSON Cursor Intersections

Extended the direct cross-root Key Tags/JSON equality-cursor executor. When a positive AND expression contains exactly one signed-int64 range/BETWEEN atom and the numeric Key Tags index is READY in the caller's LMDB transaction snapshot, the numeric B-tree supplies candidates even when the AND expression contains additional Key Tags atoms. Numeric postings are sorted and deduplicated by primary key before JSON equality cursor probes. The callback re-evaluates the complete Key Tags AST, so all additional AND atoms remain exact filters without attempting to merge the value-ordered numeric DBI stream with primary-key-ordered dictionary streams. The numeric posting buffer and callback candidate set share the query's candidate/byte budget. Disabled, NOT_FOUND, BUILDING, and PAUSED states retain the established dictionary-stream path; numeric candidate-buffer overflow also discards the numeric attempt and falls back to that path. Multiple numeric range atoms remain on the existing dictionary-stream executor.

Case #198 now verifies READY numeric-B-tree use for a multi-atom AND plus JSON cursor intersection, in addition to its single-atom state fallbacks. Case #200 covers inclusive BETWEEN and strict `>` with an additional integer equality atom, multi-valued primary-key deduplication, JSON equality cursor membership, and BUILDING fallback. Case #199 retains Stage975 single-atom regression coverage.

Validation: DBLM cases #85 and #156–200 PASS 46/46, including existing Key Tags streaming/OR regressions, Stage975 single-atom numeric/JSON intersection, Stage976 multi-atom numeric/JSON intersection, unavailable-index fallback, multi-range fallback, and numeric candidate-budget fallback. Strict GCC and Clang `-Wall -Wextra -Werror` syntax checks pass for `flat_dblm_runtime.c` and `mod_dblm.c` with the full DBLM/DBSL/RE/DOM feature defines. Native Clang `flvm`, `flc`, `run_tests`, and the `list` plugin build pass with DBLM enabled (HTTP/DOM/RE/DBSL modules disabled for this focused build); the layout, monitoring, and monitoring-settings Node smokes pass. `make docs` passes (89 sections). The full DBLM suite selected 199 cases but the execution session reached its 20-minute tool limit after case #77, so no complete-suite result is claimed here. Node is available but `emcc` is not; no WASM or full `test-mjs` result is claimed. The user's Makefile, Linux Node resolver, and toolchain edits from the Stage975 base remain unchanged.


## Stage977 — DBLM Numeric B-tree for Multiple Range Predicates

Implemented support for multiple positive numeric range/BETWEEN atoms in the direct multi-atom Key Tags AND + JSON equality-cursor path. The first positive numeric range drives the bounded numeric B-tree candidate scan; the existing callback re-evaluates the complete Key Tags AST, including all additional numeric ranges on the same or different fields. This avoids merging value-ordered numeric postings or holding multiple large candidate buffers. Candidate-budget overflow and non-READY numeric states retain the established dictionary-stream fallback. DBLM case #200 now covers same-field and cross-field multiple ranges in addition to prior strict/inclusive bounds, multi-value deduplication, JSON cursor membership, and fallback cases.

Validation: `make docs` passes (89 sections). Strict GCC `-Wall -Wextra -Werror -fsyntax-only` passes for `flat_dblm_runtime.c` and `mod_dblm.c` with DBLM/DBSL/RE/DOM feature defines. `bin/run_tests` is available, but this environment's `flvm` target did not finish compiling within repeated 5-minute build windows; therefore case #200 and the runtime DBLM suite have not yet been executed for Stage977. `emcc` is unavailable; no WASM validation is claimed.


## Stage978 — DBLM Numeric B-tree Most-Selective Range Driver

Implemented bounded posting-cardinality comparison for positive numeric range/BETWEEN atoms in the multi-atom Key Tags AND + JSON equality-cursor path. The planner measures each candidate range in the same LMDB snapshot, stops a count once it exceeds the best count so far, and uses the smallest measured range to drive the bounded numeric candidate buffer. Single-range queries avoid estimation. Full Key Tags AST rechecks, candidate/byte limits, deterministic tie-breaking, and dictionary fallback remain intact. `explainAnalyze().keyTags.postingsRead` includes the bounded estimation reads plus selected-range materialization reads. Added case #201 with a broad first range and a narrow second range under a deliberately small candidate budget; the numeric path succeeds where first-atom selection would fall back.

Validation: DBLM cases #198–201 PASS 4/4. Strict GCC and Clang `-Wall -Wextra -Werror -fsyntax-only` checks pass for `flat_dblm_runtime.c` and `mod_dblm.c`. Native `flvm`, `flc`, and `run_tests` builds pass with DBLM enabled (HTTP/DOM/RE/JWT/DBSL disabled for the focused build). `emcc` is unavailable; no WASM validation is claimed.


## Stage979 — DBLM Native + FLEditor WASM Strategy Benchmark Suite

Implemented perf-category case #202 under `test/cases/dblm/`, a strategy suite orchestrator, an isolated Native/WASM benchmark runner, and a Node Emscripten source runner. Existing DBLM benchmarks now use separate Native/WASM working directories and emit per-round samples where applicable. The suite covers primary scan versus JSON secondary index, Key Tags dictionary and exact/posting paths, numeric B-tree ranges, uniform/dense/skewed intersections, JSON multi-index matrix, numeric B-tree + JSON cursor, NOT_BUILT dictionary fallback, and candidate-budget fallback. It reports median/P95 query timings, separate index-build times, and planner metrics. Added `keyTags.temporaryBytes` to `dblm.explainAnalyze()` for temporary candidate-buffer memory. Added `make test-dblm-perf-cross-platform` to build both runtimes and run the same source suite.

Validation: Native suite at 2,000 rows/3 rounds PASS; case #202 through `bin/run_tests` PASS; DBLM cases #85 and #156–201 PASS 47/47. Strict GCC/Clang checks, shell syntax checks, Node syntax checks, and `make docs` PASS. A 10,000-row full-suite attempt exceeded the available execution window during the numeric range matrix; no complete 10K suite pass is claimed. 100K/1M profiles were not run. `emcc` is unavailable, so no FLEditor WASM runtime validation is claimed.

## Stage980 — DBLM Independent Scale Benchmark Phases

Added `FLAT_DBLM_SCALE_PHASE` modes to `test/bench/dblm_scale.sh` and perf cases
#41–44: insert-only, index-build-only, indexed-update-only, and indexed-query-
only. Setup work is excluded from the timed phase; each invocation uses a
fresh temporary LMDB database and verifies expected record counts. Updated
`test/bench/README.md` with individual selectors and row/update-size overrides.
Validation: shell syntax check PASS; Native cases #41–44 PASS 4/4 at 2,000 rows (1,000 indexed updates). Case #44 confirms the cost-based `linear_index_plan` is selected for a 1% indexed query. Native runtime, compiler, test runner, math plugin, and list plugin built successfully. The broad `make -j4` build hit the 5-minute execution limit while compiling unrelated optional dependencies; no full build or WASM validation is claimed.

## Stage982 — DBLM Skip Unneeded Old Primary-Value Reads

Implemented a lazy old-record lookup for `dblm.set()`. When Key Tags are off,
`flat_dblm_set()` no longer reads the primary DBI before index maintenance;
the index updater first reads catalog definitions and performs `mdb_get()`
only if at least one secondary index is READY. If there are no READY indexes
(including definitions that have not yet been built), the old JSON read is
skipped. Key Tags mode retains its required existence lookup. Delete and
scan-delete paths retain their existing behavior. Added DBLM #204 for no-index
overwrites, writes while an index is not READY, index build over the latest
value, and post-READY maintenance.

Validation: Clang Native build PASS; targeted DBLM regressions #111–115,
#148–155, #184, #187–201, #203–204 PASS 31/31; additional #85/#165 PASS.
Benchmark shell syntax and `make docs` PASS. New perf case #46 passes at
100K/10K (15.61 s); 500K/25K exceeded the two-minute execution limit, so no
large-scale result is claimed. Existing READY-index cases #42/#45 pass at
100K/10K (19.58 s / 15.76 s). No WASM validation is claimed.

---

## DBLM DBI lifecycle investigation — Stage983 (2026-12-14)

- Added native LMDB probe `test/lmdb/dbi_lifecycle_probe.c` and runner
  `test/lmdb/run_dbi_lifecycle_probe.sh`; registered as DBLM case #205.
- Tested active read cursors across `mdb_drop(..., 0)` and `mdb_drop(..., 1)`
  in one process (same-thread and separate reader thread) and across two
  independently opened processes.
- Tested recreating the same DBI name while an old reader remains active. In
  these tested interleavings, the old cursor continued to read its old snapshot
  while new readers saw the recreated contents.
- Verified that `del=0` leaves the named empty DBI reopenable; after the old
  cursor and transaction drain, a local `mdb_dbi_close()` can release the
  handle and the name can be reopened. With `maxdbs=2`, a closed local handle
  slot was reusable for another DBI while the original name remained present.
  `del=1` removes the name and closes the dropping process's local handle;
  another process's local handle is not directly closed by that operation.
- Added a test-only thread-safe lease/refcount prototype with separate
  transaction and cursor references. RETIRED rejects new leases and selects
  exactly one close action after the final release.
- No production runtime changes: `flat_dblm_index_drop()` still uses
  `mdb_drop(..., 1)`. No cross-process lease protocol or catalog cache added.
- Validation: standalone probe PASS with GCC and Clang (4 same-process
  drop/recreate cases, DBI slot reuse, 2 separate-reader-thread cases,
  deferred close, 2 cross-process cases, and refcount prototype); 10 consecutive repeat runs
  PASS. `sh test/lmdb/run_all_probes.sh native` PASS. `bin/run_tests
  'dblm[205]' -v -e` PASS (1/1; 1826 discovered). No WASM or Windows
  validation is claimed.

---

## DBLM retired DBI handle registry — Stage984 (2026-12-14)

- Added a process-local registry keyed by environment and physical secondary
  DBI name, with generation intervals based on LMDB transaction IDs.
- Every tracked read transaction pins generations visible to its snapshot at
  begin time, even if it has not opened an index cursor yet. Index cursor open
  and close paths separately track cursor references.
- `dblm.indexDrop()` now uses `mdb_drop(..., 0)`, removes the catalog entry,
  retires the generation at the DROP writer transaction ID, and closes the
  process-local DBI handle only after transaction and cursor references drain.
  Failed commits restore the retirement marker.
- Recreating the same index name starts a new generation. Online rebuild
  publication retires the old physical DBI generation and registers its shadow
  generation. A per-environment publication gate prevents new transaction
  begins only during the commit-to-registry-publication window; existing
  transactions retain their snapshots.
- Reset forgets registry entries after its exclusive `mdb_drop(..., 1)` cleanup,
  avoiding a second close of handles already closed by LMDB.
- DBIs discovered outside the local catalog lifecycle remain unmanaged and are
  conservatively retained until environment close. A snapshot that cannot be
  mapped to a known local generation also sets `keep_open` as a safe fallback.
  The registry is not shared across processes; no shared lease flags or
  notification protocol was added.
- Added DBLM case #206 for a real active secondary cursor across `indexDrop()`,
  a second lookup through the old snapshot after DROP, missing-index behavior
  for new snapshots, and same-name recreation.
- No public API changes, no catalog cache, no transaction batching, no `noSync`
  change, and no durability change.
- Validation: full DBLM suite 204/204 PASS; focused #28/#47/#73/#195/#206
  5/5 PASS; new integration executable 10/10 repeated runs with GCC and 10/10
  with Clang; strict Clang syntax check PASS; native `flvm`/`flc` builds PASS.
  WASM and Windows validation are not claimed.


---

## DBLM cross-process index lifecycle — Stages985–986 (2026-12-14)

- Stage985 added native POSIX case #207. Process B holds a pre-DROP read
  transaction while process A updates a primary record, drops and recreates
  the same secondary JSON index, and rebuilds it. B verifies the old JSON
  through its old snapshot and the new JSON through a fresh snapshot.
- Stage985 focused validation: case #207 passed 10 consecutive GCC runs and
  10 consecutive Clang runs. Existing case #206 was rebuilt and passed.
- Stage986 added native POSIX case #208. It repeats DROP/recreate four times
  while B retains one old snapshot, then checks the final generation after
  B releases the old snapshot, after A closes its environment, and after B
  closes/reopens its environment.
- Stage986 focused validation: case #208 passed 10 consecutive GCC runs and
  10 consecutive Clang runs. The exact Stage985 baseline-to-result source tree
  comparison contained 5,874 matching files after patch application.
- Neither stage changed production DBLM runtime code. The full DBLM suite,
  Windows, WASM, and sanitizer validation were not claimed.

## DBLM internal DBI lifecycle audit — Stage987 (2026-12-14)

- Audited DBI open/use/close paths in `flat_dblm_runtime.c`, `mod_dblm.c`,
  the public DBLM documentation, and the approved Stage907/Stage935 plans.
- Confirmed `clear()` is a transactional record-delete operation: it preserves
  DBI definitions and READY state while deleting JSON secondary-index and
  Key Tags/numeric postings through the normal record-delete path.
- Confirmed `reset()` is the lifecycle boundary: it drops/recreates catalog,
  rebuild metadata, JSON secondary index DBIs, Key Tags postings/hash/records,
  and optional numeric Key Tags DBI with `mdb_drop(..., 1)`. It preserves the
  main DBI and Key Tags settings DBI, resetting selected settings counters.
- Confirmed the Stage984 generation registry tracks secondary JSON index DBIs,
  not the other long-lived internal DBIs.
- Recorded the key unresolved risk: `flat_dblm_reset_begin()` checks only
  process-local environment references/writer state. It cannot establish
  that another process has no active DBI handles or read snapshots.
- No production code or tests changed in Stage987. Stage988 is proposed to
  test two-process `reset()` and Key Tags/numeric DBI behavior before deciding
  whether runtime lifecycle changes or additional registry coverage are needed.
- See [Stage987 audit](stage987-dblm-internal-dbi-lifecycle-audit.md).


---

## DBLM cross-process reset and Key Tags DBI lifecycle — Stage988 (2026-12-14)

- Added native POSIX case #209 and Makefile target
  `test-dblm-cross-process-reset-keytags`.
- Process B holds a pre-reset read transaction while process A executes
  `flat_dblm_reset()` from a separate process and closes its environment.
- Verified B's old Key Tags snapshot after reset. With numeric Key Tags enabled,
  also verified the old numeric range snapshot (`score > 0`).
- Verified B can then write a new record through its already-open runtime,
  rebuild Key Tags and optional numeric index, query the new generation, close
  and reopen its environment, and query the persisted generation again.
- Both configurations passed 10/10 GCC runs and 10/10 Clang runs.
- The tested behavior does not require extending the Stage984 registry to
  Key Tags postings/hash/records or numeric DBIs. This conclusion is limited
  to the tested LMDB/DBLM interleaving; reset remains unprotected against
  concurrent remote writes during A's reset transaction.
- No production runtime source changes or public API changes.
- Validation used `jwt=0` because the archive did not include the generated
  TF-PSA-Crypto static library needed by the default JWT-enabled link. The
  full DBLM suite, Windows, WASM, and sanitizers were not run.
- See [Stage988 plan](stage988-dblm-cross-process-reset-keytag-lifecycle.md).

---

## DBLM cross-process reset writer serialization — Stage989 (2026-12-15)

- Added native POSIX test #210 and Make target
  `test-dblm-cross-process-reset-writer`.
- Process B holds an explicit LMDB write transaction while process A starts
  `flat_dblm_reset()` from a separate process/runtime.
- The test releases B only after A has entered the reset call; B commits,
  allowing A's reset writer transaction to proceed.
- Verified reset completes and primary record count is zero.
- GCC: 10/10 and Clang: 10/10 consecutive executions passed (`jwt=0`).
- Test-only stage; no production runtime/API changes.
- This confirms LMDB writer serialization for this ordering only. Concurrent
  post-reset autocommit writes, simultaneous resets, remote cursor families,
  failure injection, Windows, WASM, and the full DBLM suite remain untested.
- See [Stage989 plan](stage989-dblm-cross-process-reset-writer-serialization.md).

---

## DBLM simultaneous cross-process reset — Stage990 (2026-12-15)

- Added native POSIX case #211 and Make target
  `test-dblm-cross-process-simultaneous-reset`.
- Two processes open the same DBLM environment independently, synchronize,
  and invoke `flat_dblm_reset()` concurrently against a seeded database.
- Both reset calls succeeded; after both processes closed, a fresh runtime
  observed zero primary records.
- GCC: 10/10 consecutive executions passed.
- Clang binary: 10/10 consecutive executions passed, linked against the
  existing GCC-built common object set (`jwt=0`); this was not a clean Clang
  rebuild of all dependencies.
- Test-only; no production runtime/API changes. Concurrent reset/rebuild,
  injected failures, Windows, WASM, sanitizers, and full DBLM suite remain
  untested.
- See [Stage990 plan](stage990-dblm-simultaneous-cross-process-reset.md).

---

## DBLM catalog generation cache architecture & tests — Stage991 (2026-12-15)

- Added `plans/stage991-dblm-catalog-generation-cache-architecture-tests.md`
  documenting the proposed process-local immutable cache keyed by database
  identity, `catalog_epoch`, and `catalog_generation`.
- Documented atomic generation publication with catalog changes, snapshot-local
  generation reads, cross-process invalidation through LMDB metadata, immutable
  version references/refcounts, retirement, and compatibility with Stage897.
- Added native standalone test-only LMDB model #212:
  `test/cases/dblm/212_catalog_generation_cache_tests/` and Make target
  `test-dblm-catalog-generation-cache`.
- C1–C9 cover same-process snapshots, cross-process invalidation, drop/recreate
  with old snapshots, 128 active transactions/refcounts, catalog publication
  increments, abort behavior, reset epoch separation, simultaneous concurrent
  cache loads, and explicit/autocommit isolation.
- GCC: all 9 checks passed in 10/10 consecutive runs.
- Clang: all 9 checks passed in 10/10 consecutive runs.
- Both compilers report only the existing unused-parameter warning in vendored
  `external/lmdb/liblmdb/mdb.c` (`mdb_env_close_active`).
- This is a standalone model, not DBLM runtime integration. C5 models the
  generation publication contract rather than invoking production schema APIs;
  C9 models isolation, while existing Stage897 case #75 remains the runtime
  regression test.
- Attempted to run `bin/run_tests 'dblm[75]' -v -e`: the runner was generated,
  but `bin/flc` was absent. `make all` was attempted twice; the environment's
  build timed out while compiling `bin/flvm`, so #75 could not be rerun here.
  This is recorded as not run, not as a test failure or pass.
- No production runtime source, DBLM persistent format, public API, DBI DROP
  policy, transaction batching, or durability behavior changed.
- See [Stage991 plan](stage991-dblm-catalog-generation-cache-architecture-tests.md).


---

## DBLM persistent catalog epoch & generation metadata — Stage992 (2026-12-15)

- Added internal named DBI `__flat_dblm_meta_v1` with fixed-width 8-byte
  `catalog_epoch` and `catalog_generation` values using DBLM's existing
  little-endian uint64 encoding. New/legacy environments initialize to epoch
  1, generation 0; partial or malformed metadata fails open with
  `dblm.open.catalog_meta_corrupt`.
- Metadata lives in a separate DBI to avoid mixing internal keys with ordinary
  index catalog records. The DBI descriptor is treated as reserved/internal
  and excluded from public primary-key handling and internal descriptor counts.
- Generation increments in the same write transaction as successful
  `indexDefine`, `indexBuild`, `indexDrop`, and final online rebuild publish.
  Partial rebuild progress/cleanup and no-op/failed operations do not bump it.
- `reset` advances epoch and resets generation to zero atomically with the
  catalog/index reset. Overflow is rejected rather than wrapped.
- Added runtime integration case #213 covering init, define, build, synchronous
  rebuild, drop, and reset metadata values. Added case #214 proving a failed
  unique index build leaves generation unchanged.
- Validation: #213 and #214 passed. Focused regressions #90, #112, #149,
  #187, #194, #195, and #211 passed (7/7).
- Full DBLM suite: 206 tests selected; execution reached #77 with no reported
  failures, then timed out. This is explicitly not a full-suite pass; remaining
  cases were not completed.
- Clang syntax-only check of `flat_dblm_runtime.c` passed. Clang built `bin/flvm`;
  only warning was the existing unused `excl` parameter in vendored LMDB.
- No global decoded-catalog cache or `indexCache` open option was implemented.
  The agreed future option remains per-handle, numeric 0/1, default 1, and is
  not persisted or required to match across handles.
- No transaction batching, `noSync`, durability, or DBI DROP policy changes.
- See [Stage992 plan](stage992-dblm-catalog-generation-metadata.md).


---

## DBLM process-local immutable catalog cache registry — Stage993 (2026-12-15)

- Added `include/flat_dblm_catalog_cache.h` and
  `src/lib/flat_dblm_catalog_cache.c`, a process-local registry keyed by
  environment identity + `catalog_epoch` + `catalog_generation`.
- Cache versions own immutable decoded `FlatDblmIndexDef` arrays and expose
  const views under a refcounted lease. Loader scan/decode runs outside the
  registry mutex; publication rechecks for a concurrent winner.
- Newer observed versions retire older versions; zero-ref retired versions are
  reclaimed immediately and pinned versions are reclaimed on final release.
  Late old-snapshot loads are marked retired and cannot evict newer versions.
- `clear(identity)` checks all leases before mutating and returns `EBUSY`
  without partial removal if any lease remains.
- Added native/WASM source-list entries and standalone real-LMDB test #215.
  GCC and Clang: 9/9 checks pass; GCC repeated the full probe 10/10 times.
- Built `bin/flvm` with Clang. Existing vendored LMDB warning for unused
  parameter `excl` remains.
- Stage992 runtime tests #213/#214 passed (2/2); focused regressions #90,
  #112, #149, #187, #194, #195 passed (6/6).
- No runtime `set`/`del` consumer and no `indexCache` option yet. Stage897's
  explicit-transaction-local cache remains unchanged. Stage994 will integrate
  the registry with the autocommit write paths.
- No durability, batching, `noSync`, DBI DROP, or query semantics changes.
- See [Stage993 plan](stage993-dblm-process-local-catalog-cache-registry.md).


---

## DBLM autocommit catalog cache integration — Stage994 (2026-12-15)

- Integrated Stage993's immutable catalog registry into the common secondary
  index maintenance path used by autocommit `set` and `del`.
- Autocommit reads `catalog_epoch` and `catalog_generation` from the same LMDB
  transaction snapshot used for index DBI lookup and maintenance. Cache misses
  decode the catalog from that snapshot outside the registry mutex.
- The operation copies immutable definitions while holding a version lease and
  releases the lease before continuing index maintenance.
- Explicit transactions still use their Stage897 transaction-local cache and
  do not consult the process-global registry.
- Last-reference environment shutdown clears cache entries for the canonical
  environment path before closing LMDB.
- Added case #216 for autocommit writes across define/build/drop/recreate/
  rebuild/reset generation changes, two handles, delete, and explicit abort.
  The FlatL compiler accepted the program.
- Stage993 standalone registry suite: 9/9; 10 consecutive GCC runs passed.
  GCC compiled the modified runtime translation unit; Clang syntax-only check
  passed for runtime/cache/test sources.
- Full `bin/flvm` rebuild was attempted with GCC and Clang but did not complete
  within 300 seconds. Therefore #216 and runtime regression suites were not run
  against the Stage994 runtime; no such pass is claimed.
- `indexCache` option, query-path integration, and cache stats remain deferred.
  No durability, batching, `noSync`, DBI DROP, or query semantics changes.
- See [Stage994 plan](stage994-dblm-autocommit-catalog-cache-integration.md).


---

## DBLM lifecycle probes honor TMPDIR — Stage995 (2026-12-15)

- Updated #205's POSIX LMDB probe directory creation to use non-empty
  `TMPDIR`, falling back to `/tmp`; Windows continues using `GetTempPathA()`.
- Updated #206's DBLM retired-index probe to use the same POSIX `TMPDIR`
  policy. This also requires setting `TMPDIR` when running the test executable,
  not only when compiling it.
- #205 passed on the Linux validation host with all subtests and final
  completion marker; exit code 0.
- #206 source change is present, but validation remains pending: the local
  build timed out and a retry found the generated TF-PSA-Crypto static library
  absent. No #206 pass is claimed.
- #196's `unmapped guard at #main.22` remains a separate investigation.
- No DBLM/LMDB runtime code, durability, transaction behavior, or DBI policy
  was changed. See [Stage995 plan](stage995-dblm-lifecycle-probes-tmpdir.md).

## FGIR instruction ceiling and DBLM #196 backfill test — Stage996 (2026-12-15)

- Raised `FGIR_MAX_INSTR` from 128 to 8192. Per-block instruction storage
  remains dynamically allocated with geometric capacity growth; no eager
  8192-instruction allocation was introduced.
- Corrected #196 to allow six numeric-index backfill steps before requiring
  `READY`. A fresh Termux environment reported processed/total progress of
  0/16, 0/16, 1/16, 4/16, 7/16, then 8/16 with `READY` on step 6.
- Removed temporary diagnostic output from the final test source.
- User-reported validation: #196 passed after the FGIR limit increase; the
  fresh-environment diagnostic run printed the expected final success marker.
  The cleaned six-step source in this patch still requires a focused rerun.
- No full DBLM suite or full repository suite pass is claimed. No DBLM runtime,
  LMDB persistence, durability, transaction, or query-planner behavior changed.
- See [Stage996 plan](stage996-fgir-limit-and-dblm196-backfill-test.md).

## DBLM per-handle catalog cache option — Stage997 (2026-12-15)

- Added numeric `indexCache: 0|1` to `dblm.open(path, options?)`; omitted
  defaults to `1`. Values outside 0/1 are rejected by the existing open-options
  validation.
- Stored the setting on each local `FlatDblmEntry`. It is not stored in the
  shared LMDB environment registry and does not create open-time mismatches
  between handles sharing the same canonical path.
- Autocommit `set` and `del` use the global immutable catalog cache only when
  the invoking handle has `indexCache: 1`. With `0`, catalog definitions are
  decoded directly from the same consuming LMDB transaction snapshot.
- Explicit transactions continue to use their Stage897 transaction-local
  catalog cache regardless of the originating handle's `indexCache` value.
- Kept the existing C `flat_dblm_open_ex()` API source-compatible and defaulted
  it to cache enabled; the native open path uses the new extended entry point.
- Added case #217 for simultaneous `indexCache: 0` and `indexCache: 1` handles
  sharing one environment, schema generation changes, autocommit writes and
  deletes, and explicit-transaction abort behavior.
- GCC syntax-only checks passed for `flat_dblm_runtime.c` and `mod_dblm.c`.
  A reduced native build of `flvm`, `flc`, and the List plugin succeeded.
  Manual runs of #216 and #217 both passed on the validation host.
- The full Termux suite has not yet been rerun against Stage997. The planned
  500,000-record / 25,000-autocommit-update performance comparison is Stage998.
- No LMDB persistence format, durability, transaction batching, index schema,
  or query semantics changed. See
  [Stage997 plan](stage997-dblm-per-handle-index-cache-option.md).

## Stage998.2 — Live Output in the Native Test Runner

- Added `-o` / `--outlive` to `bin/run_tests`.
- POSIX and Windows shell-capture paths forward child output as it is read and
  continue maintaining the existing captured tail for assertions.
- Live mode suppresses the runner's later `show_output` replay to avoid duplicate
  output. Default behavior is unchanged.
- POSIX build and smoke validation passed; Windows build remains to be verified
  on the Windows toolchain.

## DBLM per-handle catalog-cache performance comparison — Stage998 (2026-12-15)

- Added `test/bench/dblm_index_cache_compare.sh` and `perf[47]`.
- Default workload: 500,000 fixture records and 25,000 individual autocommit
  updates for each cache policy. The fixture is populated in a setup
  transaction; the READY secondary index is built before timing. Each update
  uses its own `dblm.set(db, ...)` autocommit.
- Compares `indexCache: 0` and `indexCache: 1` on fresh, equivalent databases.
  The two modes are alternated between measured rounds. Defaults are one
  warm-up per mode and five measured rounds per mode.
- Reports median, nearest-rank P95, minimum, and maximum update elapsed
  microseconds. No machine-dependent timing thresholds are asserted.
- Each sample verifies the READY index with `dblm.indexCheck()`, zero missing
  and orphan entries, and exact expected indexed populations for ready and
  updated records.
- Added environment overrides for row count, update count, rounds, warm-ups,
  and LMDB map size. The benchmark does not include Stage897 explicit
  transaction-cache performance.
- Validation on the assistant host: shell syntax check passed; reduced
  2,000-record / 100-update profile passed all six measured samples (three per
  mode), with index integrity and population checks passing in every sample.
  The full 500,000 / 25,000 workload has not yet been run on Termux.
- No DBLM runtime code, LMDB durability settings, persistent formats, or
  transaction semantics changed in Stage998.
- See [Stage998 plan](stage998-dblm-index-cache-performance-benchmark.md).


## DBLM index-cache benchmark progress visibility — Stage998.1 (2026-12-15)

- Added compile/run phase markers and a configurable periodic heartbeat
  (`FLAT_DBLM_INDEX_CACHE_HEARTBEAT_SECS`, default 30 seconds) while each
  benchmark child process is active.
- Warm-up phases are now visible rather than redirected away; they remain
  excluded from measured statistics.
- The heartbeat reports liveness, not percentage completion. Internal setup
  phases and the timed update loop are unchanged; no DBLM runtime or LMDB
  durability behavior changed.
- Shell syntax and patch whitespace checks passed; Termux execution remains
  pending. See [Stage998 plan](stage998-dblm-index-cache-performance-benchmark.md).

## Stage999 — POSIX Live PTY EOF Handling

- Fixed both `forkpty()` read loops to treat Linux `EIO` after slave closure as
  normal EOF; `EINTR` remains retryable and other read errors remain failures.
- Extended the existing `port[5]` test to execute a successful live PTY capture
  and verify that its output is retained in the capture buffer.
- Focused native build and test passed on the Linux validation host:
  `make -s test-port-shell-signal TEST_BIN=/tmp/flatl999-shell-test` followed
  by execution of that binary.
- `git apply --check` passed against archive 85. Full repository and Termux
  suites have not been run for this focused fix.
- No CLI, Windows, DBLM, LMDB, or default non-live capture semantics changed.
- See [Stage999 plan](stage999-run-tests-pty-eio-fix.md).


## Stage1000 — DBLM Index-Cache Benchmark Phase Timing

- Added per-phase start/finish output and `elapsed_us` measurements to
  `perf[47]`: database open, fixture insertion, fixture commit, index definition, index build,
  pre-update index check, timed updates, ready/updated lookups, post-update
  index check, and database close.
- Preserved the original update-loop `t0`/`t1` boundaries and
  `DBLM-INDEX-CACHE|...|elapsed_us=` output consumed by the shell runner.
- Kept fixture contents, update workload/order, individual autocommit
  transactions, LMDB durability, correctness assertions, and summary logic
  unchanged. No DBLM runtime or LMDB changes.
- Validation: pending focused reduced Native `perf[47]` run and user Termux
  validation.
- See [Stage1000 plan](stage1000-dblm-benchmark-phase-timing.md).


## Stage1001 — DBLM Benchmark Warm-up Statistics Correction

- Excludes `warmup-*` runs from measured sample files and reports whether each
  sample is included in statistics.
- Warm-up execution, phase output, measured update timer, and DBLM behavior are
  unchanged.
- See [Stage1001 plan](stage1001-dblm-benchmark-warmup-stats.md).

## Stage1002 — DBLM Index-Cache Catalog-Size Benchmark

- Added `FLAT_DBLM_INDEX_CACHE_INDEXES` (1–32, default 1) to `perf[47]`.
- Generated fixture records contain one mutable indexed `state` field and
  additional fixed indexed fields; only `state` changes in timed updates.
- Builds and checks all selected indexes before and after updates.
- Preserves individual autocommit updates, default LMDB durability, and the
  original update timing boundaries. Benchmark-only; no runtime changes.
- See [Stage1002 plan](stage1002-dblm-index-cache-catalog-scale.md).

## Stage1003 — DBLM Index-Cache Benchmark Payload Chunking

- Builds insert/update JSON values from short `str.concat` fragments instead
  of one large generated string literal.
- Keeps additional indexed values identical across insert and update; only
  `state` changes.
- No runtime or LMDB behavior changes. Actual 16/32-index Native compilation
  remains to be confirmed on the user's PC/WSL build.
- See [Stage1003 plan](stage1003-dblm-index-cache-benchmark-payload-chunking.md).


## Stage1006 — DBLM indexCheck Diagnostics

Implemented diagnostic-only counters for MDB_GET_BOTH, MDB_SET, and MDB_NEXT inside indexCheck; extended DBLM-PERF-DIAG output; added perf[49] wrapper and case. Runtime validation is pending user execution via `bin/run_tests 'perf[49]' --categ=perf -v -e -o`.

## Stage1011 — DBLM Binary JSON Format Specification

- Specified `jsonFormat: 0|1|2`: current JSON text, recursive binary JSON, and a
  separately designed schema-driven object/table format reserved for future
  work. Format 0 remains the default.
- Defined the environment-wide persistence rule: one format per LMDB
  environment, identical across handles and processes; mismatches fail open;
  no implicit migration or mixed-format storage.
- Specified format 1's versioned record envelope, typed recursive nodes,
  object-property and array-element directories, UTF-8 strings, and
  record-relative offsets. Nested JSON trees remain intact.
- Preserved the planned public `dblm.get()` JSON-text contract and reuse of the
  parsed document for secondary-index extraction.
- Documentation/specification only. No runtime, LMDB persistence, public API,
  or test behavior changed. Encoder/decoder implementation and validation are
  deferred to Stage1012.
- See `stage1011-dblm-binary-json-format-specification.md`.


## Stage1012 — DBLM Binary JSON Encoder and Decoder

- Added standalone `FLJ1` recursive binary JSON codec over existing `FlatValue` trees.
- Added format-1 encoder/decoder declarations and linked codec into the DBLM build.
- Added the initial DBLM binary JSON codec round-trip/corruption test (now maintained as case 218).
- No runtime storage/API integration in this stage.
- Local full C test link was blocked by the environment missing the configured TF-PSA Crypto archive; compile diagnostics and existing unrelated warnings were observed. Run case 218 in the normal project build environment.


## Stage1013 — DBLM Binary JSON Array Decode Fix

- Fixed ARRAY decoding to decode all children into a temporary `FlatValue` array and construct the final collection with `flat_list_build()`. This avoids losing primitive array elements during repeated copy-on-write list construction.
- Moved the codec test to DBLM case 218 because case ID 216 was already assigned to the autocommit catalog-cache test. Updated the Makefile target to use the new path.
- Focused native build/test execution remains to be confirmed; the initial full common-object build exceeded the available execution window.


## Stage1014 — DBLM Binary JSON Nested Decode Diagnostics

- Added named phase markers to codec case 218 and a concise failure diagnostic containing phase, input JSON, and encoded length.
- Codec implementation and FLJ1 format remain unchanged; this stage only improves failure localization.
- Runtime test execution is pending user-side validation.


## Stage1015 — DBLM Binary JSON Object Decode Fix

- Replaced incremental `flat_obj_set_copy()` reconstruction in the FLJ1 object decoder with temporary key/value arrays and a single `flat_obj_build()` call.
- The change follows the array decoder's one-shot construction approach and ensures nested list/object values are pinned while the destination object is built.
- Case 218 retains Stage1014's phase diagnostics; user-side focused test and full DBLM suite are required to validate the fix.


## Stage1016 — DBLM Binary JSON Empty-Object Decode Fix

- Fixed zero-member object decoding by constructing an empty FlatL object directly with `flat_obj_empty()` and `flat_value_set_object()`; non-empty objects continue through `flat_obj_build()`.
- Added nested empty-object and empty-array combinations to codec case 218.
- Removed obsolete `216_binary_json_codec`, eliminating its collision with `216_autocommit_catalog_cache`; case 218 remains the single codec test.
- Runtime test results are pending user-side execution.


## Stage1017 — DBLM Binary JSON Object Value Binding Fix

- Fixed `flat_obj_build()` to call `elem_bind()` on `ob->entries[i].val` after copying each input value, rather than on the temporary `vals[i]` source.
- This preserves live bindings for nested collection values owned by the destination object and prevents later allocations from reaping/reusing those slots.
- The nested round-trip regression is already exercised by DBLM codec case 218; runtime validation is pending.


## Stage1018 — DBLM Binary JSON Decoder Child Lifetime Fix

- Retain each successfully decoded object member/array element immediately, before decoding the next sibling.
- Release temporary retains after parent construction or on error, covering nested collection and string references.
- FLJ1 encoding, wire format, and DBLM storage integration are unchanged. Runtime test results are pending.


## Stage1019 — DBLM jsonFormat Persistent Environment Configuration

- Added `jsonFormat: 0|1|2` parsing to `dblm.open()`; omitted option remains format 0.
- Persisted the environment format in `__flat_dblm_meta_v1` and reject persisted or same-process handle mismatches. Legacy environments without the marker are treated as format 0.
- Preserved the existing C open APIs with a format-0 default and added `flat_dblm_open_ex_cache_format()` for explicit selection.
- Added DBLM case #219 for format selection, persistence, and mismatch rejection. Format 2 remains reserved; no set/get or codec integration is included.
- Runtime test result pending execution on the user's Native build. See [Stage1019 plan](stage1019-dblm-json-format-persistent-config.md).


## Stage1020 — DBLM jsonFormat Test TMPDIR Portability Fix

- Fixed case #219's hard-coded `/tmp/flat-dblm-json-format-XXXXXX` template to use `$TMPDIR`, with `/tmp` fallback only when the environment variable is absent or empty.
- Added bounds checks for temporary root and child path construction.
- No runtime behavior changed. Validation is pending the user's Termux run of case #219 and the full DBLM suite.


## Stage1021 — DBLM Binary JSON `set()` Storage Integration

- Added format-1 write handling: parse the JSON input once, encode the resulting FlatValue tree as FLJ1, and store the binary record in the primary LMDB DBI.
- Reused the already-parsed new document for READY secondary-index extraction. On overwrite, decode the old FLJ1 record before extracting old index keys.
- Updated primary-record index build/rebuild and index consistency-check extraction to decode according to the environment's persistent `jsonFormat`; rebuild-journal payloads remain JSON text.
- Reserved format 2 now rejects writes rather than silently persisting JSON text under a distinct format identity. Format 0 retains its existing raw JSON storage path.
- Added DBLM case #220 to verify FLJ1 bytes in the raw primary DBI, overwrite behavior, round-trip decode of the stored bytes, and rejection of invalid JSON without persisting a record.
- `dblm.get()` is intentionally not yet format-1 aware; Stage1022 will decode FLJ1 to the existing public JSON-text result. Runtime validation is pending the user's focused and full DBLM test runs.


## Stage1022 — DBLM Binary JSON Strict `set()` Validation

- Added a strict format-1 JSON document initializer based on `flat_json_parse()`. This prevents the permissive query parser from accepting arbitrary UTF-8 text such as `{bad` by wrapping it as a JSON string. Format-0 and query/index fallback behavior are unchanged.
- Updated case #220 to compare canonical JSON output against an independently parsed expected value in separate pools, avoiding object-member-order assumptions and pool-local collection-ID collisions.
- Local validation: runtime syntax check passed; vendored TF-PSA-Crypto dependency built; standalone C test passed; `bin/run_tests 'dblm[220]' -v -e -o` passed (1/1). Full DBLM suite was attempted but timed out before completion; no full-suite pass is claimed.
- See [Stage1022 plan](stage1022-dblm-binary-json-strict-set-validation.md).


## Stage1031 — DBLM JSON Format and JSON Path Performance Baseline

- Added `test/bench/dblm_json_path_compare.sh` to compare `jsonFormat: 0` and `jsonFormat: 1` for index build/check/rebuild, direct `getPath`, indexed `setPath`, unindexed `delPath`, `mapGrow`, and storage telemetry (`mapSize`, `usedBytes`, `dataFileBytes`, `freeMapBytes`).
- Each run uses a fresh isolated LMDB environment. Fixture writes and measured mutations use individual autocommit calls; default LMDB durability is preserved. The script alternates format order, excludes warmups, reports median/P95, and asserts path results and index integrity before and after rebuild.
- Reused the existing `test/bench/dblm_index_cache_compare.sh` for `indexCache: 0/1`, with three measured rounds.
- Native compiler/VM and required math/list plugins built successfully. JSON Path smoke (100 rows, 3 rounds) passed for both formats, including 2x map growth; index-cache smoke (100 rows, 10 updates, 3 rounds) passed both cache modes and index integrity. Smoke timings are informational only.
- Full-scale benchmark remains for user-side execution on the target device. No runtime behavior or durability changes were made.
- See [Stage1031 plan](stage1031-dblm-json-path-performance-baseline.md).

## Stage1043 — DBLM FLJ1 Rebuild Replay and Catalog Cache Synchronization Fixes

- Fixed format-1 online index-rebuild REPLAY: journal entries remain JSON text,
  but replay strictly parses and re-encodes each new value to FLJ1 before
  extracting index keys and updating the rebuild source DBI. This preserves a
  consistent FLJ1 representation across SCAN and repeated REPLAY passes.
- Protected the shared `catalog_lease_*` pointer and identity fields with
  `dblm_lock()`. The caller's cache reference is acquired while the lease is
  protected; catalog loading remains outside the global lock.
- Synchronized catalog-cache diagnostic increments and take/reset with the
  catalog-cache mutex. Added a 16-thread / 320,000-hit exact-counter test.
- Added DBLM case #242 for repeated same-key updates across separate FLJ1
  rebuild replay passes. Clarified the future schema-based `jsonFormat:2`
  direction and separate Object Definition APIs in `doc_src/FLJ1_JSON_QUERY.md`;
  those APIs are not implemented.
- Validation: Clang Native VM build passed (one existing vendored LMDB warning);
  GCC `-Wall -Wextra -Werror` syntax check passed; catalog-cache registry test
  passed 10/10; focused DBLM tests #112, #213, #216, #219, #224, #225, #240,
  #241, and #242 passed in the runs recorded in the Stage1043 plan. Full DBLM
  suite was not run to completion.
- See [Stage1043 plan](stage1043-dblm-flj1-rebuild-cache-race-fixes.md).


## Stage1045 – DBLM FLJ1 Canonical-Order Invariant and Serializer Fast Path

- Removed the direct serializer's per-object sortedness scan, index array, heapsort helpers, and unsorted-directory fallback. It now emits object entries directly in their encoded directory order.
- Tightened `flat_json_binary_open()` validation: every object directory must be strictly increasing by bytewise key order. Unsorted and duplicate adjacent keys are rejected, including in nested objects. The FLJ1 encoder already emits this canonical order recursively.
- Updated DBLM test #239 to check canonical order recursively through objects and arrays and to verify rejection of a deliberately unsorted directory.
- This intentionally drops compatibility with unsorted FLJ1 data because FLJ1 has not been released and no deployed databases require it. Public DBLM APIs, `jsonFormat:0`, FLJ1 layout, LMDB durability, and autocommit are unchanged.
- Syntax-only checks passed for the validator, serializer, and test source. Full native build did not finish within the available workspace window; no runtime or full-suite pass is claimed. Awaiting Termux validation.
- See [Stage1045 plan](stage1045-flj1-canonical-order-fast-path.md).


## Stage1046 – FLJ1 Round-Trip Contract Without GET-Time Canonical Validation

- Removed canonical key-order comparison from the full validator. Added `flat_json_binary_open_fast()` for internally generated values; it checks the envelope/root header only. `dblm.get()` and `dblm.getPath()` now use fast-open and avoid a recursive validation pass. Accessors retain local directory/range checks while traversing values. Full `flat_json_binary_open()` remains for paths that require complete validation.
- The encoder remains responsible for recursively sorting object keys before writing FLJ1. The direct serializer trusts this writer invariant and emits entries in directory order without sorting or fallback.
- Updated DBLM case #239: recursively inspect canonical order on newly encoded documents and assert encode -> decode-view -> encode returns byte-for-byte identical FLJ1. This is the test-time set/get round-trip proof; production GET does not perform canonical-order validation.
- No changes to public DBLM APIs, `jsonFormat:0`, FLJ1 wire layout, LMDB durability, or autocommit.
- Runtime validation is pending Termux; no full build or DBLM pass is claimed.
- See [Stage1046 plan](stage1046-flj1-no-canonical-validation-on-get.md).


## Stage1052 — DBLM FLJ1 Index Write-Path and Scan Optimizations

- On `jsonFormat: 1` `dblm.set()`, pass the already-parsed `DblmJsonDocument` into `dblm_index_update_record_ex()` for new-value index extraction instead of reopening the freshly encoded FLJ1 record. Use `flat_json_binary_open_fast()` for trusted old primary values during index diffs.
- Route `indexBuild()`, online rebuild, and `indexCheck()` primary scans through `flat_json_binary_open_fast()` in `dblm_index_extract_binary_storage()`.
- Replace linear scan in `flat_json_binary_object_get()` with bytewise binary search on the canonical object directory (`flj1_key_compare`).
- Align `dblm_json_set_get_compare.sh`, `dblm_json_path_compare.sh`, and `dblm_index_cache_compare.sh` with the other bench drivers: scratch directories use `${TMPDIR:-/tmp}` instead of falling back to the current working directory when `TMPDIR` is unset.
- No public API, FLJ1 wire format, `jsonFormat: 0`, durability, or autocommit changes.
- DBLM suite: 234/234 (includes accessor coverage in case #221).
- See [Stage1052 plan](stage1052-dblm-flj1-index-write-path-optimization.md).


## Stage1053 — DBLM Format-1 `*Val` JSON APIs

- Added `dblm.setVal`, `dblm.getVal`, `dblm.setPathVal`, and `dblm.getPathVal` for environments opened with `jsonFormat: 1`. Values are FlatL JSON values on the wire to the native layer; reads decode FLJ1 to `FlatValue` without stringify. Writes encode FLJ1 and call `flat_dblm_set_flj1()` (journal text retained for rebuild compatibility).
- Panic reasons: `dblm.setVal.jsonFormat`, `dblm.getVal.jsonFormat`, `dblm.setPathVal.jsonFormat`, `dblm.getPathVal.jsonFormat`; `dblm.getVal.missing_key`, `dblm.getPathVal.missing_key`, `dblm.getPathVal.missing_path`. Stored JSON `null` remains a normal value on read.
- Text APIs (`dblm.set`, `dblm.get`, `dblm.setPath`, `dblm.getPath`) and format 0 behavior are unchanged; text `getPath` still returns `null` for missing keys/paths.
- Added DBLM cases #243 (happy path) and #244 (missing key panic after `null` field read). Documented in `doc_src/natives/dblm.md`.
- DBLM suite: 234/234.
- See [Stage1053 plan](stage1053-dblm-format1-val-api.md).


## Stage1054 — Termux LMDB and OpenSSL 4 Build Compatibility

- Fixed the Android/Termux LMDB compile failure by guarding the unused `excl` reference when the POSIX-mutex/non-robust macro form removes that parameter.
- Updated WSS and TLS DNS peer-name verification to use `SSL_set1_dnsname()` on OpenSSL 4+, retaining `SSL_set1_host()` for earlier versions and IP-address verification through `X509_VERIFY_PARAM_set1_ip_asc()`.
- No LMDB synchronization, TLS verification-policy, DBLM, or FLJ1 behavior changes.
- Clang Android-configured LMDB compile with `-Werror`: PASS. OpenSSL 3.5.5 TLS/WSS syntax checks with deprecated-declaration warnings as errors: PASS. OpenSSL 4 conditional branch syntax check with API declaration shim: PASS.
- Full project build and Termux `make rebuild`: pending user validation.
- See [Stage1054 plan](stage1054-termux-lmdb-openssl4-build-compat.md).
