# UIB1-v14 — Runtime-owned native terminal polling

## Changes

- Added `flat_uibash_terminal_active()` to query the process-wide terminal lease
  for a given runtime Core.
- Integrated a nonblocking terminal poll step into the existing runtime
  scheduler before Event Broker dispatch.
- Added a runtime-local gate to serialize terminal polling across scheduler
  workers.
- Cooperative scheduling and worker mode periodically re-enter the poller
  while an entered terminal has active UIBASH input/resize/EOF subscriptions.
- Polling stops when the lease is released, EOF is observed, relevant
  subscriptions disappear, or runtime lifecycle leaves RUNNING.
- Stale polls racing with `exit()`/`destroyTerm()` are treated as benign when
  the terminal lease or session disappears during the poll.
- Added PTY integration test `015_runtime_input_pump` proving scheduler-driven
  input publication without any runnable FlatL task.

## Validation

- `make flc -j2 uibash=1`: PASS
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0`: PASS
- FLC and FLVM builds with `uibash=0`: PASS
- `bin/run_tests uibash -v -o`: 15/15 PASS
- `bin/run_tests task_ude -v -o`: 18/18 PASS (after building optional math plugin)
- `git diff --cached --check`: PASS
- Full `task` suite did not complete within the available run window; no
  conclusion is made about that suite.

## Limitations

- Automatic polling currently covers the native POSIX terminal backend only.
  WASM/xterm.js host polling and Windows terminal input remain separate work.
- The scheduler only keeps polling an otherwise idle runtime while at least one
  matching UIBASH event subscription exists; an unobserved terminal does not
  keep the runtime alive.
