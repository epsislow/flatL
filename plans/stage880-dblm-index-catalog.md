# Stage880 — DBLM Persistent Index Catalog

## Goal

Implement the first persistent schema layer for opt-in JSON-path secondary indexes. This stage stores validated index definitions in LMDB and exposes safe definition lifecycle APIs. It does not create secondary key/value entries or claim that an index can serve queries yet.

## Public API

| Function | Signature | Behavior |
|---|---|---|
| `dblm.indexDefine` | `dblm.indexDefine(db, name, jsonPath, unique?)` | Persist an index definition. `unique` defaults to `false`. Existing names are rejected. |
| `dblm.indexDrop` | `dblm.indexDrop(db, name)` | Remove a definition; return `false` if it does not exist. |
| `dblm.indexList` | `dblm.indexList(db)` | Return definitions ordered by name as `{name,path,unique}` objects. |

Schema operations require a DB handle, not a transaction handle. They use their own LMDB write transaction and reject a same-thread active explicit write transaction (`dblm.index.write_active`).

## Definition validation

- The catalog currently supports up to 32 definitions. Names are 1–48 ASCII characters from `[A-Za-z0-9_-]`.
- JSON paths are 1–256 ASCII characters and consist of dot-separated property segments. Each segment is 1–127 characters from `[A-Za-z0-9_-]`; empty segments and leading/trailing dots are rejected.
- The optional uniqueness argument must be BOOL.
- Duplicate names fail with `dblm.index.exists`; definitions are never silently replaced.

The deliberately narrow path grammar avoids ambiguity until quoted property names and escaped dots are designed.

## Persistent representation

- A reserved named DBI `__flat_dblm_index_catalog_v1` stores the catalog. It is separate from the primary default DBI.
- Catalog key: exact UTF-8/ASCII index name bytes.
- Catalog value: one-byte format version (`1`), one-byte uniqueness flag (`0`/`1`), then exact JSON path bytes.
- The catalog DBI is created atomically when an environment is first opened. The environment is configured for up to 64 named DBIs before open, leaving room for the catalog and future per-index DBIs. LMDB stores the named-DBI descriptor in the main DBI under a reserved key; DBLM hides that key from KV access, cursors, scans and public record counts.
- Catalog records are validated on listing. Invalid version, flags, lengths, name or path fail closed with `dblm.index.catalog_corrupt`.
- Definitions persist across close/reopen and are shared across FlatL handles using the same canonical environment path.

## Explicit non-goals in Stage880

- No per-index data DBIs or scalar key encoding yet.
- No backfill and no `indexLookup` API.
- No write-time maintenance in `set`/`del` yet.
- No JSON_QUERY planner integration or index acceleration.

Therefore `indexDefine` registers schema metadata only; it does not make an index query-ready. The following stage must add materialization/backfill and write maintenance together before exposing index reads. This prevents a catalog definition from being mistaken for a usable or current index.

## Validation

- Native build with DBLM enabled.
- Focused cases for persistence, deterministic listing, drop/missing-drop, invalid paths, duplicate names and schema operation during an active explicit write transaction.
- Existing DBLM tests remain green; full FlatL suites are not part of this stage.
