# FB7-v2 — Binary Container and Section Directory Specification

**Status:** specification stage; no executable code changes.  
**Base:** `flatL-FB7-v1.zip` (FB7-v1 baseline and compatibility contract).  
**Target:** project FB v7, on-disk format byte **15**.  
**Compatibility:** existing on-disk formats 3–14 remain unchanged and continue to use the existing reader path.

## 1. Normative conventions

- All multibyte integers are unsigned little-endian unless a field explicitly says otherwise.
- File offsets are absolute from byte zero of the complete file.
- Section lengths are byte counts and exclude alignment padding.
- All arithmetic used to validate offsets, lengths, and table sizes must be checked for overflow before addition or multiplication.
- The file is not memory-mapped as trusted data. Every count, range, and reference is untrusted until validated.
- `FB v7` is the project format name; the byte at header offset 5 is the on-disk format version and is exactly `15` for this container.

## 2. Fixed header (40 bytes)

| Offset | Width | Field | Required value / meaning |
|---:|---:|---|---|
| 0 | 4 | `magic` | ASCII `FLAT` |
| 4 | 1 | `sentinel` | `0xff` |
| 5 | 1 | `format_version` | `15` |
| 6 | 2 | `header_size` | `40` |
| 8 | 4 | `header_flags` | `0`; unknown bits are invalid in v1 of this container |
| 12 | 2 | `block_count` | Number of blocks; must be nonzero and within implementation limits |
| 14 | 2 | `section_count` | Number of directory entries; must be nonzero and within implementation limits |
| 16 | 4 | `var_slots` | Existing FlatL variable-slot upper bound; must not exceed `FLAT_MAX_VARS` |
| 20 | 8 | `directory_offset` | Absolute offset of the section directory; exactly `40` in this version |
| 28 | 8 | `file_size` | Exact complete file size in bytes; must equal the supplied buffer/file length |
| 36 | 4 | `reserved` | Must be zero |

The fixed header is followed immediately by the directory. No extension bytes are permitted between the header and directory in container version 1. A future incompatible header extension requires a new container version or an explicitly specified larger `header_size` with defined extension semantics; readers must not silently ignore unknown header bytes.

## 3. Section directory

Each directory entry is exactly 24 bytes:

| Entry offset | Width | Field | Meaning |
|---:|---:|---|---|
| 0 | 4 | `section_id` | FourCC, stored as four ASCII bytes |
| 4 | 4 | `section_flags` | Bit 0 = REQUIRED; all other bits must be zero |
| 8 | 8 | `section_offset` | Absolute file offset of the section payload |
| 16 | 8 | `section_length` | Exact payload length, excluding padding |

The directory occupies `[40, 40 + section_count * 24)`. The multiplication and end offset must be checked for overflow and must fit within `file_size`.

### 3.1 Directory invariants

1. Every `section_id` is unique. Duplicate IDs invalidate the file, including duplicates of unknown IDs.
2. Entries are sorted by ascending unsigned FourCC byte sequence. Writers must emit this canonical order; readers reject noncanonical ordering.
3. Every section starts at an 8-byte-aligned offset.
4. A nonempty section must begin at or after `align_up(directory_end, 8)` and end at or before `file_size`.
5. A zero-length section is permitted only for a section explicitly documented to allow emptiness; the initial required sections do not allow it. For v1, no zero-length section entries are emitted.
6. Section ranges must not overlap each other, the header, or the directory. Padding bytes between regions are zero and are not included in any section length.
7. The file ends at the end of the last section payload; trailing bytes are invalid. This prevents hidden or ambiguously-owned data.
8. The required `CODE` section must occur exactly once and have nonzero length.
9. Unknown sections with REQUIRED set cause load failure. Unknown sections without REQUIRED set are skipped after their ranges and flags have been validated.
10. A known section's REQUIRED bit does not make an otherwise optional section mandatory; presence requirements are defined by the section registry below.

## 4. Initial section registry

FourCC bytes are written literally in ASCII order. Numeric values below are shown as their four bytes, not as host-endian integer constants.

| ID | Required presence | REQUIRED flag | Purpose |
|---|---|---|---|
| `CODE` | Yes | Yes | Block/code payload. Its internal typed instruction and block-table encoding is specified in FB7-v5; until then the v2 container treats its bytes as an opaque nonempty payload. |
| `BLBL` | No | No | Block labels. If present, its count and ordering must correspond to `block_count`. |
| `FNUN` | No | No | Source-unit-scoped optional native declarations and block-to-unit mapping. |
| `FFUN` | No | No | Function metadata and implementation/executor block IDs. |
| `SCHM` | No | No | Static schema catalog. |
| `JBMX` | No | No | Per-block jump-entry limits. |
| `BPAR` | No | No | Per-block parameter names. |
| `PLIN` | No | No | Panic source-location metadata. |

