# FGD31 — FB Dense direct-FGIR fallback audit

## Purpose

Record the boundary between **direct FB Dense parsers** (FGD32 per-segment
dispatch) and **`expand_segment()` / `flat_fb_dense_expand_line()`** used for
regression equivalence and diagnostics. **Faza B (ian 2026):** `parse.c` no
longer lowers expanded text into FGIR (FGD35); unsupported segments error after
direct dispatch fails.

## Dispatch observed in `src/common/parse.c` (FGD32)

For a source line beginning with `&`:

1. Strip EOL `#.alias` with `flat_line_label_strip_eol()`.
2. Split the remainder into comma **segments** with
   `flat_fb_dense_split_packet()` (quoted commas and nesting respected). Each
   stored segment is prefixed with `&` again for per-segment parsers.
3. For **each segment**, try the direct parser chain in order (same ordering as
   before FGD32, but on one segment, not the whole physical line):
   - `flat_fb_dense_parse_func_call_line()` → `FGIR_FUNC_CALL`
   - `flat_fb_dense_parse_terminal_line()` → terminale
   - `flat_fb_dense_parse_assign_line()` → `FGIR_ASSIGN`
   - `flat_fb_dense_parse_guard_line()` → `FGIR_GUARD`
   - `flat_fb_dense_parse_call_block_line()` → `FGIR_CALL_BLOCK`
   - `flat_fb_dense_parse_call_line()` → `FGIR_CALL`
   - `flat_fb_dense_parse_lifecycle_line()` → `FGIR_FREE` / `FGIR_FREEZE`
   - `flat_fb_dense_parse_panic_line()` → panic family
   - `flat_fb_dense_parse_loop_line()` → loop family
   - `flat_fb_dense_parse_jump_line()` → `FGIR_JUMP`
   - `flat_fb_dense_parse_native_line()` → `FGIR_IO` / `FGIR_ASSIGN`
4. If no direct parser accepts the segment, **`flat_fb_dense_expand_line()` is
   consulted only for diagnostics** (FGD35): expansion failure keeps the expand
   error (`unknown dense op2`, etc.); expansion success yields
   `unsupported dense segment (missing direct parser)` — a gap to close in the
   matrix below.

Mixed opcode families on **one physical line** are therefore handled by
per-segment direct dispatch, not by requiring a single parser to own the full
packet. Regression: `flc#059`.

The EOL alias attaches to the **last instruction** emitted for the packet (final
segment). `FGIR_FUNC_CALL_VM` remains a downstream lowering decision; see
`plans/62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md`.

## What still uses `expand_segment()`

| Location | Role |
|----------|------|
| **`parse.c`** | **Nu** mai append FGIR din expand (FGD35). |
| **Direct parsers** (`as`, `na`, `gu`, `jp`, loops) | Umplu `FgirInstr.text` prin `dense_emit_direct_op2()` (fără `expand_segment`). |
| **`expand_segment()`** | Rămâne doar pentru `flat_fb_dense_expand_line()` (regresie / diagnostic). |
| **`flat_fb_dense_expand_line()`** | Echivalență text / teste / mesaj de eroare când direct returnează 0. |

**Mix pe virgulă:** rezolvat prin FGD32 (fiecare segment trebuie să aibă parser
direct); `flc#059` + liniile `*, ok` din 045–052 etc.

## Compatibility matrix (Faza B — living document)

Legend:

- **Parse direct:** segment acceptat de lanțul FGD32 fără expand în `parse.c`.
- **Text via expand:** parserul direct apelează `expand_segment()` pentru `ins->text`.
- **Structural IR:** câmpuri `FgirInstr` suficiente pentru compile fără re-parse (țintă v1b).
- **Fallback parse:** eliminat (FGD35).

| op2 | Exemplu | Parse direct | Text via expand | Structural IR | Test flc |
|-----|---------|--------------|-----------------|---------------|----------|
| `ok` `fl` `nx` `rt` | `&ok` | da | nu (text fix) | parțial (doar `kind`) | 038 |
| `as` | `&as s0 p0` | da | via `dense_emit_direct_op2` | nu | 039, 059 |
| `na` | `&na n0 p0`, `-> sN` | da | via `dense_emit_direct_op2` | nu | 035, 040, 041, 059 |
| `gu` | `&gu s0 == p0` | da | via `dense_emit_direct_op2` | nu | 042, 059 |
| `jp` | `&jp #blk` | da | via `dense_emit_direct_op2` | nu (metadata prin extras) | 043 |
| `ca` | `&ca #blk` | da (inline text) | da (expand aliniat) | nu | 044 |
| `cb` | `&cb s0 -> s1` | da (inline text) | expand pentru alte căi | nu | 048 |
| `fr` `fz` | `&fr s0` | da (inline text) | da în expand | nu | 045 |
| `pn` `px` `pr` `pl` | `&pr s0, pl s1, px` | da | da în expand | nu | 046, 047 |
| `lp` `wh` `dw` `fe` `fo` | `&fe p0 s1 #b` | da + `parse_*_extras` | via `dense_emit_direct_op2` | parțial (metadata din text) | 049–051 |
| `fc` | `&fc d0 s0 -> s1` | da (structural) | nu (text = segment dens) | parțial (`func_*`) | 052–054 |
| mix virgulă | `as,gu,na,ok` | da (per segment) | n/a | — | 059, 060 |
| necunoscut | `&fb` | eroare | eroare `unknown op2` | — | 037 |
| EOL `#.alias` | pe pachet | da | — | — | 055–058 |

### Criterii rămase (înainte de v1b compile)

1. ~~**Scoate `expand_segment()` din parserele directe**~~ — făcut (FGD36): `dense_emit_direct_op2` pentru `as`/`na`/`gu`/`jp`/loops; `expand_segment` doar în `expand_line`.
2. **`V1-equiv-tests`:** `expand_line` vs direct → același FGIR / `.fb`.
3. **Forme acceptate doar de expand** (dacă apar): fie parser direct nou, fie eroare — nu reintroduce fallback în `parse.c`.

Comparație la echivalență: `kind`, `text`, câmpuri metadata, `line_label`, T0/run.

## Explicit non-goals

- Matricea **nu** intră în `compile.c` sau în cod de runtime; rămâne aici.
- FGD35 nu schimbă gramatica sursă, T0, VM sau semantica op2 — doar elimină
  re-parse-ul expand → FGIR din `parse.c`.
