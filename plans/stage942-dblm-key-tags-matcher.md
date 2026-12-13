# Stage942 — DBLM Key Tags AST matcher

## Scope

Add a standalone evaluator that applies a Stage940 Key Tags AST to a Stage941 parsed primary-key tag list. This stage does not integrate with DBLM reads/writes, LMDB indexes, backfill, query dispatch, or the public `dblm.find/count/delWhere` APIs.

## Predicate semantics

- `field exists`: true if any Boolean, Integer, or String tag with the exact case-sensitive field name exists.
- Boolean tags represent presence/true. `field = true` matches a Boolean tag; `field = false` matches when no Boolean tag for that field exists. `!=` is the logical complement for Boolean predicates. Other typed values do not count as Boolean presence.
- Integer equality, inequalities, and inclusive `between` match if at least one Integer tag for the field satisfies the predicate. Comparisons are signed `int64` comparisons.
- String equality matches if at least one String tag for the field has exactly equal bytes (UTF-8 values are preserved by Stage941).
- For multi-valued Integer and String fields, `!=` means **no value of that type equals the operand** (NOT-EQUAL as absence of an equal value), not “at least one different value exists”. This makes `field != x` the complement of `field = x`, including when multiple distinct values are present.
- Predicates are type-specific. A String tag does not satisfy an Integer predicate, and vice versa. A field with a different tag type is not an equal value of the requested type.
- `AND`, `OR`, and `NOT` follow the AST's normal Boolean logic and Stage940 precedence/parentheses.
- `#` opt-out keys have an empty tag list. Positive predicates therefore do not match; absence predicates such as `field = false` and `field != value` can match according to the rules above.

## API and safety

`flat_dblm_key_query_match(query, segments, matched, err, err_size)` returns `0` with `matched` set to 0/1, or `-1` for invalid input/AST. It does not take ownership of either input. It validates tag structure, node indexes, node shape, and a maximum evaluation depth of 128 to reject malformed/cyclic ASTs safely. Evaluation uses short-circuit Boolean logic.

Errors use `dblm.key_query.eval:<reason>`.

## Tests

DBLM case 138 covers typed predicates, all supported integer comparison/range behavior, Boolean presence/absence, String exact matching, type mismatch, multi-value `!=` semantics, repeated/deduplicated tags, AND/OR/NOT and parentheses, `#` opt-out, invalid AST indexes, and cyclic AST depth protection.

## Deferred

No selector dispatch, DBLM API integration, scan fallback, index lookup/planning, LMDB DBIs, index maintenance, or backfill is added.

## Validation performed

- `make -s test-dblm-key-matcher TEST_BIN=/tmp/dblm_key_matcher && /tmp/dblm_key_matcher` — PASS.
- `bin/run_tests dblm[138]` — PASS (1/1).
- `bin/run_tests dblm[136]` — PASS (Stage940 parser regression, 1/1).
- `bin/run_tests dblm[137]` — PASS (Stage941 segment parser regression, 1/1).
- GCC `-Wall -Wextra -Werror -fsanitize=address,undefined` with leak detection — PASS.
- Clang `-Wall -Wextra -Werror` — PASS.
