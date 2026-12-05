# Native `channel`

The built-in `channel` module exposes explicit runtime-owned shared data containers to VMs executing as tasks under one `FlatRuntime` scheduler.

```flat
use native task
use native channel
use native math

#main
  shared = channel.create()
  channel.set(shared, 'counter', 10)
  child = task.spawn(#worker, shared)
  task.wait(child)

  value = channel.var(shared, 'counter')
  io.outln(value)
  channel.destroy(shared)
  OK

#worker(shared)
  channel.lock(shared)
  value = channel.var(shared, 'counter')
  math.calc('value + 1') -> value
  channel.set(shared, 'counter', value)
  channel.unlock(shared)
  OK
```

Arithmetic remains explicit in FlatL: calculate with `math.calc(...) -> variable`, then pass the variable to `channel.set()`. Infix expressions are not accepted as arbitrary native arguments.

A native host must create/start a root `FlatTask` and drive `flat_runtime_schedule()`. Channel natives are unavailable to the direct `flat_vm_run_opts()` and `flat_runtime_run()` paths because those paths do not install a task bridge. FLEditor WASM uses `flat_runtime_run_scheduled()` to create a runtime-owned root task, drive the cooperative scheduler, and clean up tasks and Channels after the run. The browser path is single-threaded; it does not start an OS worker pool.

## Functions

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `channel.create()` | No arguments | NUMBER — runtime-local Channel ID | Creates an empty Channel owned by the current `FlatRuntime`; requires a runtime-owned task context |
| `channel.set(channelId, name, value)` | Positive safe-integer NUMBER ID, non-empty STRING key, supported value | BOOL — `true` | Deep-copies the value into Channel-owned storage; waits/retries if another task owns a transaction |
| `channel.var(channelId, name)` | Positive safe-integer NUMBER ID and non-empty STRING key | Copy of stored value | Deep-copies the value into the current VM's pools; waits/retries if another task owns a transaction |
| `channel.lock(channelId)` | Positive safe-integer NUMBER ID | BOOL — `true` | Begins a transaction owned by the current task and snapshots the Channel; waits/retries if another task owns it |
| `channel.unlock(channelId)` | Positive safe-integer NUMBER ID | BOOL — `true` | Commits the current transaction and releases its ownership |
| `channel.revert(channelId)` | Positive safe-integer NUMBER ID | BOOL — `true` | Restores the transaction snapshot but keeps the transaction locked by the same task |
| `channel.destroy(channelId)` | Positive safe-integer NUMBER ID | BOOL — `true` | Destroys an unlocked Channel when no other task holds a registered handle reference |

Channel IDs are numeric handles, not a new FlatL value type. They can be passed through `task.spawn(#worker, channelId)` as ordinary NUMBER arguments. The ID is copied; the Channel itself remains owned by the runtime and is shared explicitly by all tasks that receive the handle.

`set` and `var` support NUMBER, BOOL, NULL, STRING, LIST, and OBJECT. LIST and OBJECT graphs are recursively deep-copied, including nested collections. FILE handles are rejected because they belong to a VM-local file table. A failed set leaves the previous value unchanged. Keys must be nonempty and no longer than `FLAT_VAR_NAME_MAX` bytes. Channel IDs are positive whole NUMBER values no greater than `9007199254740991` (the largest integer exactly representable by the runtime NUMBER representation); they are runtime-local and must not be persisted as globally unique identifiers.

## Per-function failure behavior

| Function | Important failure details |
|---|---|
| `channel.create()` | `.context` when called without the runtime task bridge; `.failed` if runtime allocation fails |
| `channel.set()` | `.args` for malformed arguments; `.context` without a runtime task; `.failed` for an invalid handle/value, copy/allocation failure, or contention that cannot be converted into a scheduler wait (for example, a wait cycle or attempting to suspend while holding another Channel transaction); `.busy` is a defensive result if contention remains on the immediate retry after a wake-registration race |
| `channel.var()` | `.args` for malformed arguments; `.context` without a runtime task; `.missing` for an invalid handle, absent key, or a value-copy failure; `.busy` can occur if contention remains on the immediate retry after a wake-registration race |
| `channel.lock()` | `.args` for invalid ID/context/arguments; `.failed` when the transaction cannot be acquired or snapshotted, or a contention wait is rejected because of a cycle / existing transaction ownership |
| `channel.unlock()` / `channel.revert()` | `.args` for invalid ID; `.failed` if the current task does not own an active transaction or the operation cannot complete |
| `channel.destroy()` | `.args` for invalid ID; `.failed` while locked, while another task holds a registered reference, or when the handle is invalid |

