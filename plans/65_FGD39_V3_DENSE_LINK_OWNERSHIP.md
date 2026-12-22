# FGD39-v3 — Dense FGIR linker and ownership audit

## Scope

FGD39-v3 validates that structured dense operands introduced in FGD39-v2 remain
owned by the correct `FgirDenseUnit` when blocks are cloned and when imported
`.fmod` / `.fl` units are appended to a linked program.

No lowering, runtime, FB v6 format, or instruction semantics changes are part
of this stage.

## Existing ownership model

- `FgirInstr.dense_operands[]`, `dense_bind`, `dense_operator`, and their flags
  are inline values. `flat_fgir_block_clone()` copies them with the instruction
  array `memcpy`; there is no per-operand heap ownership.
- `FgirBlock.dense_unit_index` identifies the owning dense catalog.
- `append_dense_units()` deep-copies each catalog table into the output program.
- `remap_dense_unit_indices()` adds the appended unit base to every imported
  block. Operand indices themselves remain unchanged because they are local to
  the owning unit's catalog.
- `append_block()` clones the block and its inline instruction payload. The
  imported block therefore retains the remapped unit index and structured
  operands.

## Regression coverage

`flc_fb_dense#41` links two `.fmod` modules. Both modules deliberately use
`p0` and `s0`, but their `p0` values differ. Calling both exported functions
must return each module's own value. This detects a lost/wrong unit remap,
incorrect catalog sharing, and structured operand corruption during block
cloning.

Existing coverage remains relevant:

- `flc_fb_dense#37`: one `.fmod` with dense catalog.
- `flc_fb_dense#34`: multi-argument `na` and bind.
- `flc_fb_dense#38`: slot-to-slot `as`.
- `flc_fb_dense#28/#29`: `gu` operators.

## Invariants

1. Dense operand indices are never globally rebased; they are scoped to the
   owning block's `dense_unit_index`.
2. Only `dense_unit_index` is rebased when a source unit is appended.
3. Structured operands are value-owned by `FgirInstr`; cloning copies them
   without allocation or aliasing.
4. Dense catalog strings are deep-copied; source and linked program catalogs
   have independent storage.
5. No FB v6 bytes, lowering, or runtime behavior is changed.

## Validation status in the build environment

- `make flc -j2`: PASS.
- `bin/flc -o /tmp/fgd39v3-test/out.fb test/cases/flc_fb_dense/041_fb_dense_multi_fmod_unit_catalog/program.fl`: PASS.
- `make flvm` did not finish within the available build window; runtime execution and the full suite remain to be confirmed in Termux.

Termux validation command after extracting this stage:

```sh
make flc -j2
make flvm
bin/run_tests flc_fb_dense -v -o
```
