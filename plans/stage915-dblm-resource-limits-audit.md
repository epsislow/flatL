# Stage915 — DBLM resource-limits audit

## Scope and method

This is a source audit of the Stage914 tree. It inventories limits that are enforced by DBLM, the JSON_QUERY implementation used by DBLM, the FlatL value/JSON layer, and the bundled LMDB integration. It does not change public APIs, defaults, or runtime behavior.

The terms below distinguish:

- **Hard guard** — rejects an operation or prevents an allocation/collection from exceeding a fixed bound.
- **Fallback budget** — causes an optimized plan to be abandoned in favor of a safer, usually slower path.
- **Output cap** — limits returned rows/values, not database capacity.
- **Platform/storage limit** — enforced by LMDB, the filesystem, the process address space, or FlatL's underlying value representation.

## Executive findings

1. **New-database map size is critically undersized by default.** `flat_dblm_open()` calls `mdb_env_create()`, sets max readers and max DBIs, and opens the environment without calling `mdb_env_set_mapsize()`. The bundled LMDB defines `DEFAULT_MAPSIZE` as 1,048,576 bytes (1 MiB) for a new environment and explicitly comments that applications should set it. Existing environments load their persisted map size from LMDB metadata. DBLM has no map-size configuration or resize API. Once the map fills, writes/rebuilds fail with LMDB `MDB_MAP_FULL`; DBLM does not auto-grow and retry. This is a storage-capacity issue, separate from query-planner memory.
2. **JSON_QUERY wildcard expansion can silently truncate at 1,024 values.** `jq_path_values()` and `jq_collect_at()` stop adding values at `JQ_MAX_VALUES`, without returning an overflow/truncation status. This can make `json.check`, `json.find`, `json.count`, and DBLM filtered queries return incomplete/false-negative results for documents whose wildcard expansion exceeds the cap. This is a correctness issue, not merely a performance budget.
3. **The 64 MiB planner budget is not universal.** The Stage905 linear-plan executor applies a 64 MiB live candidate-set budget plus a 262,144 candidate cap. The older multi-index intersection and OR-union paths share the candidate-count cap but do not set a byte budget on their candidate sets. With long primary keys, their temporary key arenas can therefore consume substantially more than 64 MiB before hitting the count cap.
4. **Online rebuild has no separate journal-byte budget.** Each changed primary key during rebuild can add/update an entry in the delta DB containing the replacement value. The journal is naturally bounded by the LMDB map, but there is no independent byte/record budget. The source/shadow/delta DBs also consume temporary map capacity while a rebuild is active.
5. **Transaction and snapshot lifetime are unbounded by DBLM.** Explicit transactions have fixed handle slots and owner checks, but no timeout, maximum age, or maximum read-snapshot lifetime. Long-lived readers can retain old LMDB pages; long write operations such as `clear`, `delPrefixKeys`, and `delWhere` execute in a single write transaction.
6. **Most other bounds are explicit and fail safely.** These include handle/transaction/cursor counts, index count/name/path lengths, JSON parser limits, `find`/index-lookup page sizes, and the 64 MiB `delWhere` collector with a streaming fallback.

## Categorized inventory

### A. Database capacity, LMDB map, keys, and values

