# Stage935 — DBLM primary-key tags and typed key indexes

## Goal

Add opt-in secondary indexes derived from structured segments in DBLM primary keys. The feature must make key-field filtering practical for databases with millions of primary records, without loading the complete index or primary-key set into RAM. Key Tags and JSON_QUERY remain separate filter expressions. The key-filter parameter also retains the existing primary-key selector capabilities through a reserved `=` prefix, so no additional selector parameter is needed.

This document records the approved design decisions for Stage935. It is a plan, not a statement that the implementation is already present in Stage934.

## Open option and persistent database configuration

- If omitted, `keyTagMode` defaults to `0`; `dblm.open(path, { keyTagMode: 0 })` means key-tag indexing is disabled.
- `dblm.open(path, { keyTagMode: 1 })` enables Boolean, Integer, and String key tags.
- `keyTagMode` is numeric so additional modes can be introduced later.
- The selected mode is persistent database configuration, not a per-handle preference.
- Store the configuration in a reserved settings DBI, proposed name `__flat_dblm_keytag_settings_v1` (the exact internal name may be adjusted consistently during implementation).
- Persist at least the configured mode, key-tag format version, build status, and resumable backfill progress.
- An existing database configured with a nonzero mode must not be opened with a different requested mode. In particular, opening a database configured with `keyTagMode: 1` using `keyTagMode: 0` must fail with a specific DBLM panic reason rather than silently disabling index maintenance. A future mode change requires an explicit migration operation.
- Concurrent opens must serialize configuration initialization and reject incompatible options deterministically.
- When mode 1 is first enabled on a populated database, existing records must be backfilled. Backfill is resumable and batch-based, not one unbounded writer transaction. New `set`/`del` operations maintain tags transactionally while the index is BUILDING. The planner must not use incomplete postings; it uses a correctness-preserving primary scan until the index becomes READY.

## Primary-key segment syntax

The primary key is split into segments by `/`. Each segment has one of three forms:

1. `field` — Boolean/presence tag. The field is present with Boolean value `true`.
2. `field=integer` — Integer tag. Only integer values are allowed; decimal/fractional values are not allowed in primary-key tags.
3. `field:string` — String tag. The string value cannot contain `:` or `/`; `/` remains the segment separator.

Examples:

```text
stock
stock=3
location=101
username:Bob
platform:mobile
stock=23/location=101
stock/isOrder/location=101
username:Bob/platform:mobile
```

Integer and String are distinct types: `location=101` is not equivalent to `location:101`. Decimal values belong in the record value, not in the primary key.

A primary key whose first byte is `#` is excluded entirely from key-tag parsing and indexing. It remains a normal primary record and remains accessible through ordinary primary-key APIs. Examples include `#anything` and `#anything.blairkakg29381.4/\\etc`. A `#` occurring anywhere other than byte zero has no special meaning.

The `*` byte is globally reserved and is invalid in every stored primary key, regardless of `keyTagMode`. Validate this before optional Key Tags parsing so databases with Key Tags disabled enforce the same keyspace rule. `dblm.set()` and every other path that creates a primary record must reject a key containing `*` atomically. The `*` byte remains valid in query syntax only: `*` and `=*` mean no key filter, and `=name/*` uses it as the selector's prefix wildcard; in the latter form it is syntax, not part of a stored key.

When opening/enabling Key Tags on an existing database or running a backfill, scan validation must detect any legacy primary key containing `*`. Such a key is an integrity/format error: report it deterministically, do not silently omit it, and do not mark the Key Tags index READY. The implementation must define a recoverable error/status path so the database is not falsely presented as having complete Key Tags coverage. Existing legacy keys must be migrated/renamed or removed before a successful backfill can complete.

Malformed or unrepresentable tag segments must never be silently skipped if that could make indexed queries return false negatives. The implementation must define validation and fail the write atomically when a key cannot be indexed under the configured format.

The following syntax details must be explicitly finalized in implementation/tests rather than guessed: integer range and canonicalization (including sign and leading zeroes), allowed field-name bytes, UTF-8 policy, empty segments/fields/values, repeated fields, and maximum segment/tag counts. Repeated Boolean fields are logically one presence tag. Repeated values for the same field are allowed and each distinct typed value is indexed; duplicate postings for the same primary key/tag are deduplicated.

## LMDB index layout

Use one reserved key-tag index DBI with `MDB_DUPSORT`, proposed name `__flat_dblm_keytags_v1`. Do not create a separate DBI per tag type. The first byte of each encoded index key is a numeric type discriminator:

- `0` — Boolean/presence.
- `1` — Integer.
- `2` — String.

This discriminator is an internal tag type, not `keyTagMode`.

