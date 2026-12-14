# Stage987 — DBLM Internal DBI Lifecycle Audit

## Goal

Audit every long-lived and resettable DBI outside the Stage984 secondary JSON
index registry. Record actual open/use/drop/close paths, distinguish `clear()`
from `reset()`, and define evidence required before extending the registry.
This is an audit stage: no production lifecycle changes are authorized here.

## Audited DBI inventory

| DBI | Open and use | Normal lifetime | `clear()` | `reset()` |
|---|---|---|---|---|
| Main unnamed DBI (`global->dbi`) | Opened once in `flat_dblm_open_ex()` with `mdb_dbi_open(txn, NULL, 0, ...)`; stores public records and reserved metadata keys | Kept for the environment lifetime; closed at final local environment release | Public records are deleted through the normal write-transaction delete path; DBI remains | DBI remains; public records are deleted |
| `__flat_dblm_index_catalog_v1` | Opened at environment initialization; queried/updated by JSON index schema and query paths | Kept for the environment lifetime | Definitions and READY state are preserved | `mdb_drop(..., 1)` then recreated in the reset transaction |
| `__flat_dblm_rebuild_meta_v1` | Opened at environment initialization; stores online rebuild journal/orphan metadata | Kept for the environment lifetime | Preserved | `mdb_drop(..., 1)` then recreated |
| `__flat_dblm_keytag_settings_v1` | Opened at environment initialization; stores Key Tags mode/configuration, next-ID and backfill state | Kept for the environment lifetime | Preserved; record deletion updates dependent postings but not mode configuration | Deliberately retained; reset removes next-ID/backfill markers and rewrites numeric-index state as needed |
| `__flat_dblm_keytags_v1` (postings) | Opened at environment initialization with `MDB_DUPSORT`; maintained in the same write transaction as primary records | Kept for the environment lifetime | Each deleted record removes its postings in the same transaction | `mdb_drop(..., 1)` then recreated |
| `__flat_dblm_keytag_hash_v1` | Opened at environment initialization with `MDB_DUPSORT`; canonical-tag hash to dictionary-ID lookup | Kept for the environment lifetime | Entries are removed as tags become unused through record deletion; DBI remains | `mdb_drop(..., 1)` then recreated |
| `__flat_dblm_keytag_records_v1` | Opened at environment initialization; dictionary ID to canonical tag records | Kept for the environment lifetime | Dictionary entries are maintained by normal Key Tags deletion logic; DBI remains | `mdb_drop(..., 1)` then recreated |
| `__flat_dblm_numeric_keytags_v1` | Opened only when numeric Key Tags indexing is enabled, with `MDB_DUPSORT`; maintained with Key Tags updates | Kept for the environment lifetime when enabled | Numeric postings are removed in the same record-delete transaction | `mdb_drop(..., 1)` then recreated when numeric indexing is enabled |
| `__flat_dblm_idx_*` secondary JSON index DBIs | Opened from catalog definitions; used by JSON secondary-index lookup/build/rebuild | Process-local Stage984 registry tracks generations and transaction/cursor refs | Index definitions and READY state remain; per-record postings are removed transactionally | Physical index DBIs are discovered and dropped with `mdb_drop(..., 1)`; registry metadata is cleared after commit |

## Lifecycle findings grounded in the current source

### Environment open and final close

- `flat_dblm_open_ex()` opens the main DBI, catalog, rebuild metadata,
  Key Tags settings, postings, hash, and records DBIs in one initialization
  transaction. The numeric Key Tags DBI is opened only when numeric indexing
  is enabled.
- These DBI handles are stored on `FlatDblmGlobalEnv` and shared by local
  DBLM handles using the same published environment.
- The final local environment release closes the secondary-index registry,
  then closes numeric, Key Tags records/hash/postings/settings, rebuild,
  catalog, and main DBI handles before `mdb_env_close()`.
- This is environment ownership, not a per-transaction DBI lease registry.
  Ordinary DBI operations use the long-lived handles while each operation's
  LMDB transaction provides its data snapshot.

### `clear()` is not a DBI drop

- `flat_native_dblm_clear()` delegates to `dblm_delete_selected()` with the
  select-all selector.
- `dblm_delete_selected()` starts one explicit DBLM write transaction and
  streams primary records through `flat_dblm_scan_delete()`.
- The record deletion callback uses the ordinary DBLM delete path, which
  removes secondary JSON index postings and Key Tags/numeric postings in the
  same transaction as the primary record.
- `clear()` therefore preserves the catalog, READY JSON index DBIs, Key Tags
  DBIs, settings, and rebuild metadata. It does not call `mdb_drop()`.

### `reset()` is the DBI lifecycle boundary

- `flat_dblm_reset_begin()` reserves the local environment only when its
  process-local global environment has exactly one reference and no local
  writer is active. It changes the local state so new local opens wait.
