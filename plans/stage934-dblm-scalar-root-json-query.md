# Stage934 — DBLM scalar-root JSON_QUERY and typed root indexes

## Goal

Extend DBLM's existing JSON_QUERY path so `dblm.find()`, filtered `dblm.count()`, and `dblm.delWhere()` can evaluate scalar root values without changing the bytes stored in LMDB. Add optional equality indexing for supported scalar root values by defining a secondary index at the special JSON path `$`.

This stage does not add `dblm.findKeys()`, wildcard-key indexing, or any design for arbitrary key-pattern acceleration. Those remain deferred pending the user's scalability analysis.

## Value interpretation

1. Parse valid JSON first and preserve its JSON type: OBJECT, ARRAY, STRING, NUMBER, BOOL, or NULL.
2. If the bytes are not valid JSON, accept them as a STRING only when they are valid UTF-8 and contain no embedded NUL. Construct a safely escaped JSON string for evaluation; never modify the original LMDB value.
3. Invalid UTF-8, embedded-NUL values, and other binary values are not JSON_QUERY candidates.
4. A syntactically valid JSON number such as `123` remains NUMBER. It is not converted to STRING. Numeric ordering operators compare NUMBER values numerically and do not coerce strings.
5. The root path `$` addresses the complete root value. Examples include `$ = 123`, `$ > 100`, `$ = "Keyboard"`, `$ is null`, and `$ type number`.

## Root-value index

- `dblm.indexDefine(db, name, '$')` defines an ordinary opt-in secondary index over the root value.
- The index reuses the existing typed secondary-index encoding and planner; it is not a new primary-key index or a separate index subsystem.
- STRING, NUMBER, and BOOL scalar roots produce typed postings. NULL remains queryable but is not indexed.
- Root OBJECT and ARRAY values do not produce postings. In particular, a root ARRAY is not expanded into postings for its elements because `$` refers to the complete root value.
- Valid UTF-8 non-JSON text is normalized to STRING for root-query/index extraction only.
- Existing dot-separated object-property indexes and list multi-value semantics remain unchanged.
- Equality predicates on `$` may use a READY `$` index. Numeric range comparisons remain evaluator/scan operations in this stage.
- Full JSON_QUERY evaluation remains authoritative for every indexed candidate.

## Implementation

- Added a shared JSON_QUERY value parser that first attempts valid JSON parsing, then safely quotes valid UTF-8 plain text; it rejects embedded NUL and invalid UTF-8.
- DBLM's per-record evaluator now accepts any valid JSON root type.
- `dblm.find()` now returns scalar `value` fields as their corresponding FlatL values.
- Root-path equality hints are represented by `$` and can use the existing linear index planner, including existing planner paths for find/count/delete.
- The index extractor handles `$` separately from dot-property paths, avoiding array-root expansion.
- General `json.check`, `json.find`, and `json.count` root acceptance was not changed; this stage is scoped to DBLM's JSON_QUERY path.

## Regression coverage

DBLM test #134 covers:
- integer, fractional and negative NUMBER roots;
- numeric ordering comparisons and NUMBER type checks;
- BOOL, STRING and NULL root queries;
- valid JSON STRING and unquoted plain UTF-8 text normalization;
- binary values containing NUL remaining non-queryable;
- root ARRAY values not matching scalar root predicates;
- scalar values returned by `dblm.find()`;
- `$` root index build, planner selection, and set/delete maintenance;
- existing dot-property index behavior alongside root indexes.

Existing DBLM planner, wildcard, paging, index integrity, bulk-delete, and transaction-lifetime tests are rerun to protect existing semantics.

## Explicitly out of scope

- `dblm.findKeys()` and wildcard matching over primary keys;
- arbitrary `*` / `**` key-pattern acceleration or new key indexes;
- JSON NULL secondary-index postings;
- numeric range-index planning;
- changes to the separate `json.*` native APIs;
- LMDB cross-process resize or FLEditor persistence.
