# FB7-v1 — Baseline Inventory and Compatibility Contract

**Status:** completed; documentation-only stage.  
**Base:** `flatL-FGD39-v8.zip` (FGD39-v8 validated by the user in Termux).  
**Work line:** isolated feature branch created from `main`; this stage does not merge or modify `main`.  
**Scope:** establish the audited FB baseline and migration contract before changing the emitted image or VM loader.

## 1. Naming and versioning

The project-level target is called **FB v7**. The current on-disk format byte in this source tree is `FLAT_FB_FORMAT_VERSION == 14` (`include/fb_format.h`). These are different numbering schemes and must not be conflated.

The first implementation stage that changes the on-disk image must explicitly reserve the next on-disk format byte (`15`) for the new FB v7 image, unless a later compatibility audit finds an existing allocation. No code in FB7-v1 changes that byte or emits a new image.

The existing format v3–v14 reader and writer behavior is the compatibility baseline. FB v7 must be introduced as a parallel path, not by reinterpreting v14 payloads.

## 2. Audited current image layout

The current header starts with:

| Offset | Width | Meaning |
|---:|---:|---|
| 0 | 4 | `FLAT` magic |
| 4 | 1 | versioned-format sentinel (`0xff`) |
| 5 | 1 | on-disk format version (currently 14) |
| 6 | 2 | block count, little-endian |
| 8 | 4 | legacy native section offset |
| 12 | 4 | variable-slot upper bound |
| 16 | 4 | block-label section offset |
| 20 | 4 | FNUN offset (v4+) |
| 24 | 4 | FFUN offset (v5+) |
| 28 | 4 | SCHM offset (v6+) |
| 32 | 4 | JBMX offset (v11+) |
| 36 | 4 | PLIN offset (v13+); header size 40 |

For v14, BPAR follows the fixed-size JBMX section. The current layout is offset-driven and has no general section directory. Existing loader version gates and the v14 JBMX/BPAR relationship are implemented in `src/common/fb_format.c`.

Current optional/static metadata sections audited in the loader/writer:

- `BLBL`: block labels;
- `FNUN`: native declarations scoped to source units and block-to-unit mapping;
- `FFUN`: function metadata and implementation/executor block IDs;
- `SCHM`: schema catalog;
- `JBMX`: per-block jump-entry limits;
- `BPAR`: block parameter names;
- `PLIN`: panic source locations;
- legacy native declarations where applicable.

The code stream is currently a sequence of framed instructions. The opcode and payload definitions are in `include/flat.h`; the writer is in `src/common/compile.c`, the reader/loader is in `src/common/fb_format.c`, VM dispatch is in `src/common/vm.c`, and disassembly is in `src/common/flat_disasm.c`.

## 3. Current instruction payload families

The existing code stream includes terminal/control instructions (`OK`, `FAIL`, `RETURN`, `NEXT`), text-bearing operations (`ASSIGN`, `GUARD`, `CALL`, `IO`, `FOR`, `FOREACH`, `WHILE`, `DOWHILE`), and already-structured payloads such as block-relative jumps, loop targets, native IDs, and function-table indexes.

Important current payload details confirmed in `include/flat.h` and `compile.c`:

- `OP_ASSIGN` and `OP_GUARD` carry text payloads (guard also carries a handler offset).
- `OP_NATIVE` carries a native ID, inner argument text, output binding, line modifier, and optional handler offset.
- `OP_CALL` and `OP_CALL_BLOCK` carry target/binding information.
- `OP_CALL_FUNCTION` carries a function-table index and call metadata.
- loop instructions carry a mixture of target offsets and textual condition/loop data.
- panic, free/freeze, and terminal operations have compact payloads or no payload.

This inventory is descriptive, not a new binary contract. Exact byte framing and all boundary constraints must be specified from the implementation before a replacement CODE section is frozen.

## 4. Architectural contract carried forward

The approved FGD37 direction B and completed FGD39 work remain binding:

