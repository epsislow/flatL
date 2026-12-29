# Stage — Runtime limits hardening (post‑1024 migration)

## Status

**Implemented (2026-12-29).** WP1–WP6 livrate: `mod_list` fără VLA pe `inner`, `list.pack` cu motiv panic corect (`list.elems` la depășirea `@list:maxElements`), CSV/`flat_csv_runtime` + liste tipizate/schema pe limite runtime, docs (`LANGUAGE_TYPES.md`, `SPECIFICATION.md`, `natives/list.md`, `natives/csv.md`), teste `list#30`, `csv#45`. Căi CSV rămase cu `FLAT_CSV_MAX_FIELDS` pe stack (ex. `reader_next_cells`, export grid) sunt **documentate** ca excepții legacy — migrare completă în afara acestui stage.

## Goal

1. Toate căile runtime care construiesc sau traversează liste/obiecți la scară mare să respecte **`flat_coll_limit_list_elems`** / **`flat_coll_limit_obj_fields`** (și live caps), nu doar `#define`-uri compile-time (`FLAT_LIST_MAX_ELEMS`, `FLAT_OBJ_MAX_KEYS`).
2. Native **`list.*`** să nu folosească VLA pe stack pentru `ctx->inner`.
3. Erorile **`list.pack`** să raporteze motivul corect (`list.full`, `list.elems`, `list.pack.args`).
4. Documentație clară pentru **`-1`** → plafon efectiv **`INT32_MAX / 4`** (~536M), fără schimbare de comportament.

## Motivation

- Utilizatorii cu `@list:maxElements -1` sau valori mari se așteaptă la același plafon în **CSV**, **liste tipizate** și **schema**, nu la 1024 ascuns în buffer-e stack.
- Apeluri native cu argumente text lungi (`inner` > câțiva KB) + VLA pot provoca **stack overflow** deși lista în sine e mică.
- Mesaje de panic greșite încetinesc debugging-ul.
- PLMT și `LANGUAGE_TYPES.md` menționează deja override-uri; trebuie sincronizat și **semnificația `-1`**.

## Out of scope (acest stage)

- Schimbarea valorii `flat_runtime_limit_resolve(-1)` (rămâne `INT32_MAX / 4`).
- Squash / reorganizare istoric git.
- Eliminarea tuturor constantelor `FLAT_LIST_MAX_ELEMS` din headers (pot rămâne **default** documentat 1024).

## Work packages

### WP1 — `mod_list.c`: `inner` pe heap

**Problemă:** ~13 funcții folosesc `char inner_buf[inner_len + 1]` (VLA). `flat_native_list_pack` folosește deja `malloc`.

**Direcție:**

- Introduce helper reutilizabil (ex. `list_inner_dup(ctx->inner, char **buf_out, size_t *len_out)` sau reutilizare `list_alloc_count` + `memcpy`), simetric **`free`** pe toate căile (`goto out`, early return).
- Funcții afectate (minim): `push`, `get`, `prepend`, `insert`, `remove_at`, `set`, `slice`, `concat`, `sort_rows` (split args), altele cu `inner_buf[inner_len + 1]` în `grep`.
- Plafon opțional: dacă `inner_len` depășește un prag rezonabil pentru native args (ex. aliniat la limite VM line / panic `list.*.args`), documentat în [list.md](../doc_src/natives/list.md) — nu VLA nelimitat.

**Acceptare:** teste `list[22–29]` + smoke manual `L.sort_multi(...)` cu literale; ASan fără stack overflow pe `inner` lung (test nou mic opțional).

### WP2 — `list.pack` panic reasons

**Problemă:** la `done`, dacă `rc != 0` și `*ctx->io_status == FLAT_IO_OK`, se apelează `list_fail(..., "list.pack.args")`, mascând `list.full` / `list.elems` setate mai sus.

**Direcție:**

- Nu suprascrie `panic_detail` / `io_status` dacă deja e `FLAT_IO_ERR` sau `ctx->panic_detail[0] != '\0'`.
- Sau propagă cod distinct: return direct `rc` după `list_fail` cu motivul potrivit în ramurile `flat_list_build` / parse RHS.

**Acceptare:** test care forțează `list.full` sau `list.elems` la `pack` (limită mică `@list:maxElements N` + N+1 args) și verifică **substring panic** în `case.toml` / `expect_stderr` după convenția suitei.

### WP3 — CSV: limite runtime

**Problemă:** `flat_csv_runtime.c` încă definește `FLAT_CSV_MAX_FIELDS` = `FLAT_LIST_MAX_ELEMS` (1024), stack arrays `fields[]`, `FlatValue row_vals[1024]`, verificări `nfields > FLAT_LIST_MAX_ELEMS`; `mod_csv.c` `csv.getCollection` compară cu `FLAT_LIST_MAX_ELEMS`.

**Direcție:**

