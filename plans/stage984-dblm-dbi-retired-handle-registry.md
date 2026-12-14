# Stage984 — DBLM Retired DBI Handle Registry

## Goal

Integrate the transaction/cursor lease model into the DBLM runtime and change
secondary-index DROP to retire a named DBI without prematurely closing its
process-local handle. Preserve LMDB MVCC snapshots and the existing public
DBLM API.

## Registry model

- Registry entries are process-local and keyed by the shared environment plus
  physical named-DBI name.
- A physical DBI can have multiple generations. Each generation is visible to
  read transactions with LMDB snapshot IDs in the half-open interval
  `[start_txnid, end_txnid)`; `end_txnid == 0` means the active generation.
- Every tracked read transaction pins all generations visible to its snapshot
  when it begins. This deliberately includes transactions that have not opened
  an index cursor yet: an old snapshot may perform its first index lookup after
  another transaction has committed DROP.
- Secondary-index cursors separately increment/decrement `cursor_refs` through
  registry-aware cursor open/close helpers.
- A retired DBI handle is closed with `mdb_dbi_close()` only after every
  generation is retired and both transaction and cursor references are zero.
- If a DBI is discovered outside this process's tracked catalog lifecycle
  (for example, another process created it after this environment was opened),
  it is kept unmanaged and is not closed early. A transaction whose snapshot ID
  does not match a known local generation also marks the entry `keep_open`,
  preserving safety across an external create/recreate publication race. These
  are conservative fallbacks until a cross-process lease protocol exists.

## DROP and publication behavior

- `dblm.indexDrop()` now calls `mdb_drop(..., 0)`, removes the catalog definition,
  and marks the active generation's exclusive end as the DROP writer's LMDB
  transaction ID before commit. If commit fails, the retirement marker rolls
  back. After successful commit, the handle closes immediately if no old
  snapshot/cursor can still use it; otherwise it closes on the final release.
- A read transaction with snapshot ID lower than the DROP transaction ID can
  continue using the old generation, including opening its first cursor after
  DROP has committed. New snapshots do not see the dropped catalog definition.
- Recreating and building the same logical index starts a new generation for
  the same persistent physical DBI name. Old and new snapshots remain isolated
  by LMDB MVCC.
- A small per-environment publication gate holds new transaction begins only
  across the index-build/rebuild commit and local registry publication. Existing
  transactions do not wait and retain their snapshot. This closes the commit to
  registry-publication race without holding the global registry mutex across
  LMDB commit/fsync.
- Online rebuild publication retires the old physical DBI generation and
  registers the shadow DBI generation. Reset clears registry metadata after its
  exclusive `mdb_drop(..., 1)` reset transaction, without double-closing handles.

## Cross-process boundary

The registry and reference counts are local to one process. A process cannot
close another process's local DBI handle. `mdb_drop(..., 0)` preserves the named
DBI and lets other processes' old readers retain their MVCC snapshots. A process
that did not initiate the DROP may conservatively keep its local handle open
until environment close; new transactions still consult the committed catalog
and do not use the removed index. No shared DBI lease flags or cross-process
notification protocol is added in this stage.

## Tests

- Added DBLM integration case #206. It holds a real secondary-index cursor open
  in a read transaction while another thread calls `indexDrop()`, then verifies
  the old snapshot can open a second cursor after DROP, new snapshots no longer
  find the index, and the same index name can be recreated and queried.
- Existing #28 covers DROP with no active reader and same-name rebuild; #47
  covers read-snapshot lookup; #73 covers online rebuild publication; #195
  covers reset lifecycle.

## Scope boundaries

- No public API/schema changes.
- No cross-process shared lease protocol.
- No global decoded-catalog cache or catalog-generation cache.
- No transaction batching, `noSync`, or durability changes. Each
  `dblm.set(db, ...)` remains its own transaction.
- No WASM/Windows validation claim; native threads are used by case #206.

## Validation

- Full DBLM suite: 204/204 PASS.
- Focused cases #28, #47, #73, #195, #206: 5/5 PASS.
- New #206 integration executable: 10 consecutive GCC runs PASS and 10
  consecutive Clang runs PASS.
- Strict Clang syntax check of `src/lib/flat_dblm_runtime.c`: PASS.
- Native `flvm` and `flc` builds: PASS.
