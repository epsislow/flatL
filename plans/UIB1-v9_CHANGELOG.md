# UIB1-v9 changelog — UDE input-ready notification adapter

## Added

- Per-session coalesced input notification state in `FlatUibashTerm`.
- `flat_uibash_input_notification_begin()`, `flat_uibash_input_notification_finish()`
  and `flat_uibash_input_notification_abort()`.
- `flat_uibash_event_publish_input_ready()` publishes one numeric ready marker
  through the existing FlatRuntime Event Broker as `uibash` / `input`.
- `flat_uibash_event_input_consumer_finish()` atomically keeps draining while
  keys remain, or clears the notification edge when the FIFO is empty.
- UIBASH test #10 covers broker publication, burst coalescing, input arriving
  during consumer draining, and a subsequent fresh notification.

## Correctness details

- Core notification transitions are serialized with the runtime scheduler mutex.
- The Event Broker remains the only event-delivery mechanism.
- Key payloads remain in the per-session FIFO; the UDE event is only a wake-up
  marker, preventing a task/event allocation per key.
- A failed publication clears the pending edge so a later poll/feed cycle can
  retry. A missing subscriber is a non-error result.
- Session records are now fully zero-initialized when allocated/reused after
  array growth/compaction, including all input and notification state.

## Not included

- No changes to `bin/run_tests`.
- No public `uibash.on()` or key-pop API.
- No persistent input-consumer task or poller task wiring yet.
- No changes to terminal polling, key decoding, terminal output, redraw, or widgets.
