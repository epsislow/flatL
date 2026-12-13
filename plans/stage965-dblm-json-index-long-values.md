# Stage965 – DBLM JSON Index Long Values

## Goal

Prevent oversized JSON scalar strings from reaching LMDB as secondary-index keys. Preserve query correctness by rejecting unsupported indexed values explicitly rather than silently omitting their postings.

## LMDB key limit

- Query the actual per-environment limit using `mdb_env_get_maxkeysize(global->env)`. Do not hard-code a page-size assumption or change the vendored LMDB configuration.
- String secondary-index keys have a one-byte type tag followed by the UTF-8/raw string bytes. Therefore a string of length `N` is representable only when `N + 1 <= max_key_size`.
- Boolean and Number index encodings are fixed-size and unaffected.

## Public behavior

- If a READY index would need to store an oversized string during `dblm.set`, reject the write with `dblm.index.value_too_long`.
- The check occurs during extraction/preflight, before active-index postings, rebuild journals, Key Tags postings, or the primary record are modified. For implicit transactions the write is aborted; for explicit transactions the failed `set` does not mutate that transaction.
- If an existing record contains an oversized indexed string, `dblm.indexBuild` fails with `dblm.index.value_too_long`. Its LMDB write transaction is aborted, so the partially created index is not published READY.
- Online index rebuild scan/replay also fails with the same diagnostic. The rebuild remains in its recoverable BUILDING state until the caller stops/drops it; it must never publish an incomplete index.
- Public `dblm.indexLookup` rejects an exact string key that cannot be represented by the same LMDB key limit with `dblm.index.value_too_long`.
- Internal JSON query planning treats an over-limit equality key as impossible in a READY index (zero estimate/empty exact stream), and mixed cursor executors fall back safely instead of passing an invalid key to LMDB.
- Prefix lookup rejects a start prefix whose tagged bound exceeds the LMDB key limit. A range's upper bound is compared in memory and need not itself be stored as an LMDB key.
- `dblm.indexCheck` reports `dblm.index.value_too_long` if it encounters legacy/corrupt state containing an indexed value that cannot be represented.

## Why reject instead of truncating or hashing

Prefix-plus-hash encoding would change the index key format and would not preserve exact equality, lexical ordering, prefix lookup, and range semantics without additional candidate-verification machinery. Silently skipping oversized values would make READY indexes incomplete and could cause false-negative query results. Explicit rejection is the safest compatible behavior for this stage.

## Implementation

- Extend scalar extraction with the actual environment max-key size.
- Preserve a dedicated internal error sentinel through scalar/list extraction and all write/build/rebuild/check paths.
- Map the sentinel to the stable public diagnostic `dblm.index.value_too_long`, not an LMDB errno.
- Do not change the persistent catalog format, DBI names, key encoding for values within the limit, or query planner behavior.

## Tests

- #176: a pre-existing oversized indexed scalar causes `dblm.indexBuild` to fail with `dblm.index.value_too_long`; a second VM verifies the definition remains not READY.
- #177: replacing an existing indexed value with an oversized scalar causes `dblm.set` to fail; a second VM verifies the old primary value and READY index posting are unchanged.
- #178: exact `indexLookup` rejects an oversized query key.
- #179: `indexLookupPrefix` rejects an oversized tagged seek bound.
- #180: `indexLookupRange` rejects an oversized tagged lower seek bound.
- The test string is 8191 bytes, the largest value accepted by the current JSON string parser, and exceeds the LMDB maximum key size on the project's common 4 KiB/16 KiB page-size targets. On a platform whose LMDB page size allows a larger key than the JSON parser can produce, these rejection-specific tests would need a page-size-aware harness.
- Existing index lookup, build, rebuild, and maintenance cases remain regression coverage.

## Validation

- Native `flvm` built with Clang and DBLM enabled.
- New cases #176–181: PASS 6/6.
- DBLM cases #1–181: PASS 180/180 available cases in bounded ranges; #6 is absent from the Stage964 source archive.
- Native Clang `flvm` build with DBLM enabled: PASS. Existing vendored LMDB warning at `mdb.c:6583` (`unused parameter excl`).
- GCC strict syntax validation (`-Wall -Wextra -Werror`, suppressing the pre-existing unused-parameter warning): PASS.
- Documentation generation: PASS (`make gen_doc_site`, 89 sections).
- WASM/Emscripten validation was not run because `emcc` is unavailable in this environment.
