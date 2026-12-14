# Stage993 — DBLM Process-local Immutable Catalog Cache Registry

## Goal

Implement the process-local immutable cache registry that owns decoded
`FlatDblmIndexDef` arrays by database identity and persistent catalog version.
This stage deliberately does not connect the registry to DBLM `set`/`del`
execution and does not add the public `indexCache` option. Those are separate
integration/configuration work.

## Registry contract

- Cache key: exact DBLM environment identity string + `catalog_epoch` +
  `catalog_generation`.
- Cache values are immutable arrays of decoded `FlatDblmIndexDef`; callers
  receive a const view and a version lease.
- The loader callback scans/decodes the caller's LMDB transaction snapshot and
  transfers ownership of its allocated array only after successful loading.
- Registry mutex is held only for lookup, refcount changes, publication, and
  list maintenance. The loader callback (including cursor scan/decode) runs
  outside the mutex.
- After loading, publication rechecks the key. If another thread published
  the same version, the fresh duplicate is discarded and the existing version
  is leased.
- Versions older than a newly observed version are retired. They are removed
  immediately only when their refcount is zero; otherwise their final release
  removes them.
- A late loader for an older LMDB snapshot must not retire a newer version.
  It is published as already retired and disappears when its lease is released.
- `clear(identity)` is an environment-lifecycle operation and returns `EBUSY`
  without mutating the registry if any version for that identity still has a
  lease. The caller must only clear after active transaction leases drain.
- Identity includes epoch/generation, so reset's new epoch cannot alias the
  previous catalog even if generation restarts at zero.

## Implementation

- Added `include/flat_dblm_catalog_cache.h` and
  `src/lib/flat_dblm_catalog_cache.c`.
- Added the module to Native and WASM DBLM source lists. No runtime operation
  consumes it yet; Stage994 will wire it to the autocommit write paths.
- The existing Stage897 transaction-local explicit-transaction cache remains
  unchanged.
- `indexCache` remains a future per-handle local numeric option (`0` disabled,
  `1` enabled/default), not persisted and not constrained to match across
  handles. It is not implemented in Stage993.

## Tests

Standalone native test target:

```sh
make test-dblm-catalog-cache-registry
```

Case #215 covers:

1. Same-version hit and lease reuse.
2. Isolation between different database identities.
3. New generation retires an old version only after its last lease.
4. A late old-snapshot load does not evict a newer cached generation.
5. Clearing an identity with active leases returns `EBUSY` and preserves state.
6. Loader failure publishes no cache entry.
7. Concurrent duplicate loads publish exactly one immutable version.
8. Epoch/generation keying accepts reset's new epoch.
9. Reset epoch keeps old pinned definitions separate from the new epoch.

The tests use real LMDB environments and read transactions; they test the
registry module directly, not the DBLM runtime call paths.

## Validation

- GCC: 9/9 checks passed; 10 consecutive complete runs passed.
- Clang: 9/9 checks passed; syntax-only check passed.
- Clang built `bin/flvm` with the new module linked. Only warning was the
  existing vendored LMDB unused `excl` parameter.
- Stage992 runtime tests #213/#214 passed (2/2).
- Focused regressions #90, #112, #149, #187, #194, #195 passed (6/6).
- The Stage993 standalone registry suite is not a replacement for a full DBLM
  runtime suite; no full-suite pass is claimed here.

## Scope boundaries

- No `set`/`del` integration or global-cache reads in DBLM runtime.
- No public `indexCache` option yet.
- No changes to Stage897 transaction-local cache behavior.
- No schema metadata changes; Stage992 epoch/generation remains authoritative.
- No durability, batching, `noSync`, DBI DROP, or query semantics changes.
