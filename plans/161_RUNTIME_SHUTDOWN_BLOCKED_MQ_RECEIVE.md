# 161 — Runtime shutdown: blocked MQ receive

## Goal

Verify that force cancellation wakes a task parked indefinitely in `mq.receive()`
when the runtime is using the native worker pool.

## Coverage

- A FlatL task creates a bounded MQ queue and blocks in `mq.receive()` with no timeout.
- The host waits until the task is observably `FLAT_TASK_WAITING`.
- Runtime-wide `FLAT_RUNTIME_SHUTDOWN_CANCEL` is requested.
- Shutdown must reach `FLAT_RUNTIME_SHUTDOWN_COMPLETE` within a bounded test deadline.
- The task must finish as `FLAT_TASK_CANCELLED`, and its VM result must be
  `FLAT_VM_CANCELLED`.
- Worker threads must join successfully.
- The task's queue reference must be released so the host can explicitly close
  the runtime-owned MQ queue, after which runtime destruction must succeed.

## Ownership clarification

MQ queues are runtime-owned resources, but their lifecycle is explicitly closed
through the MQ close API. Cancellation wakes blocked work and releases task-held
references; it does not silently destroy every queue. The test therefore closes
the queue after the cancelled task has released its reference.

## Test

`test/cases/mq/227_mq_blocked_receive_shutdown`

Run only this case:

```sh
bin/run_tests -v mq[227]
```