The duplicate value is the original primary key. LMDB already enforces its environment-specific maximum for primary keys; because DUPSORT duplicate values have the same maximum, this remains compatible with keys that are valid in the primary DBI. The conservative 511-byte application ceiling applies to the encoded key-tag index key, not as a new global cap on primary-key length. A logical illustration of entries is:

```text
index key                         duplicate primary-key value
[00] + field("stock")             stock=3/location=101
[00] + field("location")          stock=3/location=101
[01] + field("stock") + int(3)    stock=3/location=101
[01] + field("location") + int(101) stock=3/location=101
[02] + hash(field,value)           username:Bob/platform:mobile
[02] + hash(field,value)           platform:mobile/username:Bob
```

The notation above is conceptual, not the final byte-level encoding. Field boundaries and integer encoding must be unambiguous and bounded by the chosen application-level key-tag size limit. Stage934 vendors LMDB 0.9.90 with `MDB_MAXKEYSIZE` set to 0, meaning the effective maximum is calculated from the environment/page size. The application-level key-tag format should use a conservative 511-byte ceiling for encoded index keys; implementation must still check the actual environment limit returned by `mdb_env_get_maxkeysize()` and the DUPSORT duplicate-value limit. Do not change the vendored LMDB configuration merely to support key tags.

### Typed index behavior

- Boolean: index field presence; `field exists` and `field = true` use the presence posting. `field = false` means absence and must be planned as a complement relative to the selected primary-record universe, not as a positive posting.
- Integer: use an order-preserving signed integer encoding in the same DBI so equality and range predicates can use LMDB B-tree ordering. Support exact equality and numeric range comparisons such as `>`, `>=`, `<`, `<=`, and `between` when the query grammar supports the operator. Integer width/range must be fixed before implementation.
- String: use a fixed-size hash of the field/value pair for exact lookup, with the original primary key re-read and its parsed tag verified before accepting a candidate. Hash collisions must never produce incorrect results. String prefix/range behavior is not promised by the hash index in this stage.
- All index operations are B-tree seeks/cursor walks; never materialize all tag entries or all primary keys in memory. Range execution visits only the matching index interval plus result candidates.

## Atomic maintenance and consistency

- `dblm.set`: parse/index the primary key and insert all tag postings in the same LMDB write transaction as the primary record.
- `dblm.del`, `dblm.delWhere`, `dblm.delPrefixKeys`, `dblm.clear`, and `dblm.reset`: maintain or remove key-tag postings consistently with primary records and existing secondary indexes.
- Overwriting the value at an unchanged primary key does not need to rebuild its key tags because the tags derive only from primary-key bytes.
- A key beginning with `#` produces no postings.
- Any parser, encoding, LMDB limit, or posting-write failure aborts the complete write transaction. Partial tag coverage is forbidden.
- Backfill uses bounded transactions and persistent progress. It must coordinate with concurrent writes/deletes so that no changes are lost and the READY transition is atomic with respect to the completed coverage guarantee.

## DBLM key-filter and JSON_QUERY API

`dblm.find()`, filtered `dblm.count()`, and `dblm.delWhere()` use two independent filter strings:

```flat
 dblm.find(db, keyQuery, jsonQuery, limit, offset)
 dblm.count(db, keyQuery, jsonQuery)
 dblm.delWhere(db, keyQuery, jsonQuery)
```

The key-filter expression is interpreted by its leading syntax. This keeps the old primary-key selector functionality while allowing Key Tags queries in the same argument. The former separate `keysSelector` argument is removed; the old selector semantics are expressed inside `keyQuery`. This is an intentional API simplification, not a compatibility migration: the language is not yet in use by external consumers, so no legacy-arity shim is required.

| `keyQuery` form | Meaning |
| --- | --- |
| `*` or `=*` | No key filtering; these forms are exactly equivalent and include all valid primary keys. |
| `=name` | Exact primary-key match for the literal key `name`. |
| `=name/*` | Primary-key prefix match for keys beginning with the literal prefix `name/`. |
| `=[a..z]` | Inclusive bytewise primary-key range from `a` through `z`. |
| Any other valid expression | Evaluate as a Key Tags expression. |

The `=` prefix is reserved for primary-key selectors. If an expression starts with `=` but does not match a valid selector form, return a selector syntax error; never retry it as a Key Tags expression. Key Tags expressions must not use a leading `=` as their top-level syntax. Selector escaping and bytewise ordering retain the existing selector rules. The range endpoints are inclusive.

Examples:

