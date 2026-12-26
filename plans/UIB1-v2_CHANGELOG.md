# UIB1-v2 — Change log

**Baseline:** UIB1-v1.zip
**Scope:** optional module registration and a minimal host-neutral Core/session registry.

## Changes

- Added the `uibash` build switch (`uibash=1` by default, `uibash=0` disabled) to native and WASM build configurations.
- Registered `uibash` in native module discovery and in the compiler's optional-module allowlist, only when enabled.
- Added `FlatUibashCore` internal API in `include/flat_uibash_core.h` and `src/lib/uibash_core.c`.
- Session IDs are positive, monotonically increasing, and never reused within one Core. Destroying an unknown or already-destroyed ID fails without changing state.
- Added three focused tests in `test/cases/uibash/`: Core session lifecycle, disabled module registration, and FlatL native-module import recognition.
- Updated `test/cases/uibash/README.md` and the UIBASH roadmap.

## Explicit limits

- No public FlatL `uibash.*` functions yet; the Core API is internal C infrastructure at this stage.
- No terminal file-descriptor ownership, raw mode, input polling, key decoding, output, redraw, widgets or xterm.js bridge changes.
- Core object access is serialized by its owner; internal locking is intentionally absent.

## Validation

- `make flc -j2` — passed.
- `bin/run_tests uibash -v -o` — **3/3 passed**.
- `bin/flc --mods` — lists `uibash` in the enabled build.
- `make BINDIR=/tmp/uibash-off-bin flc uibash=0 -j2` — passed.
- Disabled FLC `--mods` output omits `uibash`; compiling a program containing `use native uibash` is rejected as an unknown module — both checks passed.
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0` — passed; `bin/flvm --mods` lists `uibash`.
- WASM Makefile dry-run: `uibash=1` includes `src/lib/uibash_core.c`; `uibash=0` omits it and passes `-DFLAT_WITH_UIBASH=0`.
- A full default `make flvm -j2` was attempted twice but exceeded the available command execution window during compilation without producing a compiler diagnostic. The reduced-dependency VM build above validates UIBASH integration; the full default VM build remains unverified here.