| Location / enforcement | Current bound | Affected operation | Behavior when reached | Classification / disposition |
|---|---:|---|---|---|
| `src/lib/flat_dblm_runtime.c:flat_dblm_open()`; `mdb_env_create()` then `mdb_env_open()` | No DBLM map-size setting. Bundled `external/lmdb/liblmdb/mdb.c:DEFAULT_MAPSIZE` = 1,048,576 bytes for a new environment. Existing DBs load the persisted `mm_mapsize`. | All writes, index builds/rebuilds, deletes, and database growth. | LMDB returns `MDB_MAP_FULL`; DBLM propagates the operation failure. There is no automatic map growth/retry. | **Critical storage-capacity gap.** Add a separately reviewed per-database map-size configuration/resize design. Preserve existing database metadata and account for platform address-space constraints. Do not conflate this with planner budgets. |
| `flat_dblm_runtime.c:dblm_validate_key()` | `mdb_env_get_maxkeysize(env)` at runtime; empty keys are rejected. The maximum is LMDB/page-size/build dependent, not a DBLM constant. | Primary keys and selector bounds. | `dblm.key.too_long` or `dblm.key.invalid`. | Correctness/storage guard. Retain; document the runtime-dependent maximum and expose it in diagnostics if useful. |
| `flat_dblm_runtime.c:flat_dblm_set()` / LMDB `mdb_put()` | No DBLM-specific value-length ceiling. Value capacity is constrained by LMDB's page/overflow/map rules and platform size types. | Stored values, JSON documents, rebuild source/delta copies. | LMDB errors such as `MDB_MAP_FULL` or `MDB_BAD_VALSIZE`; no DBLM-side streaming of a single value. | Platform/storage limit. Document separately; consider an optional application-level maximum only as an explicit policy, not as a substitute for map sizing. |
| `flat_dblm_runtime.c:dblm_ensure_directory()` and `flat_dblm_open()` | Path buffer `FLAT_DBLM_PATH_MAX` = 1,024 bytes including terminator; canonical path must fit. | Opening a database path. | `dblm.open.path` on an overlong/unresolvable path. | Safety/representation guard. Retain and document. |
| `external/lmdb/liblmdb/mdb.c` and `lmdb.h` | `mdb_size_t` is `size_t` in this build configuration; effective map ceiling is platform/process-address-space and filesystem dependent. No DBLM cap is applied. | Maximum addressable database map. | Platform mapping/file-size failure or LMDB errors. | Platform limit. Document per target; do not state a universal maximum database size. |

**Important distinction:** the 64 MiB query planner budget below does not impose a 64 MiB database-size limit. The current new-database map-size default is instead the 1 MiB LMDB default because DBLM does not override it.

### B. DBLM handles, concurrency, and transaction lifetime

| Location / enforcement | Current bound | Affected operation | Behavior when reached | Classification / disposition |
|---|---:|---|---|---|
| `include/flat_dblm_runtime.h` | 32 database handles per `FlatDblmRuntime` (`FLAT_DBLM_MAX_HANDLES`). | `dblm.open()`. | `dblm.open.capacity`. | Fixed runtime resource guard. Retain or make configurable only if real multi-database workloads require it. |
| `flat_dblm_runtime.c` global registry | 64 process-wide environment slots (`FLAT_DBLM_GLOBAL_ENVS`). Identical canonical paths share one environment entry. | Opening distinct DB paths across VMs/runtimes. | `dblm.open.global_capacity`. | Fixed process resource guard. Retain; document process-wide scope. |
| `include/flat_dblm_runtime.h` | 32 explicit transaction handles per runtime (`FLAT_DBLM_MAX_TRANSACTIONS`). | `dblm.begin()`. | `dblm.tx.capacity`. | Fixed runtime resource guard. Retain or make configurable if measured concurrency requires it. |
| `include/flat_dblm_runtime.h` | 64 cursor handles per runtime (`FLAT_DBLM_MAX_CURSORS`). | Explicit cursor creation. | Cursor capacity error. Internal scan cursors do not consume public cursor slots. | Fixed runtime resource guard. Retain/document distinction between public and internal cursors. |
| `flat_dblm_runtime.c:flat_dblm_open()` | `mdb_env_set_maxreaders(env, 256)`. | Concurrent LMDB read transactions/readers for one environment. | LMDB reader-table exhaustion (`MDB_READERS_FULL`) is returned by transaction begin. | LMDB concurrency limit. Retain initially; expose/report the configured reader capacity and document that it is fixed when the environment is opened. |
| `flat_dblm_runtime.c:flat_dblm_begin()` / transaction ownership helpers | Explicit transactions are task- and thread-affine; one writer at a time is also enforced by LMDB. No age/timeout limit is present. | Long-running reads/writes, application-held snapshots. | No automatic expiration. A long-lived read snapshot can retain old pages; long writes hold the single writer and can eventually fail from map pressure. | Correctness/consistency behavior, but missing lifecycle observability. Keep snapshot semantics; consider diagnostics for transaction age and explicit guidance to close promptly. |
| `flat_dblm_runtime.c:flat_dblm_scan()` / `flat_dblm_scan_delete()` | Cursor lifetime is scoped to the call; delete scan requires an explicit write transaction. No record-count or duration cap. | Full scans, `clear`, prefix delete, streaming `delWhere`. | Runs until exhaustion, callback stop, or LMDB/runtime error. Delete scan is one write transaction. | No artificial cap; transaction duration/size is workload-dependent. Retain streaming; document atomic transaction scope and consider a separate resumable/batched API if needed. |

