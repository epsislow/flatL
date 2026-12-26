# UIB1-v11 changelog

## Public input bridge

Added three public `uibash` operations:

- `uibash.pollInput(termId)` performs one nonblocking terminal poll, feeds the
  decoder/FIFO and publishes a coalesced UDE input-ready edge. Returns the
  terminal event bitmask: `1` data, `2` resize, `4` EOF.
- `uibash.nextKey(termId)` pops one normalized key code, or returns `null` if
  no decoded key is queued.
- `uibash.inputFinish(termId)` acknowledges the current input-ready edge and
  reports whether more keys remain. It is intended for the registered input
  event handler after it has attempted to drain the FIFO.

The existing `task.spawnForMode(..., 'serial', ...)` API is the supported
subscription mechanism for this stage. It serializes input handlers per
subscription. No per-key tasks, parallel scheduler, or persistent parked task
were added.

## Validation

- `make flc -j2 uibash=1`: PASS
- Reduced-dependency `make flvm -j2 uibash=1 ...`: PASS
- `bin/run_tests uibash -v -o`: 12/12 PASS
- `make flc` and reduced-dependency `make flvm` with `uibash=0`: PASS
- Existing PTY input pump and UDE edge tests remain green.
- `bin/run_tests` was not modified.

## Deliberate limitations

- The application/host still owns the cadence for calling `pollInput()`.
- `uibash.on()` is not yet provided; callers use `task.spawnForMode` directly.
- SERIAL dispatch is one active event handler at a time, not one persistent
  task that remains parked between bursts.
- The consumer must call `inputFinish()` after draining; when it returns true,
  it must continue draining before returning from the event handler.
