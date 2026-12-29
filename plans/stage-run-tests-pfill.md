# Stage — `run_tests` paralel hibrid (`--pfill` / `-f`)

## Status

**Implementat (2026-12-29).** `-f` / `--pfill` cu `-pN`, dispecer în `parallel.c`. Extinde **`-pN`** din [`stage-run-tests-parallel.md`](./stage-run-tests-parallel.md): același **număr de workeri** (`-p2`…`-p16`), cu un **flag boolean** care schimbă modul dispecerului.

**Notă nomenclatură:** litera **`-P`** (majuscul) rămâne **rezervată** pentru alt feature.

## CLI (decizie produs)

| Flag | Rol |
|------|-----|
| **`-pN`** | Numărul de procese worker (**N** = 2…16). **Obligatoriu** pentru orice run paralel. |
| **`--pfill`** sau **`-f`** | **Fără argument.** Activează modul **fill** (suite-first + furare cazuri nealocate). Fără acest flag, **`-pN`** rămâne comportamentul actual (**doar suite**). |

Exemple:

```bash
bin/run_tests -v -p5 -x dbmar_mysql dbmar_mariadb -s          # paralel suite (ca acum)
bin/run_tests -v -p5 -x dbmar_mysql dbmar_mariadb -s --pfill  # paralel fill, aceiași 5 workeri
bin/run_tests flvm -p4 --pfill                                   # o suită mare, fill permis (≥2 cazuri)
```

Header run (sugestie): `Running parallel (-p5):` fără fill; `Running parallel fill (-p5):` cu **`--pfill`**.

**Nu** există **`-pfill5`** sau **`-f5`** pentru număr — workerii vin mereu din **`-pN`**.

## Goal

Accelera rularea când workerii își epuizează **coada globală de suite**, dar alți colegi încă lucrează la suite mari: workerii liberi preiau **cazuri individuale neîncepute** din suite active, fără să atingă cazurile deja începute de owner-ul suitei.

## Motivation

- `-p` cere **≥ 2 suite**; `bin/run_tests flvm -p4` este invalid, deși `flvm` are sute de cazuri.
- La un run larg, spre final rămân adesea **1–2 suite uriașe** pe câte un slot; ceilalți workeri stau inactivi.
- Un pool global plat de cazuri de la start amestecă mult suite și crește contention pe `make` / `test-obj`; **pfill** păstrează **prioritatea suite-first** și activează furatul **târziu**.

## Relație cu exclude

| Combinație | Comportament |
|------------|----------------|
| **`-pN`** (fără fill) | Paralel **suite** (implementat): ≥ **2 suite** în selecție. |
| **`-pN` + `--pfill`** | Paralel **fill** (acest plan): ≥ **2 cazuri** în selecție (o singură suită OK). |
| **`-x` / include** | Aceeași selecție ca la run serial (`run_tests_case_selected`). |

**`--pfill` / `-f` fără `-pN`:** eroare („`-pfill` requires `-p2`…`-p16`”).

**Mutual exclusive cu `-o` / `--outlive`** (ca `-p`).

Filtrele **include** (înainte de `-x`) și **exclude** definesc setul de cazuri; cozile per suită conțin doar id-urile selectate (ordine discover: `suite`, apoi `id`).

## Arhitectură

### Procese

| Rol | Responsabilitate |
|-----|------------------|
| **Părinte** | Parse argv, discover + filtre, spawn **W** copii, **dispecer unic**: coadă globală de suite neluate; per suită activă, evidență cazuri **nealocate** / **în curs** / **terminate**; claim-uri; singur writer stdout; agregare Passed/Failed; footer. |
| **Copil** | Loop: (1) dacă deține o suită „în curs” → `claim_next(S)` din suita respectivă → rulează un caz → evenimente; (2) dacă nu mai are suită și coada globală e goală → `claim_steal()` → rulează un caz furat; (3) dacă primește suită nouă din coada globală → devine owner pentru **S** și continuă cu (1). |

### Faze (comportament utilizator)

