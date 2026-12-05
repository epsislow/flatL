# Native documentation semantic audit — Batch 6

## Scope

Archive 656 continues the source-grounded audit of the runtime-heavy native
modules `task`, `sync`, and `mq`. The review compares the user documentation
with native handlers, runtime bridges, queue state transitions, and the
registered native signatures. It is documentation/API metadata work only; no
runtime behavior is intentionally changed.

## Findings and corrections

### Task event-subscription defaults

`task.spawnFor()` initializes its options to `parallel`, unlimited active
handlers, queue capacity 256, and `error` overflow. An explicitly supplied
options OBJECT uses those same defaults for omitted keys. The legacy
`task.spawnForMode()` and `task.spawnForLimit()` wrappers retain `wait` overflow.
The documentation previously said the new `spawnFor()` form defaulted to
`wait` when its options OBJECT was omitted. Corrected the distinction and made
the compatibility behavior explicit.

`task.result()` copies the diagnostic into an inline STRING capped at
`FLAT_INLINE_STR_MAX` (127 bytes); this output truncation is now documented.

### Sync documentation consistency

Removed a duplicated and slightly inconsistent opening description of the
runtime-local synchronization handles. The API index and detailed primitive
sections remain unchanged in behavior.

### MQ inspection and operation contracts

Expanded the MQ reference with per-function behavior for queue creation,
blocking/nonblocking send and receive, ACK/NACK, inspection, recovery,
statistics, retry/DLQ configuration, and close. Clarified that:

- `getById()` inspects READY, DELAYED, and NO_REPLY messages, but not IN_FLIGHT;
- `getDLQById()` inspects READY messages in a configured DLQ;
- missing or ineligible inspection targets raise the native `*.not-found`
  failure rather than returning NULL;
- `nack(..., false)` permanently discards the owned IN_FLIGHT message, while
  `nack(..., true)` requeues it at the READY head;
- `drop()` only removes READY messages and does not settle deliveries;
- queue capacity includes every retained message state;
- producer send-gate ownership is explicit and task termination does not
  implicitly unlock it.

The MQ event example now registers its subscription before publishing and
passes the queue ID as a bound handler argument. This avoids relying on a
parent-task local variable inside the isolated handler VM.

The native registry signatures for `mq.getById` and `mq.getDLQById` were
corrected to remove the `| null` return annotation, matching the native
handlers, which raise `mq.getById.not-found` / `mq.getDLQById.not-found` when
no eligible payload exists.

## Validation

- `task`: 16/16 PASS.
- `sync`: 36/36 PASS in bounded selections (`sync[1-15]`, `sync[16-31]`,
  and `sync[32-33,176-178]`).
- `mq`: 42/42 PASS.
- `make -j2`: PASS.
- `make docs`: PASS (85 sections).
- ZIP integrity: PASS.

No full repository test run or performance benchmark is part of this batch.