- This gate is process-local. It does not count handles, transactions, or
  cursors in another OS process using the same LMDB path.
- `flat_dblm_reset()` drops discovered `__flat_dblm_idx_*` DBIs with
  `mdb_drop(..., 1)`, then drops catalog, rebuild, Key Tags postings, hash,
  records, and optional numeric DBIs with `mdb_drop(..., 1)`.
- It recreates catalog, rebuild, postings, hash, records, and optional numeric
  DBIs in the same reset write transaction. The Key Tags settings DBI and main
  DBI are intentionally retained.
- After commit, the local secondary-index registry is cleared and the global
  environment's DBI fields are replaced with the newly opened handles.
- Reset does not route Key Tags or the other internal DBIs through the
  Stage984 retired-generation/refcount registry.

## Decisions

1. Do not extend the Stage984 registry to every internal DBI by default.
   The current internal DBIs are long-lived environment handles and are not
   individually dropped during normal record writes or `clear()`.
2. Keep `clear()` as transactional record deletion. It must preserve JSON
   index definitions/READY state and Key Tags configuration while deleting
   corresponding postings atomically with records.
3. Treat `reset()` as the one operation that invalidates/recreates multiple
   named DBIs. Its current `refs == 1` gate proves only local exclusivity.
4. Do not claim that process-local `reset_begin()` protects another process.
   The cross-process behavior of `mdb_drop(..., 1)` with remote processes
   retaining DBI handles or read snapshots is not established by the current
   Stage985/986 tests.
5. Keep `__flat_dblm_keytag_settings_v1` outside the reset drop set unless a
   separately approved migration changes the persistence contract.
6. Keep the main unnamed DBI outside the named-DBI retirement registry.

## Risks and unanswered questions

- Does `mdb_drop(..., 1)` in process A while process B has the same named DBIs
  open preserve B's old read snapshot and avoid invalidating B's DBI handle?
  Stage985/986 cover secondary JSON index `mdb_drop(..., 0)`, not reset's
  `del=1` behavior.
- After A resets and recreates the same internal DBI names, what does B's
  already-open handle resolve for a new transaction? This needs direct
  two-process tests for Key Tags postings/hash/records and numeric postings.
- If B performs Key Tags writes after A's reset, verify that cached DBI handles
  address the recreated DBIs and that dictionary IDs/settings remain coherent.
- If reset fails before commit, verify transaction abort leaves all old DBIs
  and the process-local global handle fields usable. If commit succeeds but
  local publication/cleanup is interrupted, verify recovery after environment
  reopen.
- Online rebuild's shadow/source/delta DBIs have separate create/drop paths.
  They are secondary-index/rebuild lifecycle resources and should remain in
  the Stage984/online-rebuild audit, not be conflated with Key Tags dictionaries.

## Proposed Stage988 test scope

Before changing runtime lifecycle code, add native two-process tests:

1. Process B opens Key Tags mode and numeric Key Tags mode, establishes an old
   read transaction, and performs Key Tags queries before A resets.
2. Process A calls `dblm.reset()` and commits, recreating the internal DBIs.
3. B verifies the old transaction's snapshot and then uses a new transaction
   to query the post-reset database.
4. B performs a new write after reset; verify postings, hash, dictionary
   records, and numeric ranges against the primary record.
5. Repeat with B closing/reopening its environment after A exits.
6. Include a reset attempt while B is open to record the current cross-process
   behavior; do not assume `dblm.reset.busy` can detect remote users.
7. Add failure/abort coverage where feasible without fault-injection changes
   to production code.

Test both Key Tags with numeric indexing disabled and enabled. Use independent
process-local runtimes and open the LMDB path after `fork()`; do not inherit an
already-open environment. Synchronize with pipes and always reap children.

## Scope boundaries

- No production runtime changes.
- No changes to public DBLM APIs, LMDB durability, transaction boundaries, or
  `dblm.set()` autocommit semantics.
- No shared leases, process notifications, lock-file protocol, or `noSync`.
- No claim of Windows or WASM validation from POSIX tests.
- No Key Tags registry extension until Stage988 demonstrates a concrete need.

## Source locations reviewed

- `src/lib/flat_dblm_runtime.c`: DBI names, registry helpers, environment open
  and final close, Key Tags maintenance, JSON index lifecycle, reset gate and
  reset transaction.
- `src/lib/mod_dblm.c`: `dblm.clear()` and `dblm.reset()` native entry points,
  shared delete-selection transaction.
- `include/flat_dblm_runtime.h`: reset lifecycle declarations.
- `doc_src/natives/dblm.md`: public `clear()` and `reset()` semantics.
- `plans/stage907-dblm-bulk-delete-and-reset.md`: approved API behavior.
- `plans/stage935-dblm-key-tag-indexes.md`: Key Tags index architecture.
