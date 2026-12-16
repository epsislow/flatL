# Stage1024 — DBLM JSON_QUERY Direct Evaluation over FLJ1

## Goal

Use the generic Stage1023 FLJ1 zero-copy accessor API to evaluate DBLM
JSON_QUERY expressions directly against `jsonFormat: 1` primary records.
Preserve the public query grammar, result shape, pagination, transaction
snapshot behavior, and format-0 compatibility.

## Changes

- Add `flat_dblm_json_format()` to the DBLM runtime API. It reads the persisted
  format for a DB handle or explicit transaction handle under the DBLM registry
  lock.
- Add `flat_json_query_match_binary()` to the shared JSON_QUERY implementation.
  It validates the FLJ1 record and evaluates the existing parsed JSON_QUERY AST
  against non-owning binary views. The evaluator covers object/array paths,
  wildcard ANY semantics, equality/relational/range predicates, logical
  operators, null/boolean checks, membership/list predicates, string
  predicates, type checks, and length checks.
- Route DBLM `find()`, filtered `count()`, and `explainAnalyze()` through the
  binary matcher when the selected environment format is 1. Format 0 continues
  through `flat_json_query_match()`.
- Decode a format-1 value to `FlatValue` only for a `find()` result row after
  matching and pagination have selected that row. Keep the existing `{key,
  value}` public result shape.
- Make `delWhere()` format-aware in both indexed candidate rechecks and the
  primary-cursor streaming path, including the bounded-plan fallback.
- Preserve the existing `jsonQuery: *` identity-filter behavior; no value
  parsing is required for count-only identity scans.
- Add case #222 for format-1 JSON_QUERY and format-0 compatibility, including
  nested/wildcard paths, logical/scalar predicates, pagination, `find()`
  results, `explainAnalyze()`, and `delWhere()`.
- Add case #223 for direct matcher tests and corrupted FLJ1 rejection.
- Update DBLM and FLJ1 documentation.

## Deliberate stage boundary

Stage1024 changes query evaluation only. JSON secondary-index extraction,
index build/rebuild/check, and their persisted representation are not switched
to FLJ1 accessors here. `dblm.get()` retains its public JSON-text return
contract. `jsonFormat: 0` behavior is unchanged. The numeric Key Tags index is
independent and is not modified.

## Validation performed

- `-fsyntax-only` compilation passed for `flat_json_binary.c`,
  `mod_json_query.c`, `mod_dblm.c`, and `flat_dblm_runtime.c`.
- Rebuilt `flc` and `flvm` with `jwt=0` for this environment's missing
  unrelated TF-PSA-Crypto build artifact.
- DBLM cases #222 and #223 passed.
- Compatibility selection `dblm[19,25,134,168,222-223]` passed, 6/6.
- Full DBLM suite passed, 214/214, with `TMPDIR` directed to a writable
  directory and `MAKEFLAGS=jwt=0`.
- The `jwt=0` setting is only a local test-build workaround; it does not
  change FlatL source defaults or the JWT feature configuration.
