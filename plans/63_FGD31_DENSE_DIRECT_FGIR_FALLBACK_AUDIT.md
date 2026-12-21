# FGD31 — FB Dense direct-FGIR fallback audit

## Purpose

Record the exact boundary between the direct FB Dense parsers and the legacy
`flat_fb_dense_expand_line()` → ordinary FGIR text parser path before removing
that fallback. This stage is an audit/design checkpoint only: it does not change
the parser, grammar, FGIR representation, T0, or VM.

## Dispatch order observed in `src/common/parse.c`

For a source line beginning with `&`, the parser first strips an existing EOL
`#.alias` with `flat_line_label_strip_eol()`. It then tries these direct parser
groups, in order:

1. `flat_fb_dense_parse_func_call_line()` → `FGIR_FUNC_CALL`.
2. `flat_fb_dense_parse_terminal_line()` → `FGIR_OK`, `FGIR_FAIL`,
   `FGIR_NEXT`, `FGIR_RETURN`.
3. `flat_fb_dense_parse_assign_line()` → `FGIR_ASSIGN`.
4. `flat_fb_dense_parse_guard_line()` → `FGIR_GUARD`.
5. `flat_fb_dense_parse_call_block_line()` → `FGIR_CALL_BLOCK`.
6. `flat_fb_dense_parse_call_line()` → `FGIR_CALL`.
7. `flat_fb_dense_parse_lifecycle_line()` → `FGIR_FREE`, `FGIR_FREEZE`.
8. `flat_fb_dense_parse_panic_line()` → `FGIR_RAISE_PANIC`,
   `FGIR_PANIC_RESET`, `FGIR_PANIC_REASON`, `FGIR_PANIC_LOC`.
9. `flat_fb_dense_parse_loop_line()` → `FGIR_LOOP`, `FGIR_WHILE`,
   `FGIR_DOWHILE`, `FGIR_FOREACH`, `FGIR_FOR`.
10. `flat_fb_dense_parse_jump_line()` → `FGIR_JUMP`.
11. `flat_fb_dense_parse_native_line()` → `FGIR_IO` or `FGIR_ASSIGN`
    depending on the result binding.

When every segment in a packet belongs to one recognized group, that group
constructs FGIR instructions directly. The EOL alias is copied to the final
instruction emitted by the packet using the existing `FgirInstr.line_label`
field. `FGIR_FUNC_CALL_VM` remains a downstream lowering decision and is not a
separate source-level dense opcode.

## What still uses expansion/reparse

If none of the direct group parsers accepts the complete packet, `parse.c`
falls through to `flat_fb_dense_expand_line()`. That routine splits top-level
comma segments, calls `expand_segment()` for each segment, and produces
canonical ordinary FlatL instruction text. The common FGIR parser then parses
those strings and determines their instruction kinds.

This fallback is not equivalent to “only unknown opcodes”: it also handles
mixed packets whose segments belong to different direct groups, and any
currently supported segment form not accepted by a direct group parser. The
fallback must therefore not be removed merely because each opcode family has
at least one direct parser.

## Removal criteria for a future stage

Before deleting the fallback, add an exhaustive compatibility matrix from the
actual `expand_segment()` grammar and compare each accepted segment/packet
against direct FGIR output. Include at least:

- mixed opcode families in one comma packet;
- all supported operand forms and catalog references (`pN`, `sN`, `nN`, `dN`);
- result bindings and function tag sections;
- loop/call targets and any local `#:` target forms accepted by expansion;
- EOL aliases on single- and multi-instruction packets;
- diagnostics for malformed operands, empty segments, excessive segment count,
  and oversized lines.

For each case, compare instruction count, `FgirInstr.kind`, canonical `text`,
metadata fields (`call_target`, `call_out`, loop/function fields), `line_label`,
and downstream T0/runtime behavior. Only after every accepted legacy form has a
direct equivalent should a later stage replace the fallback with a direct mixed
packet builder and remove the expand/reparse path.

## Explicit non-goals

FGD31 does not alter source syntax, parser acceptance, error wording, FGIR
structures, T0 opcodes, VM execution, or the direct parser implementations.
It is documentation-only and does not claim that the fallback is removable.
