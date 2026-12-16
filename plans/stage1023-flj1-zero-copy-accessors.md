# Stage1023 — Generic FLJ1 Zero-Copy Accessors

## Goal

Introduce a reusable, runtime-independent API for navigating FLJ1 binary JSON
buffers directly. Access must be read-only and zero-copy: value handles are
(offset, length) views into the original buffer, not reconstructed FlatValue
trees or JSON text.

## Changes

- Add `include/flat_json_binary.h` and `src/common/flat_json_binary.c`.
- Keep the accessor independent of DBLM, LMDB, FlatValue, and runtime state.
- Validate the complete FLJ1 envelope and recursively validate all nodes,
  container directories, key/value ranges, scalar payloads, reserved fields,
  and nesting depth at open time.
- Expose typed scalar access, object count/lookup/ordered access, array
  count/index access, RFC 6901 JSON Pointer traversal, and allocation-free
  object/array iterators.
- Return string and object-key slices directly into the caller-owned FLJ1
  buffer. Document the lifetime and immutability requirement.
- Add native and WASM build integration because this is a common utility,
  not a DBLM-only implementation.
- Add DBLM case #221 to exercise nested objects, escaped JSON Pointer
  segments, arrays, scalar payloads, iterators, empty containers, zero-copy
  slices, and rejection of a corrupted nested offset.
- Add the normative accessor API documentation and documentation index entry.

## Deliberate stage boundary

This stage introduces the generic accessor layer only. It did not switch DBLM `find()` / JSON_QUERY, JSON index add/update/build/rebuild/check,
or `delWhere()` to direct FLJ1 navigation. Stage1024 now integrates query
evaluation and `delWhere()`; JSON secondary-index maintenance remains subsequent work.
The existing `dblm.get()` public STRING return contract remains unchanged.
`numericKeyIndex` is independent of JSON storage and is not part of this
integration.

## Validation performed

- Compiled the standalone accessor test against the repository value/JSON
  sources with `-Wall -Wextra`; passed.
- Ran the standalone binary; output `flj1-accessor-ok`.
- Compiled `src/common/flat_json_binary.c` with `-Wall -Wextra -Werror
  -std=c11 -D_GNU_SOURCE -fsyntax-only`; passed.
- Confirmed the source is included in native `VM_SRC` and WASM `VM_SRC`.
- The repository Make target was attempted but could not complete in this
  environment: the default build first lacked the vendored TF-PSA-Crypto
  archive, and a `jwt=0` retry exceeded the available build window while
  compiling the existing SQLite dependency. Therefore the full harness
  invocation and DBLM suite are left for user-side verification.
