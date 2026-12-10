# Stage 820 — DBSl long SQL and parameter strings

## Problem

Stage 819's DBSl cases 006, 010, and 016 failed before reaching SQLite:
`dbsl.exec.args` for the first two and `dbsl.bind.args` for the third. The
underlying FlatL value parser only accepted quoted string payloads up to
`FLAT_INLINE_STR_MAX` (127 bytes), even though FlatL strings can be stored in
the string pool. It also treated escaped quote characters as string terminators.

## Changes

- Parse quoted string literals into a temporary buffer sized to the source
  literal, then store short values inline and long values in the VM string pool.
- Recognize escaped quote, backslash, newline, carriage return, and tab
  sequences; preserve unknown backslash sequences for path compatibility.
- Advance the parser over escaped quote characters correctly.
- Increase the native expression scratch buffer to 4096 bytes, matching the
  assignment-RHS parser's supported input size.
- Document long SQL and bind string support in the native DBSl reference.

## Verification

- `make -B flc` passed.
- FLC compilation passed for DBSl cases 006, 010, and 016.
- A native `flvm` build was attempted with `make -j2 flvm dbsl=1 dbsl_compile=1 jwt=0`,
  but exceeded the available 200-second build window. Runtime tests are not
  claimed as passing in this environment.
- No full test suite was run.

## Follow-up verification

After rebuilding `flvm`, run `bin/run_tests dbsl[6,10,16]`, then
`bin/run_tests dbsl` to validate the complete DBSl suite.