- Unde există `FlatCollectionPool *coll` / sesiune cu acces la pool: `max_fields = flat_coll_limit_list_elems(coll)` (clamped la `INT32_MAX` / alocare sigură).
- Înlocuire buffer-e fixe mari cu alocare dinamică proporțională cu `max_fields` (sau chunking documentat dacă o funcție nu poate aloca masiv).
- `mod_csv.c`: `flat_coll_limit_list_elems(ctx->coll)` în loc de `FLAT_LIST_MAX_ELEMS`.
- Actualizare [csv.md](../doc_src/natives/csv.md): coloane/rânduri matrice legate de `@list:maxElements`; excepții dacă rămân plafonări separate (ex. writer buffer).

**Acceptare:**

- Test nou: `@list:maxElements -1` sau `2000` + CSV reader/writer sau `getCollection` cu lățime > 1024 (derivat din caz existent `csv#037–044`).
- Regresie: `csv[037-044]`.

### WP4 — Liste tipizate (`flat_list_typed.c`)

**Problemă:** multiple `FlatValue src/items[FLAT_LIST_MAX_ELEMS]` și `len > FLAT_LIST_MAX_ELEMS`.

**Direcție:**

- Parametru `FlatCollectionPool *` unde lipsește; limită `flat_coll_limit_list_elems`.
- Alocare heap pentru transformări care parcurg întreaga listă; eliberare pe toate căile.
- Păstrare comportament pentru programe sub default 1024.

**Acceptare:** suite `types` existentă + test tipizat cu listă > 1024 când `@list:maxElements` permite (dacă există caz potrivit; altfel un `types/NNN_...` nou minimal).

### WP5 — Schema (`flat_schema.c`)

**Problemă:** probe cu `FlatValue items[FLAT_LIST_MAX_ELEMS]` / `len > FLAT_LIST_MAX_ELEMS`.

**Direcție:**

- Folosește `flat_coll_limit_list_elems` pe pool-ul folosit la validare materializare (dacă e disponibil în contextul apelului).
- Sau alloc dinamic bounded de limita runtime.

**Acceptare:** `types[076-077]` + test nou doar dacă un scenariu schema depășește 1024 elemente listă literală în probă.

### WP6 — Documentație `-1` și plafon efectiv

**Fișiere:**

- [LANGUAGE_TYPES.md](../doc_src/LANGUAGE_TYPES.md) §5 — după tabelul `@directives`: explică explicit că **`-1`** este „fără plafon FlatL” dar implementarea folosește **`flat_runtime_limit_resolve` → `INT32_MAX / 4`** (~ **536870911**) pentru elemente/câmpuri/live unde se aplică.
- Opțional o propoziție în [SPECIFICATION.md](../SPECIFICATION.md) §1.1 (PLMT) și [mem.md](../doc_src/natives/mem.md) dacă menționează cap-uri.
- Regenerare / sync [doc_site/js/doc-data.js](../docs/doc_site/js/doc-data.js) dacă pipeline-ul o cere (`make doc` sau ce folosește repo).

**Acceptare:** text review; fără schimbare cod pentru valoarea numerică.

## Phased delivery

| Fază | Conținut | Risc |
|------|-----------|------|
| **A** | WP2 + WP6 | Mic, rapid |
| **B** | WP1 | Mediu, atinge multe native list |
| **C** | WP3 | Mare, CSV surface |
| **D** | WP4 + WP5 | Mediu, typed/schema edge |

Fazele pot fi PR-uri separate; fiecare cu `make` + `run_tests` pe subsetul relevant.

## Test matrix (minimum)

| Suite | ID-uri / note |
|-------|----------------|
| `list` | 22–29, eventual nou `pack` panic |
| `obj` | 025 |
| `csv` | 037–044 + nou >1024 coloane dacă WP3 |
| `types` | 076–077, eventual typed >1024 |
| `json` | 53–57 (sanity după rebuild `flvm`) |

## Fișiere cheie (referință)

| Fișier | Subiect |
|--------|---------|
| `src/lib/mod_list.c` | WP1, WP2 |
| `src/common/flat_csv_runtime.c`, `src/lib/mod_csv.c` | WP3 |
| `src/common/flat_list_typed.c` | WP4 |
| `src/common/flat_schema.c` | WP5 |
| `src/common/flat_runtime_limits.c` | Documentare WP6 (comportament existent) |
| `src/common/value_collection.c` | `flat_coll_limit_*`, defaults |
| `doc_src/LANGUAGE_TYPES.md`, `doc_src/natives/csv.md`, `doc_src/natives/list.md` | Docs |

## Note din review anterior

- **`split_variadic_args`**: fără `p = start` după split (fix literal multi-arg) — deja în `eb8f934a` / `mod_list.c`; nu se regresează la WP1.
- După modificări runtime: rebuild **`flvm`** + plugin-uri (`libflat_list.so`, etc.) înainte de `run_tests`.
- Warning compilare `flat_native_tag_runtime.c` (`ctx->var_names` pointer check) — separat, opțional curățat în alt stage.

## Criteriu de închidere stage

- WP1–WP6 livrate sau explicit amânate cu motiv în acest fișier (secțiune Status).
- Documentația reflectă plafonul `-1` și legătura CSV/typed list cu `@list:maxElements`.
- Niciun test din matricea de mai sus regresat pe CI/local `bin/run_tests`.