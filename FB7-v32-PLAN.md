# FB7-v32 — Implicit #main Completion Before Handler Blocks

## Problem

An unterminated `#main` block could fall through into the next serialized block. When that next block was a parser-generated local `#or` handler, a true GUARD correctly skipped the handler but normal completion of `#main` then entered it sequentially. The observable result was that the local handler ran even though its GUARD was true.

The minimal reproducer is:

```flat
#main
  sel = 1
  sel == 1
    sel = 2
    io.outln(sel)
  io.outln(sel)
```

Expected output: `1`. Before this stage, both FB6 and FB7 emitted `1` followed by `2` because no explicit terminal separated `#main` from the generated handler block.

## Change

- Treat the implicit end of `#main` as successful program completion when other blocks follow it in the serialized instruction stream.
- Reuse the existing `OK` / `OP_OK` behavior; do not introduce a new branch, join, or GUARD semantic.
- Preserve explicitly terminated `#main` blocks unchanged.
- Apply the same rule to the legacy FB6 compiler path and the FB7 CODE lowering path so both formats agree.
- Keep ordinary and `#or` block transfer semantics unchanged. In particular, a false GUARD still transfers directly to its handler; no automatic join back to the owner block is added.

## Regression coverage

`test/fb7/guard_semantics_smoke.sh` covers:

- the exact true-local-GUARD reproducer without an explicit `OK`;
- false GUARD transfer into a local `#or` handler;
- nested local GUARDs implementing IF / ELSEIF / ELSE;
- named `#or` handlers implementing the same decision chain;
- FB6 / FB7 output parity for all cases.

The script is part of `make test-fb7-exec` and can also be run independently through `make test-fb7-guard-semantics`.

## Validation performed in the Linux build container

- `make flc -j2` — passed.
- `test/fb7/guard_semantics_smoke.sh` — passed for FB6 and FB7.
- `test/fb7/executable_terminal_smoke.sh` — passed, including existing GUARD/null and implicit-end regressions.
- Exact no-`OK` reproducer — output `1` under both FB6 and FB7.

Termux validation remains pending.