These details are panic reasons; use the FlatL `?` or `~` line modifiers when the caller intends to handle a recoverable native failure. In the normal FlatL task bridge, contention is handled as a scheduler wait/retry. The native `.busy` detail is a defensive path for a race where the Channel becomes busy again between waiter registration and the immediate retry. The lower-level `flat_runtime_channel_set()` / `flat_runtime_channel_var()` C APIs return `-2` when a caller without a scheduler continuation encounters a transaction owned by another task.

## Transaction and scheduler behavior

Each ordinary operation is serialized by the Channel's platform `FlatMutex` gate. A transaction is owned by a nonzero task ID:

- The owner can call `set` and `var` while the transaction is held.
- A different task accessing that Channel through the FlatL task natives enters `WAITING` on the transaction owner and retries the same native instruction after the owner commits or aborts. This wait is possible only when the scheduler can register a valid dependency without creating a wait cycle. A task may not suspend while it owns **any** Channel transaction: if it contends for another Channel while already holding one, the operation fails instead of waiting. The C API continues to return `-2` for a busy operation because it has no implicit scheduler context.
- `lock` is **not reentrant**: calling it again while the same task already owns that Channel transaction fails; it does not increase a lock depth.
- `unlock` commits and releases ownership. Calling it without owning the active transaction fails.
- `revert` restores the original snapshot and keeps ownership, so more edits can be made before commit. Repeated `revert` calls restore that same snapshot taken by the original `lock`, not a new checkpoint.
- A Channel cannot be destroyed while a transaction is active.
- If the owner completes, fails, or is cancelled, its open transactions are automatically rolled back and unlocked.

To keep a transaction atomic across multiple VM instructions, the cooperative scheduler gives runnable transaction owners priority until they release their transactions. A contending task records a dependency on the current transaction owner. This edge participates in the same wait-cycle detection as `task.wait()`, so a transaction owner cannot create a cycle by waiting (directly or indirectly) on a task that is waiting for its Channel. `task.wait()` is rejected while the current task owns any Channel transaction; this avoids suspending a task while it holds a lock. In cooperative mode (including FLEditor WASM), the scheduler is single-threaded. Supported native hosts may separately enable the runtime worker pool; that mode uses the platform synchronization layer and native-module capability gates. This priority rule is not, by itself, a general thread-safety guarantee.

`channel.destroy()` is explicit. A direct numeric Channel ID passed as a `task.spawn()` argument is registered as a child-task reference before the child becomes runnable. Creating a Channel does not tie its lifetime to the creating task: Channels remain runtime-owned until explicit `channel.destroy()` or runtime teardown. In addition, a task is registered as a holder when it first accesses a live Channel through `channel.set`, `channel.var`, or `channel.lock`; this also means a handle extracted from a nested LIST/OBJECT argument becomes protected once the task actually uses it through one of those operations. Nested IDs are **not** pre-scanned or pinned at spawn time. References are released when the task completes, fails, is cancelled, or is destroyed. A task may destroy a Channel when it is the only remaining holder (its own reference does not block its destroy); a host-level destroy is rejected while any task reference exists. Since handles are ordinary NUMBER values, any direct numeric spawn argument equal to a live Channel ID is conservatively treated as a handle (even if the caller intended an unrelated number). Runtime destruction returns busy while any Channel remains registered.

## Practical transaction pattern

`examples/task_channel/transaction_rollback.fl` demonstrates the complete lifecycle: the worker locks the Channel, writes a tentative value, calls `revert()` to restore the snapshot while keeping ownership, writes the corrected value, then calls `unlock()` to commit. The parent waits for the worker and reads the committed value. The matching FLEditor copy is under `docs/fleditor_site/examples/task_channel/transaction_rollback.fl`.

## Event logging

When `flvm` is started with `--show-channel-log`, the runtime emits structured events for `create`, `set`, `var`, `lock`, `unlock`, `revert`, and `destroy`. Records include task/Channel IDs when available, variable name, value type, action, and a short rejection reason. Stored values are deliberately never logged. Logging is disabled by default; `--log-buffer-size N` enables bounded buffering.

## Diagnostics

Invalid IDs, missing keys, invalid values, and transaction misuse use `channel.*` panic details. A task-native set/var/lock blocked by another task's transaction is not a failure: it enters `WAITING` and retries after wakeup. Direct C API callers still receive the documented busy result when they do not have a scheduler continuation.
