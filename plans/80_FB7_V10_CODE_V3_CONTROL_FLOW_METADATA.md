# FB7-v10 — CODE v3 Explicit Control-Flow Metadata

**Base:** complete, user-validated `flatL-FB7-v9.zip`.
**Scope:** introduce a versioned CODE v3 schema with explicit block terminators and ordered successor lists.
**Compatibility:** CODE v1 and CODE v2 headers, record layouts, bytes, APIs, and validation remain unchanged. No compiler lowering or VM dispatch is enabled.

## 1. Why CODE v3

CODE v2 has a block table but no explicit control-flow edges or terminator contract. Inferring CFG edges from opcode names would be unsafe because the schema has not defined the full operand/branch semantics of those opcodes. CODE v3 therefore stores CFG metadata explicitly and does not infer it from instruction opcodes.

## 2. CODE v3 payload layout

The CODE v3 header is 56 bytes, little-endian:

| Offset | Field |
|---:|---|
| 0 | `C7OD` magic |
| 4 | version = 3 (`u16`) |
| 6 | header size = 56 (`u16`) |
| 8, 12, 16, 20 | block, instruction, operand, constant counts (`u32`) |
| 24, 28, 32, 36 | block, instruction, operand, constant table offsets (`u32`) |
| 40 | constant-data offset (`u32`) |
| 44 | successor count (`u32`) |
| 48 | successor-table offset (`u32`) |
| 52 | reserved, zero (`u32`) |

The block record is 24 bytes. Its first 16 bytes retain the CODE v2 block record. The extension is `first_successor` (`u32`), `successor_count` (`u16`), `terminator` (`u8`), and reserved zero (`u8`). The successor table contains ordered `u32` block IDs and is placed after the constant descriptors and before constant data. Instruction, operand, and constant records retain their existing sizes and meanings.

## 3. Terminator and edge contract

- `FALLTHROUGH`: exactly one successor.
- `JUMP`: exactly one successor.
- `BRANCH`: exactly two successors; order is true-edge then false-edge.
- `RETURN`, `HALT`, `UNREACHABLE`: zero successors.
- Every block must contain at least one instruction. The block's final instruction is its terminator instruction; opcode-to-terminator semantic matching is intentionally not inferred in this schema revision.
- Successor slices are contiguous, ordered by block ID, and must consume the entire successor table.
- Every target must be an existing block. Back-edges and self-loops are valid. Multiple ordered edges may target the same block.
- Reachability is not required; unreachable blocks can be represented explicitly with `UNREACHABLE`.

## 4. Validation and compatibility

The v3 encoder and parser validate header/table bounds, exact offsets, reserved bytes, block instruction coverage, successor-slice coverage, terminator arity, and target ranges. CODE v3 reuses CODE v2's VALUE_ID and name-binding checks over serialized instruction order. It does **not** claim branch-sensitive dataflow correctness: definitions and bindings are not yet merged across CFG paths.

CODE v1/v2 entry points reject v3 payloads by version dispatch and retain their original binary layouts. The outer FB7 container format is unchanged.

## 5. Tests

`make test-fb7-code-v3` verifies a multi-block graph with a jump, conditional branch, and return blocks; round-trip preservation of ordered edges; v2 parser rejection of v3 payloads; invalid terminator arity and out-of-range target rejection; and valid loop/back-edge representation. The aggregate `make test-fb7-container` includes the v3 test and prints an `OK` marker for every test target.

## 6. Explicit non-goals

- No compiler or VM integration.
- No inference or verification that the final opcode matches the declared terminator.
- No CFG reachability, dominator, post-dominator, or branch-sensitive VALUE_ID/name-binding dataflow analysis.
- No changes to FB v14, container format 15, CODE v1/v2, or existing `flc_fb_dense` tests.
