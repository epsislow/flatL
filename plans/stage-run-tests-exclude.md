# Stage — `run_tests` exclude (`-x` / `--exclude`)

## Status

**Implementat (2026-12-29).** `src/run_tests/shared.c`, `main.c`, `parallel.c`, `doc_src/TOOLCHAIN.md`.

## Goal

Permite excluderea suite / id din selecție fără a lista tot ce rulează.

## Sintaxă exclude

Aceeași gramatică ca filtrele pozitive: `suite`, `suite[id]`, `suite[1-3,5]`.

## Parsing argv (ordine)

1. Argumente libere **înainte** de primul **`-x`** / **`--exclude`** → listă **include** (OR, ca acum).
2. **`-x`** sau **`--exclude`** → mod exclude: fiecare argument liber următor → exclude, până la următorul flag cunoscut.
3. **`-x=VAL`** / **`--exclude=VAL`** → tokeni separați prin whitespace în `VAL`, fiecare push la exclude; mod exclude rămâne activ după.
4. Orice alt flag cunoscut (**`-v`**, **`-p`**, …) → **oprește** modul exclude.

## Selecție caz

```
rulează ⇔ categ_match ∧ include_match ∧ ¬exclude_match
```

- `include_match`: listă goală = toate suitele (în categ).
- `exclude_match`: OR pe intrări exclude.

## Exemple

```bash
bin/run_tests -x io dbmar_mysql
bin/run_tests --categ=all -x io flvm
bin/run_tests json types -x types[1-30]
bin/run_tests -x=io[1-30]
```

## Integrare

- Serial, **`-p`**, workeri, **`--list`**, **`--listcat`**, **`--listcases`** — aceeași predicate (`run_tests_case_selected`).