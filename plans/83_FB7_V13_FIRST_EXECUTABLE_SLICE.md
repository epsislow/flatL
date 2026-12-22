# FB7-v13 — First Executable Terminal Slice

**Base:** `flatL-fbd-v1b` snapshot commit `9835b12e981f170c2d3aff41c8d483eebe3bf89d` (FB7-v12 included).

## Scope

This is the first executable FB7 integration slice. It deliberately supports only a source program with:

- exactly one block, `#main`;
- no block parameters;
- exactly one instruction;
- that instruction is `OK` or `FAIL`.

`RETURN` is deferred. All other source shapes and instructions are rejected with an explicit compiler diagnostic and no output file.

## Compiler path

For `FLAT_FB_VERSION=7`, the compiler builds a CODE v1 payload containing one block and one typed instruction (`FB7_OP_OK` or `FB7_OP_FAIL`), then writes it into the FB7-v1 container using the existing canonical container writer. The existing FB6 compiler path is unchanged.

## Loader and VM path

`flat_fb_load_file()` and `flat_fb_load_buffer()` recognize the FB7 container format version, validate its container and CODE v1 payload, and accept only the one-block/one-terminal subset above. The loader maps the typed terminal operation to the equivalent legacy terminal opcode in a minimal in-memory `FlatBytecode` view. `flvm` then executes it through the existing VM terminal handling. This is a deliberately small compatibility adapter, not a second VM and not a general FB7 instruction decoder.

## Semantics

- `OK` returns the existing VM success result (process exit status 0).
- `FAIL` returns the existing VM logical-failure result (process exit status 2).
- `RETURN` is not encoded or executed by this slice.

## Build-time optional modules

`make flvm-minimal` builds the native VM with independently optional modules/transports disabled: HTTP, DOM, language `env` module, path, filesystem, encoding module, regex, hash, JWT, bytes, SQLite, MariaDB, LMDB, TLS, and native UIWeb.

`src/common/flat_env.c` remains linked even with `env=0`, because it provides core VM/runtime environment-context functions. Only `src/lib/mod_env.c` is optional. Core VM facilities and built-in modules without independent Makefile switches remain enabled. POSIX math/list/object/CSV plugin shared libraries are not dependencies of the `flvm` target and are not built by this target.

## Tests

- `make test-fb7-exec`: compiles and executes FB7 `OK` and `FAIL`, checks their process results, compares equivalent FB6 behavior, and confirms `RETURN` is rejected without creating output.
- `make test-fb7-exec-minimal`: runs the same executable smoke test while disabling optional native modules/transports.
- `make test-fb7-container`: existing writer, loader, CODE v1, VALUE registry, CODE v2, and version-selector tests.

The FB7 execution test is separate from the container-only aggregate because it requires both `flc` and `flvm`.