1. **Suite-first:** la start, workerii iau suite din coada globală (ca `-p`), fiecare suite o singură dată (un owner activ per suită).
2. **Serial preferat pe owner:** owner-ul suitei **S** rulează cazurile din **S** în ordinea id-urilor selectate, câte unul, cerând fiecare id de la părinte (`claim_next(S)` = cel mai mic id **nealocat** din **S**).
3. **Furare:** când un worker **nu mai are suită** în coada globală **și** mai există cazuri nealocate în orice suită încă activă, workerul apelează `claim_steal()`; părintele îi dă un `(suite, id)` nealocat (politică: vezi mai jos). Workerul rulează **un** caz, apoi repetă furatul sau ia o suită nouă dacă a apărut.
4. **Închidere suită:** când toate cazurile selectate din **S** sunt terminate, **S** iese din setul „active”; nu mai există claim pe **S**.
5. **Închidere worker:** copilul primește shutdown (**`(end/left)`**) doar când **`(k/total)`** a atins **total** (toate cazurile raportate `done`). Până atunci, dacă nu mai are claim dar alți workeri rulează încă cazuri alocate, părintele trimite **`wait`** (re-`ready`), nu stop prematur.

**Important:** „caz neînceput” = **nealocat** de dispecer. Owner-ul **nu** iterează local fără părinte — fiecare caz trece prin claim, altfel furatul nu poate distinge sigur ce e liber.

### Număr workeri **W**

**N** vine doar din **`-pN`**:

```
W = min(N, număr_cazuri_selectate)   # mod --pfill
W = min(N, număr_suite_selectate)    # mod -p fără fill (ca acum)
```

Plafon **N**: 2–16. **`--pfill`:** minim **2 cazuri** în selecție. **Fără fill:** minim **2 suite**.

## Dispecer (părinte)

### Structuri (schita logică)

- **Coadă suite:** nume suite cu ≥1 caz selectat, ordine discover (ca `run_tests_collect_suites`).
- **Per suită S:**
  - listă ordonată de `id` selectate (sau cursor + total);
  - pentru fiecare id: `nealocat` | `worker_slot` + `în_curs` | `done`.
- **Owner:** workerul care a scos **S** din coada globală (informativ pentru log `-s`); furatorii nu înlocuiesc owner-ul, doar consumă id-uri nealocate.

### Operații

| Operație | Efect |
|----------|--------|
| `assign_suite(slot)` | Scoate următoarea suită din coada globală; marchează owner; worker intră în buclă pe **S**. |
| `claim_next(S, slot)` | Cel mai mic id nealocat din **S** → marcat în_curs pe `slot`; returnează `(suite, id)`. Dacă nu mai există → suită completă pentru worker-ul care întreabă (owner iese din buclă **S**). |
| `claim_steal(slot)` | **Doar** când workerul nu mai are suită de luat din coada globală. Alege o suită activă cu id nealocat; politică: **suită cu cele mai multe id-uri rămase** (LPT) sau primul din ordinea discover. |
| `case_done(slot, S, id, status)` | Eliberează în_curs; actualizează progress global; dacă id-uri rămase în **S** = 0 → suită inactivă. |

### Regula de produs

> Copiii rulează cazurile din suita pe care au început-o (prin claim serial pe **S**). **Doar** când un copil a terminat cozile de suite și nu mai are ce suită nouă să ia, poate lua cazuri nealocate din suite pe care **alt** copil încă lucrează.

## Cache harness (`test-obj`)

- Același lock ca la `-p` (`bin/test-obj/.run_tests_make.lock` sau per-key) în jurul `make`.
- Furatul crește șansa ca **două workeri** să ruleze simultan cazuri din **aceeași suită** → lock obligatoriu.

## Output

- Reutilizează banda globală `(k/total)`, `;` / `.` / `F` / `s` din `-p` (`SuiteMark` în părinte).
- **Fără `-s`:** nu întrerupe banda la fiecare caz/suită; `(end/left N)` amânat la wrap (ca CR-ul `-p` fără `-s`).
- **Cu `-s`:** `-%d/W: suite (start)` înainte de **`===`**; handoff **`(done) => (start)`** după `par_progress_finish_line`; **`(end/left)`** când workerul primește shutdown (după `(total/total)`). **Fără** repetarea `===` la schimb de caz sau suită.
- **Fără** repetarea `===` la schimb de caz sau suită.

### Parallel output style (`pstyle` / `-y`)

Specificația completă (niveluri **0–3** planificate, CLI, contoare, snapshot **20 s**) este în [`stage-run-tests-parallel.md`](./stage-run-tests-parallel.md) — secțiunea **Parallel output style**.