### C. Index definitions and online rebuild

| Location / enforcement | Current bound | Affected operation | Behavior when reached | Classification / disposition |
|---|---:|---|---|---|
| `include/flat_dblm_runtime.h` / `flat_dblm_runtime.c:dblm_index_name_valid()` | 32 logical index definitions per DB (`FLAT_DBLM_MAX_INDEXES`); name length 1–48 bytes; ASCII alphanumeric, `_`, `-`. | `indexDefine`, catalog loading, index operations. | Invalid name or index-capacity error; opening a catalog with too many entries fails validation. | Schema safety guard. Retain/document. |
| `flat_dblm_runtime.c:dblm_index_path_valid()` | Total path length 1–256 bytes; each dotted segment max 127 bytes; only ASCII alphanumeric, `_`, `-` within segments. | `indexDefine` and catalog decode. | `dblm.index.path`/argument validation failure or catalog validation failure. | Schema safety guard. Retain/document. |
| `flat_dblm_runtime.c:flat_dblm_open()` | `mdb_env_set_maxdbs(env, 256)`; DBLM uses main DBI, catalog, rebuild metadata, logical index DBIs, and temporary rebuild DBIs. | Opening indexes and creating rebuild generations. | LMDB `MDB_DBS_FULL` or DBLM catalog/open failure. | LMDB DBI capacity. The 32 logical-index cap is not the same as the 256 named-DBI limit. Audit repeated rebuild/orphan-generation behavior under a long-lived process before changing either. |
| `flat_dblm_runtime.c:dblm_index_extract()` / `dblm_index_keys_add()` | A list-valued indexed field can yield at most 1,024 scalar list elements because FlatL JSON arrays are capped at `FLAT_LIST_MAX_ELEMS`; duplicate encoded keys are deduplicated. No additional index-postings-per-record constant. | Index build, update, rebuild, index consistency check. | JSON parse/collection failure or allocation/LMDB error. | Inherited data-shape guard. Retain for now; measure extraction cost for large 1,024-element arrays. |
| `flat_dblm_runtime.c:flat_dblm_index_rebuild_step()` | `batch_size` must be 1–1,000,000 records. `flat_dblm_index_build()` uses 4,096-record steps internally. | Online index rebuild scan/replay/unique validation. | Invalid batch rejected; LMDB/allocation errors abort the current step transaction. | Work-per-step guard is record-count based, not byte based. Retain the upper bound for now; consider a byte/work budget because one million large records can still be excessive. |
| `flat_dblm_runtime.c:dblm_rebuild_journal_update()` | No independent journal byte/count ceiling. Delta DB stores a marker plus the new value (or deletion marker) per changed primary key during rebuild; the latest value per primary key replaces its prior delta. | Writes while online rebuild is active. | Growth is bounded only by LMDB map/storage capacity; map-full aborts the write/rebuild step. | High-priority missing budget. Add telemetry first; then consider a bounded journal with pause/backpressure or restartable rebuild semantics. Do not simply drop journal entries. |
| `flat_dblm_runtime.c:flat_dblm_index_rebuild_step()` | Rebuild temporarily maintains shadow index, source snapshot, and delta DBIs; old index generation is dropped and tracked as orphan for cleanup on a later fresh open. | Rebuild disk/map footprint and DBI usage. | Temporary storage can approach an additional index plus source copy and accumulated delta; map full aborts the step. | Storage amplification, not a planner-memory limit. Document and benchmark worst-case peak map use; review orphan DBI cleanup separately. |

### D. Linear planner and legacy indexed query paths

