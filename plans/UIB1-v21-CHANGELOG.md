# UIB1-v21 changelog

- Added `uibash.on(termId, 'draw', #handler, ...)` for one SERIAL draw callback per terminal.
- Draw handlers execute as ordinary FlatL event tasks, outside the scheduler lock.
- A redraw frame remains claimed until its draw event delivery settles; only then do native render operations execute and buffered output flush.
- Input polling remains independent, and invalidations produced during drawing remain dirty for a subsequent frame.
- Extended subscription regression coverage and documented the handler argument order `(generation, termId, ...)`.
