# Stage 1053 — DBLM `*Val` API (`jsonFormat: 1`)

## Goal

Expose `dblm.setVal`, `dblm.getVal`, `dblm.setPathVal`, and `dblm.getPathVal` so application code can read and write FLJ1 without JSON text round-trips. Format 0 behavior and the text APIs remain unchanged.

## Scope

- Native registry + dispatch (`include/flat_native.h`, `native_registry.c`, `native_dispatch.c`, `mod_dblm.c`).
- Runtime write path `flat_dblm_set_flj1` in `flat_dblm_runtime.c` (FLJ1 bytes + journal text for index rebuild).
- Panic reasons: `*.jsonFormat`, `getVal.missing_key`, `getPathVal.missing_key`, `getPathVal.missing_path`.
- Tests: `test/cases/dblm/243_format1_val_api`, `244_format1_val_missing`.
- Docs: `doc_src/natives/dblm.md`.

## Out of scope

- Benchmark suite between Faza 1 and Faza 2 (KV get/set without index not representative).
- Aligning text `getPath` missing-key/path behavior with panic (Faza 3 / cases #227/#228).

## Validation

```bash
make -j$(nproc)
bin/run_tests -t dblm
```

Expected: 234/234 DBLM cases pass (includes #243, #244).