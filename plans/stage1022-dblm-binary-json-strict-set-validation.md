# Stage1022 — DBLM Binary JSON Strict `set()` Validation

## Goal

Make `jsonFormat: 1` enforce actual JSON input, rather than inheriting the permissive text fallback used by DBLM query/index extraction, and make case #220 compare JSON values independently of object member order.

## Changes

- Add `dblm_json_document_init_strict()` for format-1 writes. It rejects empty/whitespace-only input and embedded NUL, parses with `flat_json_parse()`, and rejects any input that is not one complete JSON document.
- Keep `dblm_json_document_init()` and `flat_json_query_parse_value()` behavior unchanged for format 0 and query/index compatibility; format 1 writes call the strict initializer.
- Update case #220 to parse the expected JSON in a separate string/collection pool and compare canonical `flat_json_stringify()` output. Separate pools are required because FlatValue collection IDs are pool-local.
- Preserve the existing `suite = "dblm"`, `kind = "exec"`, `expect_exit`, and `stdout_contains` harness metadata.

## Validation performed

- `cc -std=c99 -D_XOPEN_SOURCE=700 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Iinclude -Isrc/lib -Iexternal/lmdb/liblmdb -fsyntax-only src/lib/flat_dblm_runtime.c` — passed.
- Built the missing vendored dependency with `make -s tf-psa-crypto-native` — passed.
- Built and ran `make -s test-dblm-bjson-set-storage TEST_BIN=/tmp/dblm_bjson_set_storage && /tmp/dblm_bjson_set_storage` — passed; output `dblm-bjson-set-storage-ok`.
- Built the harness and ran `bin/run_tests 'dblm[220]' -v -e -o` — passed, 1/1.
- Attempted the full DBLM suite. It could not complete within the available run window; initial attempts also showed missing `flc`/`flvm` binaries until those were built. Do not interpret the incomplete full-suite run as a pass.

## Boundary

This stage only corrects strict format-1 write validation and its regression test. `dblm.get()` format-1 decoding remains the next integration stage.
