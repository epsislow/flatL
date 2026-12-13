# Stage925 — DBLM force map growth and transaction invalidation

## Goal

Implement the previously reserved `force` policy for `dblm.mapGrow(db, newMapSize, 1)`. It intentionally aborts every active DBLM transaction associated with the target process-local LMDB environment, across handles and VM instances, then grows the map. This is destructive: uncommitted writes are discarded.

## Public semantics

- `dblm.mapGrow(db, newMapSize, 1)` uses the existing numeric mode `1` (`force`).
- Equal-size requests remain successful no-ops and do not abort transactions. Shrinking remains rejected.
- Every explicit transaction for the target environment is aborted, regardless of which DBLM handle, VM instance, or FlatL task owns it.
- Every cursor associated with an aborted transaction is closed. Standalone DBLM cursors and their private read transactions are also closed/aborted.
- Uncommitted writes are rolled back. No operation is replayed.
- Transaction and cursor handles are invalidated. Every later transaction/cursor action using an invalidated handle returns the panic reason `dblm.resize.force.started`. Tombstones remain attached to the owning VM runtime until that runtime is destroyed.
- The force operation applies only to the current process. It does not abort, pause, or resize transactions in other processes.
- If active transactions cannot all be accounted for by registered VM runtimes, force fails with `dblm.mapGrow.force.busy` and does not resize. A preflight comparison is performed before aborting any known transaction.
- LMDB write transactions remain OS-thread-affine. If any target write transaction belongs to another OS thread, force fails before aborting any transaction with `dblm.mapGrow.force.thread_busy`. The owner thread must commit/abort it before force is retried. Environments use `MDB_NOTLS` so idle read-only transactions/cursors can be safely closed cross-thread; DBLM still enforces ordinary task/thread ownership.
- `timeoutMs` is valid only for mode `2` (`wait`), not for `force`.

## Safety coordination

- Native DBLM calls enter a process-wide active-call gate. Ordinary calls proceed concurrently while no force is active.
- Force sets the force-active flag, rejects newly arriving DBLM native calls with `dblm.resize.force.started`, and waits for already-running DBLM native calls to leave. This protects transaction/cursor operations already in progress. It is a short native-operation critical window, not a task pause/resume strategy.
- Runtime registration and destruction wait while force is active, keeping the process-wide runtime list stable during the scan.
- Before changing anything, force counts explicit transactions and cursor-owned private transactions across registered runtimes and compares the count with the LMDB environment's tracked active transaction count. A mismatch or foreign-thread write transaction fails safely before aborting.
- Tombstone memory for every affected transaction/cursor is allocated before abort begins, so allocation failure cannot leave a partially invalidated set.
- Cursors are closed before their owning transactions are aborted. Tracked transaction wrappers release active counts and environment references as each transaction is aborted.
- The map remap occurs only after the environment reports zero active local transactions, while the force gate remains active.

## Tests and example

- #125: two runtime instances and a separate native thread hold transactions against the same environment; force aborts all, invalidates the cursor/transaction handles, rolls back a write, and grows the map.
- #126: public FlatL API test confirms the next action on a force-invalidated transaction panics with `dblm.resize.force.started`.
- #127: force waits for an in-flight DBLM native call and rejects newly arriving DBLM calls during its short gate window.
- #128: force safely rejects a foreign-thread write transaction without aborting it, then succeeds after its owner commits.
- Native/FLEditor example: `examples/dblm/29_map_grow_force.fl`.

## Out of scope

- Cross-process `MDB_MAP_RESIZED` adoption.
- Automatic `MDB_MAP_FULL` retries.
- A `forcePause` mode.
- Automatic retries/replays of cancelled operations.
