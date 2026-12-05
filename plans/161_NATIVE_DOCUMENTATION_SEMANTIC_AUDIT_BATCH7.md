# Plan 161 — Native documentation semantic audit, Batch 7

## Scope

Audit `vcx`, `executor`, and `channel` against native handlers, VCX/executor/channel runtime code, registry metadata, and focused regression tests. This batch is documentation and example work only; no runtime behavior or public native API is changed.

## Findings and updates

### VCX

- Added the missing `dSchemaAllow` and `dSchemaList` entries to the complete function-reference table.
- Documented exact NUMBER values for `dSchemaAllow`, default per-context policy, whitelist replacement semantics, fail-closed empty lists, atomic invalid updates, 32-entry limit, 63-byte schema-name limit, and all panic reasons.
- Clarified that whitelist parsing validates token syntax; schema declaration lookup occurs later during dynamic binding.
- Documented the 64-entry limit on `varsCopyByNames` source/destination name lists and the 16-parameter metadata bound used by `bindCallParams`.
- Clarified `varsCopyLike` wildcard semantics: byte-oriented `*` and `?`, case-sensitive whole-name matching, no character classes or escaping.
- Added runnable VCX context-isolation and dynamic-schema-policy examples.

### Executor

- Expanded begin/end failure documentation to include the missing executor bridge, allocation/bind failures, frame exhaustion, return-copy failures, and VCX teardown failures.
- Clarified the difference between unique and global end paths and the absence of a unique child context / return-copy phase in global scope.
- Clarified that PANIC unwind is cleanup, not successful return propagation.
- Added a nested native-executor example and included its helper block in the FLEditor example project.

### Channel

- Clarified that Channel transactions are non-reentrant and that repeated `revert` restores the original snapshot from the initial `lock`.
- Documented that a task cannot suspend on Channel contention while it owns any Channel transaction; dependency cycles and other no-suspend conditions reject the wait.
- Clarified native failure mapping versus the lower-level C API's `-2` busy result.
- Corrected handle-lifetime explanation: direct numeric spawn arguments are pinned before child start; a task using a handle through `set`, `var`, or `lock` is registered on first access; nested IDs are not pre-pinned but become protected when used.
- Linked the existing transaction rollback example as the practical transaction lifecycle.

## Examples

- `examples/vcx_context.fl` and `docs/fleditor_site/examples/vcx_context.fl`
- `examples/vcx_schema_policy.fl` and `docs/fleditor_site/examples/vcx_schema_policy.fl`
- `examples/native_executor_nested.fl` and `docs/fleditor_site/examples/native_executor_nested.fl`
- `examples/blocks/native-exec.fl` and `docs/fleditor_site/examples/blocks/native-exec.fl`
- Updated `docs/fleditor_site/examples/README.md` and `manifest.json`.

## Validation

- `bin/run_tests vcx -v -e`: 30/30 PASS.
- `bin/run_tests 'types[026-027]' 'types[056-057]' -v -e`: 4/4 PASS.
- `bin/run_tests 'func[101-105]' -v -e`: 5/5 PASS.
- Channel lifecycle/concurrency regressions: `flvm[026-029]`, `flvm[039]`, `flvm[048]`, and `flvm[043-044]`: 8/8 PASS.
- New examples compile and execute: VCX context isolation, dynamic schema whitelist, and nested native executor.
- `make -j2` and `make docs` PASS.
- FLEditor manifest JSON parses successfully; ZIP integrity checked.