| Location / enforcement | Current bound | Affected operation | Behavior when reached | Classification / disposition |
|---|---:|---|---|---|
| `src/lib/mod_dblm.c:DBLM_QUERY_MAX_INTERSECTION_CANDIDATES` | 262,144 primary-key candidates. | Cost-based linear plan and legacy indexed intersection/union. | Optimized path falls back to primary scan (or streaming delete for `delWhere`) when the candidate collector reports its cap. | Fallback budget. Retain initially; make observable in EXPLAIN reason/metrics. |
| `src/lib/mod_dblm.c:DBLM_QUERY_MAX_LINEAR_PLAN_BYTES` and `dblm_linear_live_bytes()` | 64 MiB of live candidate-set allocations across the linear plan's slots (candidate descriptors, key arenas, matched-index vectors, heap bitmaps). | Stage905 linear planner set operations. | Abandons optimized plan and falls back to primary scan. | Fallback budget. Retain; consider a future per-query setting only after telemetry and a public resource-policy design. |
| `src/lib/mod_dblm.c:dblm_query_try_index()` legacy multi-index path | At most 8 selected index hints; candidate count is capped at 262,144, but the candidate set is not assigned the 64 MiB `max_bytes` budget. | Multi-index intersection when the linear planner cannot handle the query. | Candidate-count cap/allocation failure triggers primary-scan fallback; byte usage can exceed the linear planner budget for long keys. | High-priority consistency gap. Apply a shared byte budget or route this path through the common bounded executor. |
| `src/lib/mod_dblm.c:dblm_query_try_union()` | Two OR branches; shared 262,144 candidate cap, but no explicit byte budget on the union candidate set. | Indexed OR/union execution. | Candidate cap/allocation failure triggers primary-scan fallback; byte usage depends on primary-key lengths. | Same high-priority budget gap as legacy intersection. Share a bounded collector with the linear planner. |
| `src/lib/mod_dblm.c:DblmLinearPlan` / `dblm_linear_plan_node()` | 256 operation slots and recursion depth 256. | Lowering boolean JSON_QUERY expressions into index scans and set operations; EXPLAIN plan output. | Planner declines the plan and falls back to a safe primary scan; EXPLAIN may report a primary plan. | Structural/stack guard. Retain; document that it is not a database-size cap. |
| `src/lib/mod_dblm.c:dblm_query_try_index()` | At most 8 selected equality-index hints in legacy path; duplicate paths are ignored. | Multi-index query planning. | Excess hints are not selected; remaining predicate evaluation occurs against fetched candidate records or the primary scan fallback. | Implementation budget. Prefer shared plan-node accounting rather than a separate hard-coded hint count. |
| `src/lib/mod_dblm.c:dblm_linear_set_sort_unique()` and legacy union sorting | Temporary sort buffer is one candidate descriptor per collected candidate. With the 262,144 candidate cap this is bounded by candidate count, but not separately charged to the 64 MiB live-set counter. | Union deduplication and candidate sorting. | Allocation failure causes fallback. | Temporary overhead. Include in future telemetry/budget accounting for a complete peak-memory model. |

### E. `delWhere`, `clear`, and prefix deletion

| Location / enforcement | Current bound | Affected operation | Behavior when reached | Classification / disposition |
|---|---:|---|---|---|
| `src/lib/mod_dblm.c:DBLM_QUERY_MAX_DELETE_COLLECT_BYTES` / `dblm_delete_collect_key()` | 64 MiB total for key descriptors plus packed primary-key arena. | Indexed `delWhere` candidate collection. | When the collector reaches its byte ceiling or allocation fails, the indexed collection path is abandoned and `dblm_delete_selected()` switches to `flat_dblm_scan_delete()` streaming in the same write transaction. | Good bounded-memory fallback. Retain; make fallback visible in diagnostics. |
| `dblm_delete_selected()` | No maximum deleted-record count. | `delWhere`, `delPrefixKeys`, `clear`. | Processes all selected records in one explicit write transaction; LMDB errors abort the transaction. | No collection cap on streaming path, but potentially long/large transaction. Retain atomic behavior; consider a separate batched/resumable API if workloads require it. |
| `flat_dblm_scan_delete()` | Cursor walks selected records and updates secondary indexes before deleting each primary record; no intermediate list. | `clear` and prefix/streaming `delWhere`. | Bounded working memory, but transaction duration and write amplification scale with rows and indexes. | Streaming strategy is appropriate. Keep transaction semantics explicit in docs. |

### F. JSON_QUERY, JSON documents, and FlatL value pools

