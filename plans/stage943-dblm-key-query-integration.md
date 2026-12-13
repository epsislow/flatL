# Stage943 — DBLM Key Tags query integration (scan-only)

## Goal

Connect the standalone Stage940 Key Tags AST, Stage941 primary-key segment parser, and Stage942 matcher to DBLM's filtered `dblm.find()` and `dblm.count()` operations. This is a correctness-first integration stage: Key Tags are evaluated during a primary scan and no LMDB Key Tags index, backfill, or planner is introduced.

## Public query shape

- `dblm.find(dbOrTransaction, keyQuery, jsonQuery, limit, offset)`
- `dblm.count(dbOrTransaction, keyQuery, jsonQuery)`

Both filter strings are mandatory. Their outer combination is always `keyQuery AND jsonQuery`.

## keyQuery dispatch

| Form | Dispatch |
|---|---|
| `*` / `=*` | No key filter |
| `=name` | Exact primary-key selector |
| `=name/*` | Prefix selector for `name/` |
| `=[a..z]` | Inclusive bytewise range selector |
| Otherwise | Parse and evaluate a Key Tags expression |

A leading `=` is reserved for selectors; invalid selector syntax must fail rather than fall through to the Key Tags parser. For migration safety, the previous `prefix*` and `[a..z]` selector forms remain accepted as aliases, while new documentation uses the explicit forms above.

## Execution semantics

- Key Tags expressions are evaluated against primary-key bytes using the Stage941 segment parser and Stage942 matcher.
- A leading-`#` key opts out and therefore has an empty Key Tags set; it remains part of ordinary no-filter scans and selector matches.
- `jsonQuery == "*"` is an identity filter and must not invoke JSON_QUERY matching while filtering records. This allows key-only scans over non-JSON and binary values.
- Otherwise evaluate the full JSON_QUERY expression only after the key predicate succeeds. The combined result is always AND.
- `dblm.find()` preserves primary-key ordering and applies offset/limit after both predicates. `dblm.count()` counts each matching record once.
- Existing JSON-only query planning remains available. Key Tags and hybrid queries use a primary scan in this stage.
- Invalid stored tag segments encountered during a Key Tags scan fail the query with the segment parser's diagnostic; they are not silently ignored.

## Scope exclusions

No `keyTagMode` persistence, LMDB tag DBI, posting maintenance, backfill, Key Tags index planner, `delWhere()` integration, native JSON API changes, or FLEditor examples. No changes to the existing raw `dblm.count(db)` overload.

## Tests

- DBLM case 139 covers `*`/`=*`, exact/prefix/range selectors, Key Tags predicates and Boolean composition, hybrid Key Tags + JSON_QUERY AND behavior, primary-key ordering, find/count, and leading-`#` opt-out.
- Existing selector tests remain in the regression suite. The old selector-escape fixture is updated to use escaped square brackets because Stage939 globally reserves `*` in stored primary keys.
- Standalone Stage940–942 parser/segment/matcher cases remain unchanged.