**Fill-relevant (rezumat):**

| Nivel | Cu **`--pfill`** |
|--------|-------------------|
| **0** | Fără **`(steal)`** live; fără footer pstyle2. |
| **1** | Implementat: **`(steal)`** live la fiecare furat (`fill_dispatch_work`). |
| **2** | Implementat: footer **`+ S steal`**; **`cases`** = owned, **`S`** independent de **`M`**. |
| **3** | Implementat: snapshot la **20 s**, cumulativ + sufix suită / **`-steal-`**; run **< 20 s** → doar footer ca **2**. |
| **4** | Implementat: ca **3**, periodic **(+Δ cases + Δ steal)**; **suites** cumulativ; **+0** afișat; footer cumulativ ca **2**. |

**`-s`** nu controlează pstyle; **`-y1`…`-y4`** — un singur nivel per comandă (eroare dacă se combină).

### Flaguri problematice

| Flag | Cu **`-pN` + `--pfill`** |
|------|-------------------------|
| **`-e`** | Ordinea runtime poate sări id-uri → **refuz explicit** `-e` + `--pfill` (recomandat la implementare). |
| **`-v`** | Ca `-p`: închidere bandă înainte de detaliu fail. |
| **`-o`** | Incompatibil. |

## Protocol copil → părinte (extensii față de `-p`)

| Eveniment | Efect părinte |
|-----------|----------------|
| `claim` / răspuns dispecer | Părinte trimite `run suite id` sau `idle` / `shutdown` |
| `case_done` / `fail` | Ca `-p` |
| `suite_done` | Owner a epuizat claim-uri pe **S** (sau suită golită global) |

## Validări CLI

- **`-p1`**, **`-p17`**, … — ca la suite paralel.
- **`--pfill`** fără **`-pN`** → eroare.
- **`-pN` + `--pfill`** și **< 2 cazuri** în selecție → eroare.
- **`-pN`** fără **`--pfill`** și **< 2 suite** → eroare (comportament actual).
- **`--pfill`** singur (necunoscut fără implementare) — **nu** intră în lista de filtre suite; eroare sau flag dedicat.
- POSIX; Windows → ca `-p`.

## Out of scope (acest stage)

- Coadă **globală plată** de cazuri de la primul moment (fără fază suite-first).
- **Threads** în același proces în loc de `fork`.
- **`-o`** în paralel.
- **`-P`** — rezervat, nefolosit aici.
- Schimbarea comportamentului **`-pN` fără `--pfill`** (rămâne suite-only).

## Work packages (implementare)

### WP1 — CLI și selecție

- Boolean **`parallel_fill`** din **`--pfill`** / **`-f`**; **`parallel_jobs`** doar din **`-pN`**.
- Eroare clară dacă **`--pfill` fără `-p`**; **`-p` + `-o`**; **`-e` + fill** (opțional).
- Construiește per suită lista de id-uri selectate; coadă globală suite.

### WP2 — Dispecer părinte

- `claim_next`, `claim_steal`, `assign_suite`; stare per (suite, id).

### WP3 — Worker

- Buclă claim → `flat_case_run_ex` un caz → evenimente; fără recursiv **`-pfill`**.

### WP4 — Output și reuse

- Integrare cu `parallel.c` (sau modul nou partajat): `ParProgress`, fail list, lock `case.c`.
- **`pstyle1`**: steal live (done).
- **`pstyle2`**: contoare per worker în dispecer; `par_print_pstyle2_summary()` înainte de `Passed:` (suite + fill) — done.

### WP5 — Docs

- `doc_src/TOOLCHAIN.md`, `run_tests -h`; referință la `-p`, `-x`, `-y` / `--pstyleN`.

## Validare

- `bin/run_tests flvm -p8 --pfill` — același Passed/Failed ca serial.
- Run multe suite: aproape de `-p` până la epuizarea cozii de suite, apoi furat cu `-s`.
- Regresie: fără **`-pfill`** / **`-p`** neschimbat.

## Referințe

- [`stage-run-tests-parallel.md`](./stage-run-tests-parallel.md) — `-p` suite (implementat)
- [`stage-run-tests-exclude.md`](./stage-run-tests-exclude.md) — `-x`
- `src/run_tests/parallel.c`, `shared.c`, `case.c`
- `plans/54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md`