| Location / enforcement | Current bound | Affected operation | Behavior when reached | Classification / disposition |
|---|---:|---|---|---|
| `src/lib/mod_json_query.c:JQ_MAX_TOKENS` | 512 lexer tokens including EOF. | JSON_QUERY compilation. | Compilation fails; DBLM reports invalid query. | Parser safety guard. Retain/document. |
| `mod_json_query.c:JQ_MAX_NODES` | 256 AST nodes. | JSON_QUERY boolean expression compilation. | Compilation fails; DBLM reports invalid query. | Parser safety guard. Retain/document. |
| `mod_json_query.c:JQ_MAX_SEGS` | 32 path segments per path. | JSON_QUERY path parsing/evaluation. | Further path syntax is not accepted as a complete expression; compilation fails. | Parser safety guard. Retain/document. |
| `mod_json_query.c:JQ_TEXT_MAX` | 256-byte token buffer; decoded token text max 255 bytes. | Field names, string literals, identifiers, path keys. | Lexer rejects an oversized token. | Parser safety guard. Retain/document. |
| `mod_json_query.c:JqNode.vals[32]` | `in`/`has` literal list max 32 values. | JSON_QUERY `in` and `has` predicates. | Parser rejects a list with more than 32 literal values. | Parser safety guard. Retain/document. |
| `mod_json_query.c:JQ_MAX_VALUES` / `jq_path_values()` | 1,024 path values per predicate evaluation. | `json.check`, `dblm.find/count`, `delWhere`, EXPLAIN ANALYZE predicate evaluation. | Values beyond the cap are silently not appended; no overflow status is returned. | **Correctness issue.** Change to explicit overflow/error or a streaming evaluator; never silently truncate. Stage914's adaptive allocation reduces small-query allocation pressure but deliberately preserves this cap. |
| `mod_json_query.c:jq_collect_at()` | 1,024 wildcard candidates/results. | `json.find` and `json.count` wildcard traversal. | Recursion stops at the cap without a truncation signal; results/count can be incomplete. | **Correctness issue.** Use streaming iteration or report a clear limit error. |
| `mod_json_query.c:jq_eval()` / boolean AST recursion | No separate evaluator-depth constant; recursion is indirectly bounded by the 256-node parser limit. | Deeply nested `not`, `and`, `or` expressions. | Query rejected at AST node/token limit or evaluator consumes bounded but nontrivial C stack. | Structural bound exists indirectly. Add explicit maximum expression depth or use iterative evaluation if stress tests show stack pressure. |
| `include/flat_value.h` and `src/common/value_json.c` | JSON nesting depth 128; arrays max 1,024 elements; objects max 128 keys; object key length max 127 bytes. | Parsing each JSON document for DBLM filtering and index extraction. | JSON parse/collection build fails; `flat_json_query_match()` treats invalid/non-JSON documents as non-matches; index extraction skips invalid documents. | Data-model/parser guards. Retain; document that a DBLM value is not necessarily a valid JSON document. |
| `include/flat_value.h` / `src/common/value_pool.c` | Per pool: one string chunk max 16 MiB, total owned string bytes max 64 MiB, max 4,096 pool slots. | JSON strings and string refs during JSON parsing/query evaluation. | Pool allocation fails; JSON parse/query operation fails or reports memory failure. | Safety/resource guards. Retain; clarify scope is per pool/document evaluation, not database-wide. |
| `include/flat_value.h` / `src/common/value_collection.c` | Per collection pool: max 2,048 live lists, 256 live objects; list max 1,024 elements; object max 128 keys. | JSON parse, result construction, index extraction. | Collection construction fails. | Runtime representation limits. Retain/document. |
| `src/lib/mod_json_query.c:flat_json_query_match()` | No DBLM-specific JSON document byte ceiling; allocates a `json_len + 1` source copy before parsing. Parser pool limits apply after the copy. | Every candidate record evaluated by DBLM. | Allocation failure returns memory failure; malformed/unsupported JSON is treated as non-match. A very large value can create a large transient source allocation before parser limits reject it. | High-priority missing per-document byte budget. Consider a configurable/documented JSON-query document ceiling or parser entry point that avoids the extra full copy. |

### G. Query arguments, pagination, EXPLAIN, and result materialization

