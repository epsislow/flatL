# Task and Channel examples

These programs are standalone FlatL entry points and can be opened in FLEditor.

- `parallel_inventory.fl` — starts three cooperative workers that reserve stock from one shared Channel. Each read/modify/write sequence is protected by a Channel transaction.
- `transaction_rollback.fl` — demonstrates `channel.lock()`, `channel.revert()` and `channel.unlock()`; the parent sees only the committed value.
- `task_results.fl` — waits for one successful and one failed child, then inspects `task.state()` and `task.result()`.
- `mutex_counter.fl` — uses a runtime-owned `sync.mx*` Mutex handle to serialize updates to a shared Channel.
- `named_lock.fl` — uses `sync.nlLock()` / `sync.nlUnlock()` to coordinate child tasks by a runtime-wide string name.
- `resource_lock.fl` — atomically reserves namespace/key sets with `sync.rl*` and demonstrates ownership probes.
- `wait_group.fl` — registers task IDs, closes the group, waits for terminal outcomes and reads the summary.
- `once.fl` — lets concurrent tasks share one scheduler-aware initialization block that executes exactly once.
- `atomic_counter.fl` — increments one runtime-owned signed 64-bit atomic counter from four concurrent tasks.
- `sync_lifecycle.fl` — composes Mutex, Named Lock, Resource Lock, WaitGroup, Once and Atomic in one task runtime.

FLEditor WASM runs these examples with the cooperative, single-thread scheduler. It does not start a native worker pool or browser Web Workers.