```flat
// No key filter and no JSON filter (`*` and `=*` are equivalent).
dblm.find(db, '*', '*', 100, 0)
dblm.find(db, '=*', '*', 100, 0)

// Exact primary key.
dblm.find(db, '=user:101', '*', 100, 0)

// All primary keys with the literal prefix "user/".
dblm.find(db, '=user/*', '*', 100, 0)

// Inclusive bytewise range of primary keys.
dblm.find(db, '=[a..z]', '*', 100, 0)

// Key Tags only.
dblm.find(db, 'platform = "mobile"', '*', 100, 0)

// JSON value only, with no key restriction.
dblm.find(db, '*', '$.status = "paid"', 100, 0)

// Key Tags AND JSON value predicates.
dblm.find(db,
    'platform = "mobile" AND NOT client exists',
    '$.total >= 200 AND $.status = "paid"',
    100, 0)
```

For `keyQuery`, both `*` and `=*` are explicit no-filter expressions and are exactly equivalent. `=*` is a reserved alias for the no-selector case; it is not interpreted as an exact-key selector for the literal `*`. Since `*` is forbidden in stored primary keys, a literal primary key containing that byte cannot be selected or inserted. The wildcard in `=name/*` is selector syntax only. For `jsonQuery`, `*` is the explicit no-filter expression. Both `keyQuery` and `jsonQuery` are always supplied; neither is omitted or represented by null. `jsonQuery` remains a string and retains the existing JSON_QUERY grammar. Do not convert it to a structured object.

The outer combination is always `keyQuery AND jsonQuery`. There is no implicit OR between Key Tags and JSON predicates. Each expression language may independently support its own internal AND/OR/NOT operators and parentheses according to its grammar. A `*` on either side is the identity/no-filter expression for that side.

- Key Tags predicates are evaluated from primary-key segments and their typed postings, not from record values.
- Ordinary JSON paths such as `$.total` are evaluated from the record value.
- Key-only queries (`jsonQuery == '*'`) must not parse JSON values. This permits key filtering even when stored values are plain text or binary.
- Hybrid queries use Key Tag indexes to reduce candidates first, then parse/evaluate JSON only for remaining candidates.
- The full expression evaluator remains authoritative after index candidate generation.
- AND may intersect complete candidate sets. OR may union only when each branch has a complete candidate set. NOT and Boolean absence require complement semantics against the correct primary-key universe; unsupported/unsafe plans fall back to a primary scan.
- Primary-key selector expressions (`=...`) use the existing exact/prefix/range selector execution paths and do not require Key Tags to be enabled. Selector syntax does not relax the stored-key rule: no stored primary key may contain `*`. They must work for ordinary databases with `keyTagMode: 0` and for keys beginning with `#` in databases with Key Tags enabled.
- When `keyTagMode` is disabled, a Key Tags expression is still evaluated correctly by parsing primary-key segments during a primary scan; no secondary-index plan is available. When enabled but the index is BUILDING, the same correctness-preserving scan is used. A key whose first byte is `#` contributes no Key Tags and therefore cannot satisfy a Key Tags predicate.
- `dblm.count(db)` remains the existing unfiltered raw record-count overload unless deliberately changed in a separately approved API decision.
- `find()` continues to return records and values; a separate `findKeys()` API is not part of Stage935 and remains deferred.

## Separation from native `json.*`

Key Tags are not part of the JSON_QUERY grammar and must not be added as a `$key` namespace. The native JSON APIs `json.check()`, `json.find()`, and `json.count()` remain JSON-only and must not acquire DBLM primary-key awareness. Remove the former Stage935 requirement for a special `$key` rejection panic (`json.query.key.not_supported`): the `$key` namespace is not introduced. Native JSON regression tests should verify that existing JSON-only parsing and behavior remain unchanged; DBLM key filtering is tested through the separate `keyQuery` argument only.

## Million-key scalability and benchmarks

The design target is databases containing millions of primary keys. Do not assume scalability based only on B-tree complexity; validate it with measured workloads.

Add repeatable DBLM benchmarks for at least:

- bulk insertion with key tags enabled;
- exact Boolean, Integer, and String lookups;
- Integer range lookup (for example `stock >= 202`) with both sparse and dense result sets;
- multi-predicate AND/intersection and OR/union;
- hybrid Key Tags plus JSON property predicates;
- update/delete maintenance overhead;
- initial backfill throughput, peak memory, and writer-blocking time;
- reopen/resume after interrupted backfill.

Use million-scale data (including at least a 1M-key case and a larger configurable case where practical). Record elapsed time, rows/candidates visited, result correctness, and memory/temporary candidate budgets. No implementation may load all primary keys or all index entries into RAM. Query cost should be driven primarily by B-tree seek plus matching candidates, not a full primary scan, when a complete selective index plan exists.

## Explicitly out of scope

- A separate `dblm.findKeys()` API.
- Arbitrary wildcard/pattern indexing over primary keys (`*`, `**`).
- String prefix/range lookup through the hash index.
- Cross-process LMDB map resize/adoption.
- FLEditor IndexedDB persistence of LMDB environments.
- Changing LMDB's vendored version or global `MDB_MAXKEYSIZE` configuration solely for this feature.
