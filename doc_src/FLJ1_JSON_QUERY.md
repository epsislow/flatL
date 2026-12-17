# DBLM JSON_QUERY over FLJ1

Stage1024 connects the generic `flat_json_binary` accessor API to DBLM query
execution for environments opened with `jsonFormat: 1`.

## Storage formats

`dblm.open(path, {jsonFormat: 0})` is the default and preserves the historical
JSON-text primary-value representation. Its query path continues to parse
JSON text and retains the existing valid-UTF-8 text fallback.

`dblm.open(path, {jsonFormat: 1})` stores strict JSON input in the FLJ1 binary
representation. Non-JSON text, empty input, embedded NUL bytes, and malformed
JSON are rejected by `dblm.set()` for this format. The selected format is
persisted in the LMDB environment and cannot be changed by reopening the same
environment with another format.

`jsonFormat: 2` is currently a reserved format identifier. `dblm.open()` accepts
and persists it so the environment has a stable format selection, but no
format-2 value codec or object-definition storage API is implemented. In
particular, `dblm.set()` rejects writes with
`dblm.set.json_format_unsupported`. The intended future direction is
schema-based object storage that reuses compiled FlatL `<schemas>` definitions
through a separate API (`dblm.addObjDef`, `dblm.setObj`, `dblm.getObj`, and
`dblm.delObj`); these APIs are design intent only and are not currently
available. `dblm.addObjDef(db, definitionName, "<schema-name>")` is intended
to resolve an already compiled schema by its `<schema-name>` reference and
persist the definition metadata in DBLM, rather than parse a schema body. The
intended key convention is that the first key segment identifies the registered
DBLM object definition; this is design intent and is not enforced yet.

## Direct query evaluation

For format 1, DBLM's shared JSON_QUERY evaluator opens and validates an FLJ1
record when a residual predicate must be checked, then evaluates the query AST
against non-owning `FlatJsonBinaryValue` views. It does not construct a complete
`FlatValue` object/list tree for candidate verification.

The binary evaluator preserves the existing JSON_QUERY grammar and matching
semantics, including:

- Object property and array-index paths.
- Array wildcard paths and ANY matching.
- Equality/inequality and numeric relational comparisons.
- Inclusive numeric `between`.
- `AND`, `OR`, and `NOT`.
- `is null`, `is not null`, `is true`, and `is false`.
- `in`, `has`, and `has all`.
- String `contains`, `starts with`, and `ends with`.
- `type` and `len` predicates.

`dblm.find()`, filtered `dblm.count()`, `dblm.delWhere()`, and
`dblm.explainAnalyze()` use the format-aware matcher. Key Tags and JSON
predicates remain combined with AND. The planner retains its existing candidate
bounds and correctness-preserving fallbacks. When a complete plan consists
only of exact equality postings and represents the entire JSON_QUERY tree,
those postings are already an exact proof of the JSON predicate: format-1
execution skips the redundant FLJ1 recheck. Partial AND plans and any plan
containing residual predicates still run the full binary evaluator. For
counting and deletion, an exact plan also avoids fetching the primary value;
`find()` still fetches and decodes returned values to preserve its public
result shape.

`dblm.find()` keeps its established public result shape: a list of objects
containing `key` and `value`. A matching record is decoded from FLJ1 into the
existing `FlatValue` representation only after it has passed the predicate and
pagination checks and is about to be returned. `dblm.count()` does not decode
matching values into result objects.

A malformed or corrupted FLJ1 record is not a JSON_QUERY match. The
`jsonQuery: *` identity filter continues to avoid parsing values for counting;
`find()` still decodes a returned value to preserve the public result shape.

## Scope boundary

Stage1025 connects secondary-index extraction, index build/rebuild, and index
consistency checks to the zero-copy FLJ1 accessors; see
`FLJ1_JSON_SECONDARY_INDEXES.md`. Stage1026 adds exact-posting recognition to
the query planner so fully covered equality predicates do not reopen the same
FLJ1 value for a redundant recheck. Neither stage changes the public
`dblm.get()` JSON-text return contract.

## Tests

- DBLM case #222 exercises format-1 JSON_QUERY, nested paths, wildcard arrays,
  scalar roots, logical and scalar predicates, `find()` result shape,
  pagination, `explainAnalyze()`, `delWhere()`, and format-0 compatibility.
- DBLM case #223 directly tests the binary matcher and verifies that corrupted
  offsets and invalid FLJ1 magic are rejected without matching.
- DBLM case #225 verifies exact single-index and OR-union plans, residual
  predicate rechecks, and indexed deletion without primary-value fetches.
