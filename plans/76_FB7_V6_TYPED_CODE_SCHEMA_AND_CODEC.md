# FB7-v6 — Typed CODE Schema and Codec

**Base:** `flatL-FB7-v5.zip`.  
**Target:** define and implement the first versioned typed CODE payload inside the existing format-byte-15 container.  
**Compatibility:** FB v14 remains the compiler default and its writer, loader, VM stream, and functional tests are unchanged.

## 1. Scope and boundary

This stage introduces a standalone CODE payload schema and bounded encoder/parser. It does **not** yet route source compilation to FB7, construct `FlatBytecode` from format 15, or execute FB7 in the VM. Those integrations require the VALUE_ID/name-binding runtime model and are deliberately deferred. The CODE payload can already be embedded in the v7 container's required `CODE` section and independently validated.

The codec is native/WASM build-visible through `FB_SRC`. Its public API is `flat_fb_v7_encode_code`, `flat_fb_v7_parse_code`, and `flat_fb_v7_free_code` in `include/fb_v7_code.h`.

## 2. CODE payload header (48 bytes)

All integers are little-endian. Offsets are relative to the beginning of the CODE payload.

| Offset | Width | Field |
|---:|---:|---|
| 0 | 4 | Magic `C7OD` |
| 4 | 2 | Schema version `1` |
| 6 | 2 | Header size `48` |
| 8 | 4 | Block count |
| 12 | 4 | Instruction count |
| 16 | 4 | Operand count |
| 20 | 4 | Constant count |
| 24 | 4 | Block table offset; exactly `48` |
| 28 | 4 | Instruction table offset |
| 32 | 4 | Operand table offset |
| 36 | 4 | Constant table offset |
| 40 | 4 | Constant data offset |
| 44 | 4 | Reserved; zero |

Tables are contiguous and ordered: block table, instruction table, operand table, constant table, constant data. No unclaimed bytes or trailing data are permitted. Every multiplication/addition and range is checked before allocation or pointer formation.

## 3. Fixed records

### 3.1 Block record (16 bytes)

`block_id:u32`, `first_instruction:u32`, `instruction_count:u32`, `flags:u32`. The initial schema requires zero-based sequential block IDs, contiguous instruction ownership in block-table order, and zero flags. Every instruction belongs to exactly one block.

### 3.2 Instruction record (16 bytes)

`opcode:u16`, `flags:u16`, `first_operand:u32`, `operand_count:u16`, `reserved:u16`, `source_line:u32`. Instructions are stored in block order. Operand ranges are contiguous, non-overlapping, and cover the complete operand table. Initial flags and reserved fields are zero.

Semantic opcodes are independent of legacy `OP_*` byte values: ASSIGN, GUARD, CALL, RETURN, FOREACH, OK, FAIL, PANIC, NATIVE, FREE, FOR, JUMP, CALL_BLOCK, NEXT, CALL_FUNCTION, PANIC_RESET, PANIC_REASON, FREEZE, PANIC_LOC, WHILE, DOWHILE, LOOP. Unknown opcodes are rejected in schema v1. The opcode number identifies the semantic operation; operand roles are assigned by that opcode's lowering contract, not inferred from byte strings.

### 3.3 Operand record (16 bytes)

`kind:u8`, `flags:u8`, `reserved:u16`, `value:u64`, `aux:u32`. Initial flags/reserved/aux are zero except that `value` carries the typed value/reference. Kinds:

- CONST: constant-pool index;
- NAME, EXPR, TAG: index of a UTF-8 constant;
- BLOCK: zero-based block ID;
- FUNCTION, NATIVE: stable table index (cross-section bounds are validated when those tables are integrated);
- I64, U64, F64: immediate 64-bit bits; F64 is IEEE-754 binary64;
- BOOL: immediate 0 or 1.

The codec checks constant and block references immediately. NAME/EXPR/TAG must point to UTF8 constants. Function/native references receive cross-section validation when FFUN/FNUN v7 schemas are implemented. The first compiler-lowering contract will define the ordered operand roles for each opcode before source compilation is switched to this representation; this codec stage intentionally does not guess missing roles from legacy payloads.

### 3.4 Constant record (16 bytes)

`kind:u8`, `flags:u8`, `reserved:u16`, `data_offset:u32`, `length:u32`, `reserved2:u32`. Data offsets are CODE-payload-relative and must exactly follow the preceding constant's bytes. Kinds are UTF8, BYTES, I64, U64, F64, BOOL. Numeric widths are exact (8 bytes), BOOL is one byte with value 0 or 1, and UTF8 is validated as canonical UTF-8. Constant data is borrowed by the parser from the input CODE slice; only view arrays are allocated.

## 4. Validation and ownership

- The parser rejects unsupported schema versions, nonzero reserved/flag fields, unknown opcode/operand/constant kinds, invalid counts, noncanonical table offsets, invalid references, malformed UTF-8, invalid scalar lengths, gaps/overlaps, and trailing bytes.
- The parser allocates only bounded record-view arrays after validating table arithmetic. Constant payloads remain borrowed from the caller's CODE buffer.
- `flat_fb_v7_free_code` frees only arrays allocated by the parser and clears the view. The input payload remains caller-owned and must outlive the view.
- Encoder output is a newly allocated buffer released with `free()` by the caller.

## 5. Build and tests

- Added `src/common/fb_v7_code.c` to native and WASM `FB_SRC` lists.
- Added `make test-fb7-code`; aggregate `make test-fb7-container` now runs writer, container loader, and typed CODE codec tests, each with its own `OK` marker.
- Codec tests cover a multi-block instruction stream, typed immediates, constant and name references, UTF-8 constants, round-trip, bad offsets/counts, invalid references, malformed UTF-8, and trailing bytes.
- `make flc -j2`, `make mkfb`, `make fbdump`, and `make flvm` completed successfully in the local build environment. The initial foreground `make flvm` exceeded the command window; a background build completed with exit code 0, and a subsequent `make flvm` confirmed the target up to date.
- `make run_tests` builds without the pre-existing unused-static-function warning after removing the unused `catalog_emit_suite` wrapper; no runtime behavior changed.
- `bin/run_tests flc_fb_dense -v -o`: 40/40 passed in this archive's test corpus. The user's Termux checkout separately reports 42/42, reflecting its two additional discovered cases.
- The codec smoke test also passes an AddressSanitizer + UndefinedBehaviorSanitizer build with `-Wall -Wextra -Werror`.
- This stage does not modify existing language functional test definitions or the v14 writer/loader/VM path.

## 6. Next

FB7-v7 defines VALUE_ID and name-binding semantics, plus the cross-section rules that make NAME/EXPR/TAG and function/native references executable. The later compiler/loader integration stage will lower existing FGIR structured operands into this typed representation while preserving FB v14 as the default until explicit dual-format validation is complete.
