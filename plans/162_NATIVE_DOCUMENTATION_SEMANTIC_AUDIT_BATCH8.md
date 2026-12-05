# Native Documentation Semantic Audit — Batch 8

## Scope

Audit `json`, `csv`, `mem`, `io`, and native-module declaration guidance against
native handlers, shared runtime implementations, registry metadata, public
limits, and focused regression tests. This is a documentation/examples batch;
no runtime implementation or public native API changes are intended.

## Findings and changes

- `mem.infoResId(id, kind)` supports the `http` family in addition to `csv`,
  `file`, `vcx`, and `clock`. Documented the `request` result, `unknown` after
  close, ID ranges, and the behavior when HTTP is not linked.
- Added a regression case proving that an HTTP request is reported as
  `request` while live and `unknown` after `http.close()`.
- `csv.nextCells(rid, len)` advances the current row's column cursor without
  advancing the row. Documented its positive-length and in-row range contract.
- Documented CSV reader boundaries: 65,535 bytes per record, up to 1024 fields
  for ordinary row reads, and 128 columns for OBJECT-shaped APIs.
- Documented JSON's 128-level nesting limit and 65,535-byte native text-buffer
  boundary for parse/stringify calls.
- Clarified `io.inln` behavior: line endings and trailing whitespace are
  removed, leading whitespace is preserved; numeric/boolean and collection
  parsers apply their own whitespace rules. Documented the 4095-byte maximum
  per line-read operation and that overlong lines are not accumulated.
- Added an I/O context regression case for preserved leading whitespace and
  trimmed trailing whitespace.
- Clarified that `use native` is a compile-time module declaration rather than
  a runtime `native.*` namespace.
- Added runnable examples for JSON Query, CSV object round-trip, resource-ID
  inspection, and stdout capture. Added the examples to the FLEditor manifest
  and examples README.

## Validation

- `bin/run_tests mem -v -e`: 3/3 PASS
- `bin/run_tests json -v -e`: 50/50 PASS
- `bin/run_tests csv -v -e`: 36/36 PASS
- `bin/run_tests io -v -e`: 53/53 PASS
- `bin/run_tests io_ctx -v -e`: 14/14 PASS
- `bin/run_tests native -v -e`: 22/22 PASS
- Total focused tests: 178/178 PASS
- All four new examples compiled and executed successfully.
- `make -j2`: PASS
- `make docs`: PASS (85 sections)
- FLEditor manifest JSON validation: PASS

## Files

- `doc_src/natives/{json,csv,mem,io,README}.md`
- `doc_src/IO.md`
- `doc_src/IO_COLLECTIONS.md`
- `examples/{json_query_report,csv_object_roundtrip,mem_resource_audit,io_capture_report}.fl`
- `docs/fleditor_site/examples/{json_query_report,csv_object_roundtrip,mem_resource_audit,io_capture_report}.fl`
- `docs/fleditor_site/examples/{README.md,manifest.json}`
- `test/cases/mem/003_info_res_id_http/{case.toml,program.fl}`
- `test/cases/io_ctx/014_ctxin_trims_whitespace/{case.toml,program.fl}`
- `plans/04_IMPLEMENTATION_STATUS.md`

## Non-goals

- No changes to the runtime, parser, native registry, public API, or resource
  ownership behavior.
- No full test suite, sanitizer suite, or WASM build was run in this batch.
