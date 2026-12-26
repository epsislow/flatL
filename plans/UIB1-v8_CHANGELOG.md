# UIB1-v8 — Key decoder and input FIFO

## Changes

- Added `include/flat_uibash_input.h` with normalized key codes, modifier flags,
  FIFO capacity and ESC timeout constants, plus internal feed/tick/pop/drop APIs.
- Added `src/lib/uibash_core_internal.h` to share private Core/session layout
  between Core and the input implementation.
- Added `src/lib/uibash_input.c` with incremental ASCII/control decoding,
  fragmented CSI/SS3 recognition, ESC ambiguity timeout, literal fallback for
  unknown/incomplete sequences, and a per-session 256-key FIFO.
- Added `test/cases/uibash/009_key_decoder_fifo/` covering controls, fragmented
  arrows/Delete/Home, standalone ESC timeout, unknown sequence preservation,
  FIFO order, circular wraparound, incomplete-sequence timeout and overflow accounting.
- Registered the input source in native and WASM Makefiles.
- Updated `plans/UIBASH_ROADMAP.md` and the UIBASH test README.

## Behavior and limits

- CR and LF normalize to Enter; Tab and Backspace normalize to named keys.
- Recognized keys: arrows, Home, End and Delete (CSI and SS3 where applicable).
- Unknown escape sequences are not discarded: ESC and their remaining bytes
  enter the FIFO as literal key codes.
- FIFO overflow drops newest keys and increments a retrievable counter.
- Non-ASCII UTF-8 decoding, modified-key CSI normalization, UDE delivery,
  public FlatL key APIs, scheduler integration and widget dispatch are not part
  of this checkpoint.

## Validation

- `bin/run_tests uibash`: 9/9 passed.
- `make flc -j2 uibash=1`: passed.
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0`: passed.
- `bin/run_tests` was not modified.
