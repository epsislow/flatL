# FB7-v11 — Environment-Based Format Selection

**Base:** complete, user-validated `flatL-FB7-v10.zip`.
**Scope:** introduce `FLAT_FB_VERSION` as a runtime environment selector for the compiler without changing the existing default output.

## 1. Selector contract

- If `FLAT_FB_VERSION` is unset, select FB6 (the existing legacy compiler path).
- `FLAT_FB_VERSION=6` explicitly selects the same legacy path.
- `FLAT_FB_VERSION=7` is recognized but fails with a clear diagnostic until FlatL-to-FB7 code generation and `flvm` loading/execution are integrated. It must not silently emit FB6 while claiming FB7.
- Any other value, including an empty value, is rejected.
- Selection is read when `flat_compile_fgir()` is called, so the same binaries can be tested under both settings without recompilation.

The existing legacy on-disk format byte remains `FLAT_FB_FORMAT_VERSION` (14). The project-level FB6/FB7 selector is not the same thing as that byte. The FB7 container currently uses outer format byte 15, but no compiler output or VM execution path is enabled by this stage.

## 2. Scope correction: withdraw generic CFG v3

The previous experimental CODE v3 metadata introduced a generic `BRANCH` terminator and generic successor contract. This is withdrawn: FlatL's existing `guard` semantics must be analyzed from the existing `flvm`, documentation, and functional tests before any control-flow metadata is designed. The CODE v3 CFG codec and its smoke test are removed. CODE v1 and CODE v2 remain unchanged.

No `BRANCH`, `IF/ELSE`, or `PHI` construct is introduced by this stage.

## 3. Validation

`make test-fb7-version` checks:

- unset selector and explicit FB6 produce byte-identical legacy output;
- the legacy output still carries the existing format byte 14;
- FB7 selection fails explicitly and does not leave an output file;
- invalid selector values fail explicitly and do not leave an output file.

`make test-fb7-container` includes the version-selector check alongside the existing standalone FB7 codec/container tests.

## 4. Explicit non-goals

- No FB7 code generation from `FgirProgram` yet.
- No FB7 dispatch or execution in `flvm` yet.
- No changes to legacy FB6 bytecode, runtime semantics, or existing functional tests.
- No CFG inference or control-flow schema until FlatL's actual instructions and `guard` behavior have been inspected.
