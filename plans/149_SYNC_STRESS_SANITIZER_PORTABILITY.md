# 149 — Sync Phase I stress, sanitizer and portability checkpoint

## Status

Implemented as a partial Step 8 checkpoint in Archive 551. Stress coverage,
ASan/UBSan, TSan and the Emscripten single-thread synchronization shim were
validated. A real Emscripten WASM link was subsequently completed by the user: their
`make rebuild` output reported both `fleditor-wasm-clean` and `fleditor-wasm`
PASS. The user also reports `sync` 9/9 PASS and `flvm[178]` PASS after the
Resource Lock lifetime/harness correction. The interactive FLEditor browser
run of the cooperative sync example remains unconfirmed; do not mark Phase I
complete until that final check is reported.

## Stress coverage

- Expanded the cross-primitive lifecycle program to start four child tasks
  that contend on the same Mutex, Resource Lock and Named Lock, register in a
  WaitGroup, share one Once initializer and increment one Atomic value.
- Added `sync#008`, which repeats both cooperative and native worker-pool
  runtime creation, task execution, result checks and direct runtime teardown
  five times. Each run verifies four terminal WaitGroup outcomes, exactly-one
  initialization, the final atomic count and pairwise unique handle IDs.
- The C harness accepts `FLAT_SYNC_STRESS_ROUNDS` from 1 to 100 for longer
  local stress runs. The committed test case uses five rounds.

## Sanitizers

- Built the focused runtime harness with `-fsanitize=address,undefined` and
  `-fno-omit-frame-pointer`.
- Ran ten complete cross-primitive stress rounds in both cooperative and
  worker-pool modes with leak detection and halt-on-error enabled.
- Built the same harness with `-fsanitize=thread` and ran five complete
  rounds. No ThreadSanitizer race report was emitted.
- These runs cover the mixed synchronization path and teardown. They are not
  a substitute for sanitizing every native/runtime test case.

## Cooperative / Emscripten single-thread branch

- Added `sync#009`, which compiles the complete runtime and Phase I sync
  integration program through the `__EMSCRIPTEN__` single-thread shim without
  pthread linkage. Four child tasks exercise all six primitives cooperatively.
- `make test-emscripten-no-pthreads` also passes its scheduler/thread-shim
  contract test.
- The initial Archive 551 environment lacked `emcc`, so the actual WASM link
  was not validated there. The user later ran `make rebuild` successfully; its
  output included `fleditor-wasm-clean OK` and `fleditor-wasm OK`.
- The interactive FLEditor browser execution of the cooperative sync example
  remains unconfirmed.

## Validation

- `bin/run_tests 'sync[7-9]' -v -e` — PASS (3/3).
- `sync#008` — five rounds per mode; additional ASan/UBSan run: ten rounds per
  mode, PASS with leak detection enabled.
- TSan stress run — five rounds per mode, PASS with no race report.
- `make test-emscripten-no-pthreads` — PASS.
- `sync#009` — PASS, full runtime built without pthread linkage through the
  single-thread shim.
- Full `sync` and FLVM suites intentionally not run.
- Actual Emscripten WASM linking was pending in the Archive 551 environment; the user later confirmed a successful `fleditor-wasm` build (see follow-up validation below).

## Follow-up correction — Resource Lock key lifetime and FLVM harness

A mixed typed-key regression exposed that `sync.rlLock`, `sync.rlTryLock` and
`sync.rlUnlock` retained string-key pointers into the temporary parsed
`FlatValue` array after it was freed. String keys are now copied into owned
storage for the duration of the runtime callback and released on both success
and failure paths.

The FLVM aggregate case `flvm#178` also used the expanded `sync#003` C harness
against its smaller, older program fixture. Its Makefile target now compiles the
matching FLVM harness instead; the dedicated `sync#003` target remains paired
with the expanded sync fixture.

Validation after both corrections:
- `make -j2` — PASS.
- `bin/run_tests 'sync[3]' -v -e` — PASS.
- `bin/run_tests 'flvm[178]' -v -e` — PASS.
- The sync and FLVM tests each exercise cooperative and native worker-pool
  execution; the FLVM case additionally checks one-shot and FLEditor examples
  plus owner/waiter cancellation.

This is a focused correctness and test-wiring fix. It does not by itself close
Phase I: the user has since confirmed the actual Emscripten link, while the
interactive FLEditor browser validation remains pending.

## Follow-up validation reported by the user

- `make rebuild` — PASS; output included `fleditor-wasm-clean OK` and
  `fleditor-wasm OK`, confirming the actual Emscripten build/link on the user's
  host.
- `bin/run_tests 'sync[3]' -v -e` — PASS.
- `bin/run_tests 'flvm[178]' -v -e` — PASS.
- `bin/run_tests 'sync' -v -e` — PASS (9/9), including the cooperative
  Emscripten single-thread shim case.

## Remaining Phase I work

1. Open FLEditor in a browser using the freshly built WASM and run the
   `task_channel/sync_lifecycle.fl` example (or its FLEditor Examples picker
   entry). Confirm that the program completes cooperatively without errors.
2. Optionally repeat sanitizer runs on additional individual primitive tests
   and on supported CI architectures.
3. After the browser check, mark Phase I complete. Phase II design is recorded
   separately in [Plan 150](150_SYNC_PHASE_II_RWLOCK_BARRIER_DESIGN.md); its
   implementation remains gated on approval of the design decisions.