The section payload schemas for metadata sections retain their existing logical fields where possible, but their v7 payload encodings are explicitly versioned and specified during the writer/loader stages. A v14 section blob must not be copied into v7 merely because its FourCC is the same. In particular, section-local magic/count framing and endian assumptions must be audited before reuse.

`CODE` is the only section allocated as mandatory in this version. Constant-pool and name-binding sections are intentionally not allocated yet; FB7-v5/v6 will introduce their IDs and payload schemas after typed operand and VALUE_ID design is frozen. This avoids reserving identifiers without a finalized contract.

## 5. Alignment and padding

`align_up(x, 8)` is computed with checked arithmetic. The first payload begins at `align_up(directory_end, 8)`. Subsequent payloads are placed in ascending FourCC order, each at `align_up(previous_payload_end, 8)`. Every padding byte is zero. The final section's payload end equals `file_size`; no trailing alignment padding is written.

Writers must calculate all offsets and the final file size before writing the header. They must reject any layout whose final size cannot be represented in the implementation's supported file-I/O range. The format itself uses 64-bit offsets and lengths; implementation limits may be lower but must be explicit and checked.

## 6. Flags and forward compatibility

- `header_flags == 0` for container version 1.
- `section_flags & ~1 == 0`; all currently defined section IDs are emitted with REQUIRED set only for `CODE`.
- Unknown optional sections may be skipped. Their ranges still participate in ordering, overlap, alignment, and file-size validation.
- Unknown required sections are fatal.
- Unknown flag bits are fatal; they are not silently ignored.
- A future semantic change to a known section must use a section-local schema/version field or a new section ID. It must not be inferred from payload length.

## 7. Validation order for loaders

The v7 loader must validate in this order before allocating section-owned objects:

1. Minimum header length, magic, sentinel, format byte, exact header size, header flags, and reserved field.
2. `file_size` equality with the actual input length and configured maximum-file-size policy.
3. `block_count`, `section_count`, and `var_slots` implementation limits.
4. Directory offset and complete directory range using overflow-safe arithmetic.
5. Entry flags, canonical ID order, uniqueness, alignment, nonzero lengths, and section bounds.
6. Non-overlap among header, directory, padding, and all section ranges; zero-padding validation; exact end-of-file rule.
7. Required `CODE` presence and any section-presence dependencies.
8. Section-specific payload parsing, each parser bounded strictly to its directory-provided slice.

Any failure rejects the entire image. No partial `FlatBytecode` object may escape; all allocations made during parsing must be released on failure.

## 8. Compatibility and migration rules

- Format bytes 3–14 continue through the existing legacy loader unchanged.
- Format byte 15 selects the new container parser; it must never be routed through v14 offset interpretation.
- The v14 writer remains the default until the v7 writer is explicitly selected by a later stage.
- During dual-format development, the same source program should be compiled through both writers and exercised through their respective loaders/VM paths.
- No existing functional test is to be rewritten merely to match v7 internals. Behavioral differences are regressions unless the language contract is deliberately changed and separately approved.
- FB7-v2 does not define instruction operand encodings, constant representation, VALUE_ID semantics, or runtime ownership. Those remain the scope of later stages.

## 9. Implementation decisions for subsequent stages

| Stage | Work |
|---|---|
| FB7-v3 | Add a v7 writer path that emits this exact header and directory; keep the v14 writer byte-for-byte unchanged. Initially emit a minimal valid `CODE` payload/container only for format-level tests. |
| FB7-v4 | Add a v7 loader path that validates the container and exposes bounded section slices; keep v14 loading unchanged. |
| FB7-v5 | Specify and implement the `CODE` payload's block table, typed instruction records, operand vectors, and constant pool. |
| FB7-v6 | Add immutable VALUE_ID and name-binding semantics, including rebinding and alias lifetime behavior. |
| FB7-v7 | Run existing functional tests unchanged on both formats, resolve behavioral mismatches in implementation, and complete portability/malformed-input audits. |

## 10. FB7-v2 completion checklist

- [x] Define a fixed v7 header with explicit size, flags, counts, 64-bit directory/file offsets, and reserved bytes.
- [x] Define a fixed-size section directory and canonical ordering.
- [x] Define FourCC IDs and mandatory/optional behavior.
- [x] Define 8-byte alignment, zero padding, non-overlap, and exact file-size rules.
- [x] Define unknown-section and unknown-flag behavior.
- [x] Define a safe loader validation order.
- [x] Preserve v14 as an independent legacy path; do not modify executable code or tests in this specification stage.
