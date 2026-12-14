# Stage991 — DBLM Catalog Generation Cache: Architecture & Tests

## Goal

Document and validate the consistency contract for a future process-local,
generation-versioned cache of decoded secondary-index definitions. This is a
planning and test-only stage. It does not integrate a global cache into DBLM
and does not change production runtime behavior.

## Existing behavior and evidence

- Stage897 already provides a transaction-local cache of validated secondary
  index definitions for explicit write transactions. It is populated from the
  transaction's LMDB snapshot and released on commit/abort.
- Stage983 investigated `mdb_drop(..., 0|1)`, old cursors/readers, same-name
  recreation, cross-process behavior, and a test-only lease/refcount model.
- Stage984 integrated process-local retired DBI-handle generations and
  transaction/cursor references. Its registry concerns DBI handle lifetime,
  not decoded catalog definitions.
- Stages 985–990 further exercised cross-process index generations, lifecycle
  stress, reset, writer serialization, and simultaneous reset.
- None of those stages implemented or tested a persistent catalog-generation
  invalidation protocol for a global decoded-definition cache. Stage991's new
  probe is an independent model of the proposed contract, not evidence that
  DBLM runtime already implements it.

## Proposed architecture

### Persistent version identity

Store two metadata values in the same LMDB metadata DBI as the catalog:

- `catalog_epoch`: changes when the database is reset/recreated.
- `catalog_generation`: increases for every committed catalog/schema
  publication within an epoch.

The cache identity is `(database identity, catalog_epoch,
catalog_generation)`. The epoch prevents a reset database whose generation
counter restarts from aliasing an old in-memory cache entry.

### Atomic publication

Every catalog mutation and its generation increment must occur in the same
LMDB write transaction. The increment becomes visible only if that transaction
commits. An aborted or failed mutation must not publish a new generation.

Operations that publish a catalog change include `indexDefine`, `indexBuild`,
`indexDrop`, `indexRebuild`, and `reset`. The implementation must define the
precise publication point for each operation; incrementing at operation start
is not acceptable. If an operation has multiple internal phases, only the
transaction that makes the new catalog state visible advances the generation.

Reset publishes a new epoch and a fresh generation in the reset transaction.

### Transaction snapshot rule

Every transaction that needs decoded index definitions reads both metadata
values through its own LMDB transaction handle. It must not read the generation
from an unrelated global variable or in a separate transaction: that could
pair a new generation with an older catalog snapshot.

A transaction pins an immutable decoded-definition cache version matching the
identity read from its own snapshot. Old transactions keep their old version;
new transactions naturally select the newer version. No active transaction is
forced to adopt a newer catalog.

### Process-local cache and lifecycle

- The decoded-definition cache is process-local; LMDB metadata is the
  cross-process source of truth.
- Cache versions are immutable and keyed by database identity, epoch, and
  generation.
- A transaction acquires a reference to its version and releases it on
  commit/abort/teardown.
- The current version may remain resident with zero references for reuse.
- Once a process observes a newer epoch/generation, older local versions are
  retired. A retired version is freed only after its reference count reaches
  zero.
- Cache lookup/publication and reference changes use a short local mutex.
  LMDB catalog scanning and decoding happen outside that mutex. Publication
  rechecks for a version another thread may have loaded concurrently.
- No cross-process notifications, shared refcounts, or distributed mutex are
  required. Each new transaction checks persistent metadata in its own
  snapshot.

### Stage897 compatibility

The Stage897 explicit-transaction cache remains transaction-scoped. The future
global cache may supply immutable decoded definitions for a matching snapshot,
but an explicit transaction must pin/own a safe transaction-local reference
for its lifetime. Autocommit `set`/`del` may reuse the process-local version
when the operation's own transaction sees the same epoch/generation. Neither
path may observe definitions from a newer snapshot.

## Test-only validation

Added native standalone probe:

- Source: `test/cases/dblm/212_catalog_generation_cache_tests/catalog_generation_cache_tests.c`
- Make target: `test-dblm-catalog-generation-cache`
- It compiles against the repository's vendored LMDB sources and implements a
  deliberately small test-only cache model. It does not include DBLM runtime
  code and must not be described as runtime integration coverage.

Coverage:

| ID | Scenario | Assertion |
|---|---|---|
| C1 | Two same-process transactions with different snapshots | Each pins the definition set from its own generation |
| C2 | Process A retains a local cache; process B publishes a catalog change | A's next transaction sees the new persistent generation and refreshes |
| C3 | Old snapshot remains active across drop/recreate | Old and new transactions retain distinct immutable definitions |
| C4 | 128 active transactions on one generation | Refcount reaches 128; newer generation retires the old version; final release permits reclamation |
| C5 | Define/build/drop/rebuild publication events | Each successful modeled publication increments generation once |
| C6 | Catalog write transaction abort | The visible generation and definitions remain unchanged |
| C7 | Reset | New epoch prevents cache identity collision when generation restarts |
| C8 | Concurrent threads request the same missing generation | One published cache version is shared safely; no duplicate resident version |
| C9 | Explicit transaction-local and autocommit-style consumers | Old explicit snapshot remains isolated while a new operation uses the new definitions |

C5 validates the generation-publication contract in the model; it does not
exercise each production DBLM schema API. C9 validates isolation in the model;
Stage897 case #75 remains the existing runtime test for transaction-local
behavior. Full integration coverage is deferred until the runtime cache exists.

## Scope boundaries

- No production source changes or DBLM runtime integration.
- No public API changes.
- No changes to `mdb_drop()` policy or Stage984 DBI registry behavior.
- No cross-process notification/lease protocol.
- No transaction batching, `noSync`, or durability changes.
- Native POSIX only for fork/thread portions; no WASM/Windows claim.

## Validation

- `make test-dblm-catalog-generation-cache TEST_BIN=/tmp/flatl-stage991-cache-test`
  builds the test-only probe against vendored LMDB.
- Run the probe repeatedly; report compiler and exact repeat count.
- Run existing DBLM case #75 to retain Stage897 regression coverage.
- No claim of full DBLM suite or runtime cache integration from this stage.

## Next stages (proposed)

- Stage992: implement persistent epoch/generation metadata and atomic schema
  publication, with runtime integration tests.
- Stage993: implement the immutable process-local version registry and
  reference lifecycle.
- Stage994: integrate autocommit `set`/`del`.
- Stage995: integrate explicit transaction compatibility with Stage897.
- Stage996: stress cross-process, multi-thread, reset, drop/recreate, and
  high-concurrency transaction scenarios; compare `perf[46]` against the
  recorded 5.98-second 500K/25K run.
