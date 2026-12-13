# Stage927 — DBLM fully qualified resize event names

## Goal

Make DBLM resize event names self-describing and avoid collisions with generic event names such as `started`, `finished`, and `error`.

## Public contract

Subscribe through the existing DBLM topic/source kind using fully qualified event names:

```flat
startedSub = task.spawnFor(db, 'dblm', 'resize.started', #onResize)
finishedSub = task.spawnFor(db, 'dblm', 'resize.finished', #onResize)
errorSub = task.spawnFor(db, 'dblm', 'resize.error', #onResize)
```

The event payload is unchanged. Its `status` field remains the short value `started`, `finished`, or `error`; event names and payload status are intentionally separate concepts. The remaining fields are `resizeId`, `mode`, `oldMapSize`, `newMapSize`, and `errMsg`.

## Implementation

- Map lifecycle status to `resize.started`, `resize.finished`, or `resize.error` at publication time.
- Keep source kind `dblm` and the existing shared-environment event-source identity.
- Update DBLM documentation, Stage926 design record, Native/FLEditor examples, and regression #129.

## Validation

Focused regression and documentation results are recorded in `plans/04_IMPLEMENTATION_STATUS.md`.
