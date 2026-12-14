# Stage994 — DBLM Autocommit Catalog Cache Integration

## Goal

Connect the Stage993 process-local immutable catalog cache to the DBLM
secondary-index maintenance path used by autocommit `set` and `del` operations.
The cache registry itself remains the Stage993 implementation; this stage
provides the runtime snapshot-version lookup and integration boundary.

## Runtime behavior

- `dblm_index_update_record_ex()` is the common secondary-index maintenance
  path used by `set` and `del`.
- When called for an autocommit operation (`tx_owner == NULL`), it obtains
  `catalog_epoch` and `catalog_generation` from the exact LMDB transaction
  snapshot that will consume the decoded definitions.
- It acquires the immutable cache version keyed by the canonical environment
  path + epoch + generation. The loader scans and decodes the index catalog
  from that same LMDB transaction, outside the registry mutex.
- The immutable definitions are copied into the operation's bounded stack
  array while the version lease is held, then the lease is released. Index
  DBI opening and maintenance continue against the same LMDB transaction.
- When called for an explicit transaction, the code continues to use the
  Stage897 transaction-local snapshot cache. It does not consult the global
  cache.
- Last-reference environment shutdown clears the cache entries for that
  environment identity before closing the LMDB environment.

## Tests

- Added FlatL case #216,
  `test/cases/dblm/216_autocommit_catalog_cache/`, covering:
  - first write at empty catalog generation;
  - writes after index definition and READY build publication;
  - two handles sharing one environment;
  - explicit transaction write and abort using the Stage897 cache;
  - autocommit delete;
  - drop/recreate of the same logical index name;
  - synchronous rebuild publication;
  - reset to a new epoch followed by a new index build and autocommit writes;
  - index consistency check after reset.
- Built the updated `bin/flvm` successfully with GCC. The existing warning in
  `native_dispatch.c` about possible truncation and the vendored LMDB unused
  parameter warning were observed; the build completed successfully.
- Runtime case #216 passed (1/1) against the Stage994 runtime.
- Focused runtime selection #75, #79, #83, #90, #112, #149, #187, #194,
  #195, #213, #214, and #216 passed (12/12).
- The complete DBLM suite selected 207 cases and reached case #77 without a
  reported failure, then exceeded the 300-second execution window. This is not
  a full-suite pass; later cases were not completed in that run.
- The Stage993 standalone real-LMDB registry test remains green: 9/9 checks,
  with 10 consecutive GCC runs passing. Clang syntax-only validation passed
  for the runtime, registry, and registry test sources.

## Scope boundaries

- `indexCache` public open option is not implemented yet. The current runtime
  uses the cache by default for autocommit index maintenance.
- No change to explicit transaction-local cache behavior from Stage897.
- No read/query-path cache integration.
- No cache statistics API.
- No change to schema generation publication from Stage992.
- No durability, batching, `noSync`, DBI DROP policy, or query semantics
  changes.
