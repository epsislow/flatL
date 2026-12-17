# Block attributes (`@` directives)

Compile-time metadata may be placed **immediately above** a block header. Most `@call:*` directives are **macros**: `flc` inserts ordinary `call #…` instructions into that block’s FGIR before bytecode emission. The VM runs only the expanded calls.

## Syntax

```text
@call:pre("pattern")  #hookBlock
@call:post("pattern") #hookBlock
@jump:blockMax 0
#ownerBlock
  ...
```

| Form | Meaning |
|------|---------|
| `@call:pre("p") #H` | Before each instruction line in `#ownerBlock` whose text matches `p`, insert `call #H` |
| `@call:post("p") #H` | After each matching line, insert `call #H` |
| `@jump:blockMax N` | Same as `jump:blockMax N` on the block header (per-block jump entry limit) |

- No space after `@` (e.g. `@call:pre`, `@jump:blockMax`).
- `pattern` is a string literal (`'…'` or `"…"`).
- **Match rule:** substring search on the **instruction source text** (after trim), except `OK`, `FAIL`, `return`, and `next` match only when the **whole line** equals the pattern.
- Use the **same spelling** as in source (`kit.readln` when `use native file with kit`).

Hook blocks are normal blocks (`return` / `OK` as usual).

## Scope

- `@` lines apply only to the **next** `#block` header.
- They must not appear between instructions of a block (compile error).
- **Local blocks** (`#:`, `for` / `foreach` / `while` / `loop` bodies) are **separate** FGIR blocks; instructions inside them are **not** scanned for the parent’s `@call` patterns.

## Inspection

```bash
bin/flc --dump-ir program.fl
```

Expanded `call` instructions appear in the owning block with `[CALL] target=#hookBlock`.

## Example

```text
@call:post("io.outln") #onOutLn
#main
  io.outln('a')
  for(2, i, '#:')
    io.outln('inner')
  io.outln('b')
  OK

#onOutLn
  return
```

Only `io.outln('a')` and `io.outln('b')` receive `call #onOutLn` after expansion; the `io.outln` inside the `for` local block is unchanged.

See `test/cases/flc/021_dump_ir_block_attrs` and `test/cases/block_attrs/`.