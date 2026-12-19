# Stage1069 – DBMAR Native Connection Manager Progress

## Increment 5 – Collection and row helpers

Added manager-owned, mutex-protected wrappers for the remaining result helpers:

- `flat_dbmar_manager_column_names()`
- `flat_dbmar_manager_row()`
- `flat_dbmar_manager_row_obj()`

Each wrapper validates the external generation-safe statement ID while holding the manager mutex, delegates to the existing runtime helper using the internal statement ID, and releases the mutex only after the helper completes. This is important for `row()` and `row_obj()`, because they fetch and materialize the current result row as one stateful operation.

The public DBMAR module API and runtime implementation are unchanged. The manager remains a separate native boundary intended for the upcoming bridge; callers must not access `manager.runtime` directly while it is active.

## Validation for increment 5

- C11 syntax check with `FLAT_WITH_DBMAR=1`, bundled Connector/C headers, and `-Wall -Wextra -Werror` for `flat_dbmar_runtime.c` and `flat_dbmar_manager.c`: passed.
- Full native build and DBMAR integration tests: not run in this increment.
- Concurrency behavior remains serialized by the manager-wide mutex; per-connection parallelism is intentionally deferred.

## Remaining Stage1069 work

- Add executable tests for two managers, multiple connections/statements, stale IDs, and close/finalize lifecycle.
- Validate manager operations against a live MariaDB/MySQL server.
- Revisit shutdown contract: manager destruction must only occur after callers have stopped entering manager APIs. The internal mutex cannot make destruction safe against new calls after the object lifetime ends.
