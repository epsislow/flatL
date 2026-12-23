# FB7-v31 – PANIC & Handler Integration

## Scope

- Add FB7 CODE lowering for explicit PANIC (`FGIR_RAISE_PANIC`) with an optional block-scoped handler target.
- Add FB7 lowering/adaptation for `panicReset()`, `panicReason() -> name`, and `panicLoc() -> name`.
- Preserve the existing FLVM panic and recovery implementation by adapting semantic FB7 opcodes to legacy `OP_PANIC`, `OP_PANIC_RESET`, `OP_PANIC_REASON`, and `OP_PANIC_LOC`.
- Preserve panic source locations in PLIN for panic-capable call, jump, loop, and explicit panic instructions so existing caller-scope `.any` resolution can use the call stack.

## Files changed

- `src/common/compile.c`
- `src/common/fb_format.c`

## Local validation

- `make flc -j2` – passed.
- `make flvm-minimal -j2` – passed.
- `make run_tests -j2` – passed.
- FB7 `e2e[006] flc_fb_dense panic guard_sugar` – 59/59 passed.
- FB6 `e2e[006] flc_fb_dense panic guard_sugar` – 59/59 passed.

## Notes

- No changes to FLVM panic recovery semantics or task/sync runtime behavior.
- `jump_block_max[005]` was investigated separately; it currently does not terminate under FB7 with its test command and is not included in the v31 validation claim. It remains a separate follow-up, not silently counted as passing.
- Awaiting user Termux validation.
