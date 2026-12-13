# Stage940 — DBLM Key Tags expression parser

## Scope

Implement the standalone parser and owned AST for the Key Tags expression language. This stage does not connect the parser to DBLM APIs or primary-key scanning. It does not create LMDB DBIs, maintain postings, add persistent `keyTagMode`, run backfill, or change query planning.

## Grammar

The parser accepts predicates over a bare field identifier. It is invoked only after the later `keyQuery` dispatch layer has handled the special no-filter forms `*`/`=*` and primary-key selectors beginning with `=`; those forms are deliberately not part of this grammar:

```text
expression  := or-expression
or-expression := and-expression (OR and-expression)*
and-expression := unary-expression (AND unary-expression)*
unary-expression := NOT unary-expression | primary
primary := predicate | '(' expression ')'
predicate := field EXISTS
           | field compare boolean
           | field compare integer
           | field compare string
           | field BETWEEN integer AND integer
compare := '=' | '!=' | '>' | '>=' | '<' | '<='
```

Operator precedence is `NOT`, then `AND`, then `OR`; operators and keywords are case-insensitive. Parentheses override precedence. `BETWEEN` bounds are inclusive and reversed bounds are a syntax/semantic validation error.

Typed predicates:

- Boolean: `field exists`, `field = true`, `field = false`, and `field != true/false`. Boolean values permit only `=` and `!=`.
- Integer: signed 64-bit decimal integers, supporting `=`, `!=`, `>`, `>=`, `<`, `<=`, and inclusive `between`. A leading `+`, fractions, exponent notation, and values outside `INT64_MIN..INT64_MAX` are rejected. Leading zeroes parse to the same numeric value.
- String: double-quoted values, supporting `=`, `!=`, and the escapes `\\`, `\"`, `\n`, `\r`, and `\t`. String ordering comparisons are not supported. The value cannot contain `:` or `/`, matching the primary-key string-tag segment delimiter rules. Empty quoted strings are accepted by the parser; segment validation policy is finalized in Stage941.

Bare field identifiers use `[A-Za-z_][A-Za-z0-9_.-]*`. Field names are case-sensitive; keywords are case-insensitive. Quoted field identifiers are not part of this grammar. Non-ASCII field-name policy is deferred to Stage941's primary-key segment validator. The `*`/`=*` no-filter aliases and `=name`, `=name/*`, `=[a..z]` selectors are dispatched outside this parser.

## AST and resource bounds

- The parser returns an owned AST with explicit AND, OR, NOT, EXISTS, Boolean, Integer comparison, Integer BETWEEN, and String comparison nodes.
- The caller releases all AST allocations with `flat_dblm_key_query_destroy()`.
- Parser limits: 8,192 tokens, 4,096 AST nodes, nesting/unary depth 128, field identifier 255 bytes, and decoded string literal 4,096 bytes.
- String bytes are preserved by the parser; UTF-8 validity policy remains for Stage941.
- Errors use `dblm.key_query.syntax:<reason>@<byte-offset>`.

## Tests

Standalone C parser test `test/cases/dblm/136_key_query_parser` covers:

- Boolean, integer, string, existence and range predicates.
- AND/OR/NOT precedence, parentheses and nested NOT.
- AST shape and inclusive BETWEEN bounds.
- Signed integer boundaries and overflow.
- Invalid type/operator combinations, malformed expressions, invalid string delimiters/escapes, missing parentheses, trailing tokens and excessive nesting.
- Parser execution under AddressSanitizer and UndefinedBehaviorSanitizer.

## Deferred to later stages

- Primary-key segment parsing and complete key/tag validation (Stage941).
- Integer canonicalization agreement with the key-segment parser, field byte/UTF-8 policy, empty/repeated segments, maximum tags per key (Stage941).
- `keyTagMode`, settings metadata, postings DBI, atomic maintenance, backfill, scan evaluator, `keyQuery` API and planner integration.

## Validation

- `make test-dblm-key-query-parser TEST_BIN=/tmp/dblm_key_query_parser` — PASS.
- `/tmp/dblm_key_query_parser` — PASS (`dblm-key-query-parser-ok`).
- GCC `-Wall -Wextra -Werror -fsanitize=address,undefined` build and run with leak detection — PASS.
- The test is registered as DBLM case 136. Full `bin/run_tests dblm[136]` invocation is performed separately when the runner binary is available.