| Location / enforcement | Current bound | Affected operation | Behavior when reached | Classification / disposition |
|---|---:|---|---|---|
| `src/lib/mod_dblm.c:dblm_query_run()` | Query text and selector each max 4,095 bytes; argument buffer max 8,191 bytes. | `dblm.find()` and filtered `dblm.count()`. | Argument parsing/compilation fails. | Input-size guard. Retain/document. |
| `mod_dblm.c:flat_native_dblm_del_where()` | Query and selector each max 2,047 bytes; argument buffer max 4,095 bytes. | `dblm.delWhere()`. | Argument parsing/compilation fails. | Input-size guard. Note the smaller limit differs from find/count. Consider unifying in a later API review, not silently changing it in this audit. |
| `mod_dblm.c:flat_native_dblm_explain()` / `flat_native_dblm_explain_analyze()` | Query max 4,095 bytes; selector max 511 bytes; argument buffer max 8,191 bytes. | `dblm.explain()` and `dblm.explainAnalyze()`. | Argument parsing/compilation fails. | Input-size guard. Document the selector-size difference. |
| `mod_dblm.c:dblm_query_run()` | `find` limit 0–1,024; offset 0–`UINT32_MAX`. | Returned `dblm.find()` page. | Larger limit/offset rejected. `find` returns at most 1,024 result objects per call. | Output cap, not query scan cap. Retain; pagination is the intended way to retrieve larger result sets. |
| `mod_dblm.c:dblm_native_index_lookup_string()` and index lookup wrappers | Index prefix/range lookup limit 0–1,024; offset 0–`UINT32_MAX`. | Returned index lookup page. | Larger limit/offset rejected. | Output cap. Retain/document. |
| `mod_dblm.c:flat_native_dblm_explain()` / analyze | Index display arrays are sized for 8 selected indexes; operation output arrays are sized for 256 plan operations. | EXPLAIN serialization. | Planner/hint caps limit output; object/list construction failure returns an error. | Diagnostics/output budget. Retain; keep aligned with planner caps. |
| `flat_dblm_count()` and filtered count | No row limit; scans/counts all matching records. Counter is `uint64_t`, then exposed as a FlatL numeric value (`double`). | Full count. | Runtime/LMDB scan errors fail; large counts beyond exact double integer precision may not be represented exactly by the public numeric type. | No row cap. Document numeric precision and consider a future exact-integer/string count API only if very large row counts are a supported target. |

## Cross-cutting behavior and fallback matrix

| Condition | Current behavior |
|---|---|
| Linear planner cannot lower a predicate, exceeds 256 plan operations/depth, estimated root candidates exceed 262,144, or the 64 MiB candidate budget/allocation fails | Safe primary scan fallback. Correctness is preserved at the cost of performance, assuming the JSON evaluator itself does not hit its silent 1,024-value truncation. |
| Legacy indexed intersection/union candidate cap or allocation failure | Primary scan fallback. The count cap is present; a matching byte budget is not. |
| `delWhere` candidate collector reaches 64 MiB or allocation fails | Streaming primary-cursor delete in the same write transaction. |
| `clear` / `delPrefixKeys` | Streaming cursor deletion in one write transaction; no candidate list. |
| JSON_QUERY path/wildcard expansion exceeds 1,024 values | Silent truncation today; this can change query truth/count/results. This is not a safe fallback. |
| LMDB map fills | LMDB write/rebuild operation fails with `MDB_MAP_FULL`; DBLM does not resize automatically. |
| LMDB reader/DBI/key limits are reached | LMDB error is propagated, or DBLM validation rejects the input. |
| JSON parser/value-pool limits are reached | Parsing/evaluation/index extraction fails; DBLM query matching treats invalid JSON as non-match, while allocation failure is reported as a memory failure. |

## Recommended disposition and priority

### P0 — resolve before treating DBLM as production-large-database ready

1. **Map-size configuration.** Add a design for setting map size before `mdb_env_open()` on new environments and safely resizing an existing environment under LMDB's rules. Specify platform-aware defaults, maximum validation, persistence behavior, and whether resize is explicit or operator-controlled. Do not auto-grow blindly across processes or while incompatible snapshots are active.
2. **JSON_QUERY truncation semantics.** Replace silent 1,024-value truncation with a visible limit error or streaming path. Apply consistently to `jq_path_values()` and `jq_collect_at()`. A query must never return a plausible but incomplete result without signaling it.

