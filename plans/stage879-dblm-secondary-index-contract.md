# Stage879 — DBLM Secondary Index Contract

## Goal

Define the persistent representation, value semantics, lifecycle and transaction contract for opt-in secondary indexes before adding index maintenance or query-planner acceleration. This stage is intentionally design-only: no secondary-index data is written and no existing DBLM behavior changes.

## Design principles

- Secondary indexes are opt-in and belong to one LMDB environment.
- The primary default DBI remains authoritative. An index is derived data and can be dropped/rebuilt without changing primary records.
- Every future primary write and all corresponding index changes must occur in the same LMDB write transaction. This applies equally to convenience `dblm.set/del` and explicit write transactions.
- Index maintenance must never be inferred from arbitrary binary KV values. Only valid JSON objects are candidates for JSON-path extraction; malformed JSON, arrays at the root, and non-JSON values do not produce entries.
- Indexes do not change the semantics of `dblm.find` or filtered `dblm.count`. No query acceleration may be claimed until a later planner can prove that a predicate is compatible with a registered index.

## Proposed public API

The following signatures are the proposed contract for the implementation stage:

| Function | Signature | Contract |
|---|---|---|
The API is delivered incrementally. Stage880 implements the persistent definition catalog. Stage881 adds atomic materialization/backfill and write maintenance. Stage882 adds exact scalar lookup over READY indexes. Automatic JSON_QUERY planner integration remains deferred. A definition is not query-ready until `indexBuild` publishes READY.

| Function | Signature | Contract |
|---|---|---|
| `dblm.indexDefine` | `dblm.indexDefine(db, name, jsonPath, unique?)` | Persist an index definition; reject an existing name. `unique` defaults to `false`. |
| `dblm.indexDrop` | `dblm.indexDrop(db, name)` | Remove a definition; return `false` when the name does not exist. |
| `dblm.indexList` | `dblm.indexList(db)` | Return definitions in deterministic name order. |
| `dblm.indexBuild` | `dblm.indexBuild(db, name)` | Backfill a previously defined index and mark it query-ready atomically (implemented in Stage881). |
| `dblm.indexLookup` | `dblm.indexLookup(dbOrTransaction, name, value, limit?, offset?)` | Exact lookup by one scalar value; returns primary keys in LMDB byte order. |

Schema definition/drop are operations on a DB handle, not an already-open transaction handle. Future lookup accepts either a DB or transaction handle and observes that transaction's snapshot. `limit`/`offset` follow the non-negative pagination rules used by `dblm.find`; a zero limit returns an empty list.

## JSON path contract (initial version)

- Paths address nested object properties using dot-separated, non-empty property names, e.g. `profile.email`.
- No array indexes, wildcards, filters, quoted property syntax or implicit array expansion in this first version.
- A missing property, JSON `null`, object or array produces no index entry.
- Supported leaf values are STRING, NUMBER and BOOL. Type tags are part of the encoded index key, so string `"12"`, number `12` and boolean `true` cannot collide.
- Extraction is single-valued: one primary record contributes at most one entry per index.

## Index storage and ordering

- The primary default DBI remains unchanged.
- Each secondary index is stored in its own named DBI. Its LMDB key is the typed, canonical scalar encoding; its value is the original primary key bytes.
- Non-unique indexes use `MDB_DUPSORT`, allowing multiple primary keys for one indexed value. Duplicate values are ordered by LMDB's bytewise duplicate ordering.
- Unique indexes omit `MDB_DUPSORT`; a second primary record with the same typed scalar must fail its write with a stable `dblm.index.unique` error.
- Index metadata is stored in a reserved catalog DBI and includes the public name, JSON path, uniqueness flag and internal DBI identifier/name. Reserved DBI names are not exposed as user index names.
- User index names are validated and mapped to an internal DBI name; user input is never concatenated directly into an LMDB DBI name without validation/encoding.
- String index values use their exact UTF-8/byte representation plus a type tag. Number values use one canonical numeric representation shared by build, update and lookup. Boolean values use fixed one-byte payloads. The implementation must reject values that exceed LMDB's maximum key size rather than truncate them.

## Lifecycle and consistency

- `indexBuild` backfills existing primary records for a persisted `indexDefine` definition and publishes the READY state atomically. If extraction, uniqueness validation, LMDB insertion or commit fails, no partial index may be exposed as ready.
- `set` reads the old primary value, removes its prior extracted index entry (if any), extracts the new value and inserts the new entry before committing the primary replacement.
- `del` removes the old extracted index entry and primary record in one transaction. Deleting a missing primary key remains a no-op and must not alter an index.
- A non-JSON or unsupported JSON value is a valid primary KV value; it simply has no entry in any JSON-path index.
- If a unique index rejects an update, the primary value and all index entries remain unchanged.
- `indexDrop` removes derived index data and definition metadata; it never deletes primary records.
- Rebuild is expected to be atomic. If future scale requirements require chunked online rebuild, that must introduce an explicit BUILDING state and write-capture protocol rather than exposing a partially populated index as ready.

## Transaction behavior

- Index changes participate in the exact same `MDB_txn` as the primary write.
- A caller using `dblm.begin(db, "write")` sees and updates index entries through that transaction. Commit publishes both primary and derived data; abort rolls both back.
- Read transactions see a consistent primary/index snapshot.
- Convenience writes create one write transaction covering all active indexes.
- Index creation/drop are schema-level operations and must reject attempts to run while the same environment has an active write transaction owned by the caller, rather than silently opening a nested writer.

## Failure and recovery

- A missing catalog entry means an index does not exist; an orphaned internal DBI is treated as corruption and reported, not silently adopted.
- Metadata decoding validates version, name, path, uniqueness and DBI identity before the index is used.
- Index format is versioned from its first persisted release. An incompatible format must fail closed with a stable error and a documented rebuild/migration path.
- A diagnostic/verification operation may be added later to compare derived entries against primary records. Automatic repair is not part of this contract.

## Explicitly out of scope

- Automatic JSON_QUERY planner/index acceleration.
- Range/prefix comparisons over heterogeneous scalar types.
- Multi-valued indexes, array expansion, compound indexes and partial indexes.
- Case folding, locale collation or Unicode normalization.
- Online/chunked rebuild and background index maintenance.
- FLEditor IndexedDB persistence/export changes.

## Stage880–Stage882 delivery sequence

1. Stage880 adds a versioned persistent catalog and definition CRUD. Definitions are explicitly not query-ready.
2. Stage881 adds typed scalar extraction, named DBIs, atomic backfill/READY publication and same-transaction maintenance on set/delete. `indexList` reports readiness.
3. Stage882 adds exact-value lookup, typed query encoding, pagination, DB/transaction snapshot support and persistence validation. JSON_QUERY planner acceleration remains out of scope.

## Acceptance for this stage

- The public/API and storage contract is documented consistently in the roadmap and Native DBLM reference.
- No code path changes DBLM runtime behavior.
- Documentation generation and focused source/document consistency checks pass.