1. FGIR is the structured source of truth for dense instructions. `FgirInstr.text` is diagnostic/compatibility data, not a required input to structural compilation.
2. Dense catalogs are scoped to their source unit. Linking must preserve unit ownership and resolve local indexes in the owning unit.
3. FB v7 stores static program data and references; it must not duplicate dynamic value semantics already owned by `flvm`.
4. Runtime construction, validation, ownership, COW, reference counting, and list shape metadata remain in `flvm`.
5. Numeric constants must preserve exact FlatL numeric subtype and value. Do not normalize all numerics through `double`.
6. Schema definitions are static contracts. Runtime objects/lists and their effective shape remain dynamic runtime values.
7. Values in the target bytecode use immutable `VALUE_ID`s. Names map to current values; rebinding a name must not mutate an older value identity.
8. The VM remains responsible for language semantics. The compiler/format may encode operands and references but must not create a parallel value or conversion subsystem.

## 5. Compatibility and rollout contract

- Keep the v14 loader path intact while FB v7 is developed.
- Add FB v7 as a separately versioned reader/writer path. Do not make a v14 image appear to be FB v7 by changing only the version byte.
- During migration, compile the same source to both v14 and FB v7 where feasible, then compare observable behavior using the existing functional suites.
- Existing functional tests are the behavioral baseline and must initially run unchanged. Do not add assertions for exact internal FGIR dumps or byte layouts as substitutes for behavioral coverage.
- Do not remove v14 support until the user explicitly approves a later compatibility/removal stage.
- Keep unrelated FlatL modules and the `main` branch untouched. All work remains on the isolated FB7 feature branch.

## 6. Non-goals for FB7-v1

- No changes to `FLAT_FB_FORMAT_VERSION`, the v14 writer, the v14 loader, opcode payloads, VM dispatch, or runtime semantics.
- No change to LMDB durability, `noSync`, or DBLM autocommit behavior.
- No broad benchmark or performance optimization. Correctness and format safety precede performance.
- No modifications to existing functional tests.

## 7. Next stages

| Stage | Objective | Required exit condition |
|---|---|---|
| **FB7-v2** | Specify the exact v7 header, section directory, section IDs, alignment, lengths, bounds, and reserved-field rules | Independently reviewable binary specification with no ambiguous offsets |
| **FB7-v3** | Implement v7 writer alongside v14 writer | v14 output remains byte-for-byte unchanged; v7 writer validates its own section layout |
| **FB7-v4** | Implement v7 loader alongside v14 loader | malformed/truncated/overlapping sections rejected safely; v14 still loads |
| **FB7-v6** | Add typed CODE operands and constant pool | dense instructions no longer need source-like payload strings in v7 |
| **FB7-v7** | Add VALUE_ID and name-binding runtime model | rebinding, aliasing, ownership, and lifetime semantics match existing behavior |
| **FB7-v8** | Define CODE v2 VALUE_DEF/VALUE_USE and name-binding records | CODE v1 remains strict; CODE v2 rejects malformed definitions/references |
| **FB7-v9** | Validate CODE v2 name-binding lifecycle in serialized instruction order | rebinding is accepted; unbinding a non-active name is rejected; no CFG claims without CFG metadata |
| **FB7-v10** | Experimental CODE v3 CFG metadata | withdrawn in FB7-v11 because its generic BRANCH/terminator model was not derived from FlatL semantics |
| **FB7-v11** | Add `FLAT_FB_VERSION` environment selection while preserving FB6 as the default | unset/6 uses the legacy compiler path; 7 fails explicitly until FlatL-to-FB7 code generation and VM loading are integrated; invalid values are rejected |

The order may be adjusted only when code inspection exposes a dependency; each change must remain isolated and deliver a full archive plus an incremental patch.

## 8. FB7-v1 completion checklist

- [x] Start from the complete FGD39-v8 archive.
- [x] Record the actual on-disk version number separately from the project FB v7 name.
- [x] Audit the current header, version gates, metadata sections, and opcode families.
- [x] Carry forward the approved FGIR/catalog/value/runtime ownership decisions.
- [x] Define dual-path compatibility and branch isolation as hard constraints.
- [x] Leave executable code, format bytes, and functional tests unchanged.