### P1 — close budget inconsistencies and expose storage amplification

3. Apply a common byte-budgeted candidate collector to legacy intersection and OR-union, or route them through the linear planner's bounded execution path.
4. Stage920 added exact logical delta-journal bytes and entry count to rebuild status; Stage921 added optional per-rebuild `rebuildJournalMaxEntries` / `rebuildJournalMaxBytes` limits with atomic write rejection. Source/shadow/delta physical page usage and batch duration remain unmeasured; aggregate budgets and physical map-full recovery are still separate concerns. Never silently truncate a journal.
5. Add a configurable or at least explicit per-document JSON_QUERY byte limit, or remove the extra source copy while preserving safe parser ownership.
6. Add transaction/snapshot age diagnostics. Do not forcibly expire transactions because that would break snapshot semantics.

### P2 — document and improve observability

7. Document 32 handles, 32 transactions, 64 cursors, 64 process-wide environments, 256 LMDB readers, 256 LMDB named DBIs, 32 logical indexes, key/path/name bounds, and the runtime-dependent LMDB key/map limits.
8. Report optimizer fallback reasons consistently (candidate count, candidate bytes, unsupported plan, allocation failure) in EXPLAIN/EXPLAIN ANALYZE without turning fallback into an error.
9. Document that `clear`, `delPrefixKeys`, streaming `delWhere`, and collected `delWhere` currently run in a single write transaction. A separately named resumable/batched API may be considered if atomic whole-operation semantics become too costly.
10. Consider aligning query text/selector input-size limits across find/count, delWhere, explain, and explainAnalyze in a separate compatibility review.

## Decisions intentionally not made in Stage915

- No default map size was selected. A value suitable for desktop 64-bit may be unsafe or impractical on Android/WASM and must be designed explicitly.
- No candidate count/byte limit was increased.
- No public per-query or per-database resource configuration API was added.
- No LMDB auto-resize, automatic transaction expiration, or journal truncation was added.
- No JSON wildcard cap was increased; its silent truncation is recorded as a correctness defect requiring a dedicated implementation stage.

## Validation

Stage915 changes documentation only. No runtime source, public API, defaults, or tests were changed. The Stage914 benchmark correctness and Termux stability results remain the baseline. Each P0/P1 implementation item should receive its own design/implementation stage and focused tests before changing behavior.

## Stage916 follow-up — LMDB map-size options design

Stage916 verified that the current public API is `dblm.open(path)` and has no options object. The LMDB map-size finding therefore requires a public API extension, not merely wiring an existing option. The proposed compatible extension is `dblm.open(path, { mapSize: bytes })`, with monotonic open-time capacity selection, no silent shrinking, and no remapping of an already-published process-wide environment. See `plans/stage916-dblm-lmdb-map-size-options-design.md` for the detailed contract, registry semantics, platform constraints, tests, and explicit non-goals. Stage916 is design-only; runtime behavior remains unchanged.


## Stage919 follow-up — configurable query candidate budgets

Stage919 extends the existing `dblm.open(path, options?)` contract with two environment-wide planner options:

- `queryMaxCandidates`: default 262,144 primary-key candidates; positive integer no greater than `UINT32_MAX`.
- `queryMaxBytes`: default 64 MiB; positive integer bounded by the target `SIZE_MAX`.

The options govern materialized indexed intersection/union candidate sets in both the linear planner and legacy indexed paths. The byte accounting includes candidate descriptors, packed primary-key arenas, sparse membership vectors, heap bitmaps, and temporary sort buffers. Exceeding either budget causes a safe primary-scan fallback; results are never truncated. Single-index streaming remains streaming and does not materialize the candidate set.

Because handles for one canonical path share an LMDB environment, they also share one planner policy. Reopening an already shared environment with different effective query limits fails with `dblm.open.query_limits_busy`. Calls without these options preserve the defaults and remain source-compatible. `mapSize` remains independent and retains the Stage917 monotonic map-size policy.

The separate `delWhere` collector budget and online rebuild journal budget are not changed by this stage.
