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

## Direct query evaluation

For format 1, DBLM's shared JSON_QUERY evaluator opens and validates each FLJ1
record and evaluates its query AST against non-owning `FlatJsonBinaryValue`
views. It does not construct a complete `FlatValue` object/list tree for
candidate verification.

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
predicates remain combined with AND and are rechecked against the primary
record. The existing query planner and its candidate bounds are unchanged.

`dblm.find()` keeps its established public result shape: a list of objects
containing `key` and `value`. A matching record is decoded from FLJ1 into the
existing `FlatValue` representation only after it has passed the predicate and
pagination checks and is about to be returned. `dblm.count()` does not decode
matching values into result objects.

A malformed or corrupted FLJ1 record is not a JSON_QUERY match. The
`jsonQuery: *` identity filter continues to avoid parsing values for counting;
`find()` still decodes a returned value to preserve the public result shape.

## Scope boundary

Stage1024 did not change JSON secondary-index extraction, index build/rebuild,
or index consistency checks. Stage1025 subsequently connects those paths to
the zero-copy FLJ1 accessors; see `FLJ1_JSON_SECONDARY_INDEXES.md`. Neither
stage changes the public `dblm.get()` JSON-text return contract.

## Tests

- DBLM case #222 exercises format-1 JSON_QUERY, nested paths, wildcard arrays,
  scalar roots, logical and scalar predicates, `find()` result shape,
  pagination, `explainAnalyze()`, `delWhere()`, and format-0 compatibility.
- DBLM case #223 directly tests the binary matcher and verifies that corrupted
  offsets and invalid FLJ1 magic are rejected without matching.
