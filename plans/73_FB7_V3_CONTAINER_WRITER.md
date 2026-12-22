# FB7-v3 — Container Writer

**Status:** implementation stage completed; compiler output remains v14 by default.  
**Base:** `flatL-FB7-v2.zip`.  
**Target:** the FB7-v2 container v1 contract (format byte 15).  
**Compatibility:** no change to the legacy v14 writer, header layout, or default compiler output.

## 1. Scope

Implement the independent FB7 container writer API. It writes the fixed 40-byte header, canonical 24-byte section directory, aligned payloads, and zero padding. It does not yet serialize the internal CODE instruction stream or select FB7 from the normal compiler path; those are later stages after CODE schema is specified.

## 2. Public API

`flat_fb_v7_write_container(FILE *f, uint16_t block_count, uint32_t var_slots, const FlatFbV7Section *sections, uint16_t section_count)`

`FlatFbV7Section` carries a four-byte section ID, flags, a borrowed payload pointer, and a 64-bit length. The caller retains ownership of payload memory.

## 3. Writer behavior

- Emits magic `FLAT`, sentinel `0xff`, format byte `15`, header size `40`, zero header flags/reserved field, block/section counts, `var_slots`, directory offset `40`, and exact final file size.
- Emits entries sorted by unsigned FourCC byte order, regardless of caller order.
- Emits all offsets/lengths as explicit little-endian 64-bit values and flags as little-endian 32-bit values.
- Aligns every section payload to 8 bytes and writes zero padding.
- Writes no trailing alignment padding after the final section.
- Requires exactly one nonempty `CODE` section with REQUIRED flag set.
- Enforces optional flags for currently-known metadata sections; permits unknown optional FourCCs and rejects unknown required sections.
- Rejects duplicate IDs, invalid flags/IDs, missing payload pointers, zero-length sections, invalid counts, excessive `var_slots`, and arithmetic/implementation-size overflow before emitting bytes.
- Requires a fresh seekable stream positioned at offset zero. The caller opens/truncates the output file.

## 4. Compatibility

- `FLAT_FB_FORMAT_VERSION` remains `14`.
- Existing v14 writer functions and `flat_fb_write_min_ok()` are unchanged.
- The compiler still emits v14 by default.
- The v7 writer is a separate API in `src/common/fb_v7_writer.c`.

## 5. Validation

- `make flc -j2`: passed.
- `make mkfb`: passed.
- `make fbdump`: passed.
- `make test-fb7-writer`: passed. The dedicated writer smoke test is compiled with the project C flags and passed checks for header fields, directory ordering, offsets, alignment, zero padding, exact file size, CODE-only output, duplicate rejection, missing CODE rejection, empty payload rejection, and unknown required section rejection.
- `make flvm` was attempted but exceeded the available command execution window; it was not counted as passed. Runtime code and legacy loader were not changed by this stage.

## 6. Next

FB7-v4 implements the v7 container loader and strict validation of header, directory, section ranges, padding, and required/unknown section rules. The v14 loader remains a separate unchanged path.
