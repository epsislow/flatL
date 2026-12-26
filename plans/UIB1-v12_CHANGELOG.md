# UIB1-v12 — first-class input subscriptions

## Added
- `uibash.on(termId, 'key', #handler, ...)` registers a SERIAL Event Broker
  handler for the session's coalesced `uibash/input` readiness event.
- `uibash.off(subscriptionId)` gracefully unsubscribes using the existing
  task bridge stop operation.
- Terminal sessions retain their own subscription IDs and reject new
  subscriptions once destruction begins.
- `destroyTerm()` cancels the session's subscriptions and waits for active
  handlers through the existing Event Broker `event_wait` continuation before
  freeing the session.
- Added UIBASH test #13 for registration, explicit unsubscribe, and automatic
  cleanup during session destruction.

## Handler contract
- Event Broker payload: numeric readiness marker (not a key code).
- First bound handler argument: `termId`.
- Remaining bound arguments: values passed to `uibash.on()`.
- Handler drains `uibash.nextKey(termId)` and acknowledges with
  `uibash.inputFinish(termId)` until no keys remain.

## Limitations
- Only event name `'key'` is accepted.
- Host/UI code must still call `uibash.pollInput(termId)`.
- No permanently parked consumer task is introduced.
- A handler must not call `destroyTerm()` for its own session; destruction
  waits for that subscription's handlers to settle.

## Validation
- `bin/run_tests uibash -v -o`: 13/13 passed.
- FLC and reduced-dependency FLVM builds passed with `uibash=1`.
- FLC and reduced-dependency FLVM builds passed with `uibash=0`.
- The broader `task` suite did not complete within the validation window; no
  pass result is claimed for that suite.
