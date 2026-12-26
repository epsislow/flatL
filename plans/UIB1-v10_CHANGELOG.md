# UIB1-v10 — Nonblocking terminal input pump

## Changes
- Added `flat_uibash_event_poll_input()`: one nonblocking terminal poll, decoder/FIFO feed, ESC timeout advancement, then coalesced UDE `uibash/input` publication.
- The pump uses the existing runtime scheduler mutex only around Core mutation and the existing Event Broker for notification.
- The pump does not create tasks, block waiting for input, or introduce a second event dispatcher. The host/runtime UI I/O loop remains responsible for calling it.
- Added PTY integration test #11 covering raw terminal bytes through decoding, FIFO retrieval, and one UDE notification.

## Public API
No new FlatL `uibash.*` functions in this iteration.

## Validation
Pending.

Validation completed:
- `make flc -j2 uibash=1` — passed.
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0` — passed.
- `make flc -j2 uibash=0 BINDIR=/tmp/uibash-v10-off` — passed.
- `make flvm -j2 uibash=0 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0 BINDIR=/tmp/uibash-v10-off` — passed.
- `bin/run_tests uibash -v -o` — 11/11 passed.
- `make test-uibash-input-pump ...` and the resulting PTY integration executable — passed.
- `git diff --cached --check`, fresh-baseline `git apply --check`, patch application, and ZIP integrity check — passed.
- WASM source registration was inspected; a full Emscripten build was not run.
