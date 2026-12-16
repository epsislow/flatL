# Stage1030 — DBLM JSON Path Regression and Integrity Tests

## Goal

Harden the Stage1029 JSON Path API through regression tests for transaction integration, snapshot visibility, secondary-index maintenance, unique constraints, path grammar boundaries, and parity between `jsonFormat: 0` and `jsonFormat: 1`.

## Runtime corrections exposed by the tests

### Preserve parsed collection trees during copy-on-write mutation

A JSON document parsed for `setPath`/`delPath` initially has an unbound root collection. Parsing a replacement JSON object or allocating a nested copy-on-write collection can reclaim and reuse an unbound collection slot while the original document is still being traversed. This could corrupt sibling properties or make nested array operations such as prepend fail.

`setPath` now retains the parsed root immediately after loading it, before parsing the replacement value, and keeps it alive through recursive copy-on-write and serialization. The retained root is released on both success and error paths. This preserves all unrelated fields and protects nested object/array nodes while new collections are allocated.

### Respect the internal format when checking NUL bytes

FLJ1 is a binary envelope and necessarily contains zero bytes. The common path loader previously applied the format-0 embedded-NUL rejection before distinguishing binary storage, which could reject valid format-1 documents during structural mutation. The NUL check now applies only to format-0 JSON text. For format 1, the loader copies the FLJ1 bytes before decoding into the same runtime string pool, so decoder allocations cannot invalidate its input buffer.

## Added tests

- #229: format-0 abort and format-1 commit for `setPath`/`delPath`; verifies read-your-writes and that an open read transaction retains its LMDB snapshot while a writer commits.
- #230: unique scalar and multi-value secondary-index maintenance after path updates and deletes in format 0; verifies old/new posting counts and `indexCheck()` consistency.
- #238: repeats the same secondary-index mutation and integrity checks independently for format 1.
- #231 and #232: a `setPath` update that violates a READY unique index is rejected for format 0 and format 1.
- #233: JSON_QUERY wildcard syntax is rejected by `getPath`.
- #234: malformed replacement JSON is rejected by `setPath`.
- #235: deleting the complete root through `delPath('$')` is rejected.
- #236: array-at-root paths (`$[1].at`) and quoted object-property names are exercised in both formats; sibling properties are verified unchanged after mutations.
- #237: missing intermediate objects are not implicitly created by `setPath`.

Existing #228 also now passes with the copy-on-write lifetime correction, including nested `[<]` prepend and `[>]` append in both formats.

## Invariants under test

- Path operations continue to use the normal DBLM write path.
- Explicit transaction commit/abort semantics are preserved.
- LMDB read snapshots remain stable across a committed writer.
- Secondary-index postings are updated atomically with the primary value.
- Unique-index conflicts reject the mutation.
- JSON_QUERY's independent wildcard and array-length syntax remains unchanged.
- Format 0 and format 1 expose the same public path behavior.
- Unmodified sibling properties and array elements remain unchanged.

## Validation

- DBLM cases #224–#238: 15/15 passed.
- New Stage1030 cases #229–#238: 10/10 passed.
- JSON suite: 52/52 passed.
- Native Clang `flvm` build with `jwt=0`: passed.
- GCC `-fsyntax-only -Werror` check for `src/lib/mod_dblm.c`: passed.
- Full DBLM suite was attempted but did not complete in the available run window; native C test targets that link TF-PSA-Crypto could not link because `bin/tf-psa-crypto-native/core/libtfpsacrypto.a` is absent. This is an environment/dependency limitation, not a reported passing full-suite result.
- WASM/Emscripten was not run because `emcc` is unavailable in this environment.

## Scope

No durability, autocommit, LMDB schema, or benchmark changes. Benchmark work remains a later stage and uses three measured rounds with warm-up kept separate.
