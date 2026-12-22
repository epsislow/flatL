# FB7-v4 — Container Loader

**Status:** implementation stage completed; CODE and metadata payloads remain opaque.  
**Base:** `flatL-FB7-v3.zip`.  
**Target:** FB7 container v1, on-disk format byte 15.  
**Compatibility:** formats 3–14 continue through the existing loader path; no legacy reader or writer behavior is changed.

## 1. Scope

Add a standalone parser for the FB7 container header and section directory. The parser returns bounded borrowed slices for each section and owns only the section-view array. The caller retains ownership of the input image and must keep it alive while using the views.

This stage deliberately does not route format 15 through `flat_fb_load_buffer()` or construct `FlatBytecode`: the CODE payload schema is not defined until FB7-v6. The public `flat_fb_v7_parse_container()` API is the format-level loader entry point for this stage. The existing legacy loader remains untouched.

## 2. Validation

The parser validates, in order:

1. Minimum header length, `FLAT` magic, sentinel, format byte 15, exact 40-byte header size, zero header flags, and zero reserved field.
2. Exact declared file size, nonzero block/section counts, and `var_slots <= FLAT_MAX_VARS`.
3. Directory offset exactly 40 and overflow-safe directory-size/range arithmetic.
4. Printable FourCC bytes, zero-only known flag bits, strict ascending FourCC order (which also rejects duplicates), nonzero lengths, 8-byte-aligned offsets, exact canonical payload placement, and in-file ranges.
5. Zero padding between the directory and first section and between payloads.
6. Exactly one required nonempty `CODE` section; known metadata sections must be optional; unknown optional sections are exposed as bounded slices and unknown required sections are rejected.
7. Exact end-of-file at the end of the last section; trailing bytes are rejected.

All offset/length arithmetic is checked before pointer formation. On any failure, the output is zeroed and all temporary allocations are released.

## 3. API and ownership

- `FlatFbV7Container` carries block count, section count, var-slot bound, declared file size, and an owned array of `FlatFbV7SectionView` entries.
- Each view contains FourCC, flags, absolute offset, length, and a borrowed pointer into the caller's input buffer.
- `flat_fb_v7_find_section()` performs a binary search over the canonical FourCC ordering.
- `flat_fb_v7_free_container()` frees the view array and clears the structure; it never frees the input image or section payload bytes.

## 4. Build and tests

- Native `FB_SRC` and `Makefile.wasm` both include `src/common/fb_v7_writer.c` and `src/common/fb_v7_loader.c`; this keeps the parallel container API available to native and WASM builds without changing default format selection.
- Emscripten was not installed in the validation environment, so the WASM build was not run in this stage.
- `make test-fb7-loader` tests successful writer→loader round-trip, bounded section views, section lookup, truncation/extension, header flags/reserved values, directory offset/file size, order, offsets, section flags, length bounds, padding, and unknown optional/required behavior.
- `make test-fb7-container` runs both writer and loader smoke tests.
- `make flc -j2`, `make mkfb`, and `make fbdump` passed. `make flvm` was attempted twice but exceeded the available execution window; it is not counted as passed.

## 5. Next

FB7-v6 specifies and implements the CODE payload: block table, typed instruction records, operand vectors, and constant pool. Only after that schema exists can the general `FlatBytecode` loader dispatch format 15 into VM-ready structures.
