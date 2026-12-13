#include "flat_dblm_key_query.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int valid(const char *s, FlatDblmKeyQueryNodeKind root_kind) {
    FlatDblmKeyQuery q; char err[160];
    int rc = flat_dblm_key_query_parse(s, &q, err, sizeof(err));
    if (rc != 0) { fprintf(stderr, "unexpected parse failure for [%s]: %s\n", s, err); return 0; }
    if (q.root < 0 || q.nodes[q.root].kind != root_kind) {
        fprintf(stderr, "unexpected root for [%s]\n", s);
        flat_dblm_key_query_destroy(&q); return 0;
    }
    flat_dblm_key_query_destroy(&q); return 1;
}
static int invalid(const char *s, const char *reason) {
    FlatDblmKeyQuery q; char err[160];
    int rc = flat_dblm_key_query_parse(s, &q, err, sizeof(err));
    if (rc == 0) { fprintf(stderr, "unexpected parse success for [%s]\n", s); flat_dblm_key_query_destroy(&q); return 0; }
    if (!strstr(err, reason)) { fprintf(stderr, "wrong error for [%s]: %s\n", s, err); return 0; }
    return 1;
}

int main(void) {
    FlatDblmKeyQuery q; char err[160]; FlatDblmKeyQueryNode *root;
    CHECK(valid("client exists", FLAT_DBLM_KQ_EXISTS));
    CHECK(valid("stock = 3", FLAT_DBLM_KQ_INT_CMP));
    CHECK(valid("stock >= -9223372036854775808", FLAT_DBLM_KQ_INT_CMP));
    CHECK(valid("stock between 2 and 99", FLAT_DBLM_KQ_INT_BETWEEN));
    CHECK(valid("active = true", FLAT_DBLM_KQ_BOOL));
    CHECK(valid("active != false", FLAT_DBLM_KQ_BOOL));
    CHECK(valid("platform = \"mobile\"", FLAT_DBLM_KQ_STRING_CMP));
    CHECK(valid("platform != \"mobile\\\"app\"", FLAT_DBLM_KQ_STRING_CMP));
    CHECK(valid("stock >= 2 AND platform = \"mobile\" OR client exists", FLAT_DBLM_KQ_OR));
    CHECK(valid("NOT (stock < 2 OR active = false) AND client exists", FLAT_DBLM_KQ_AND));
    CHECK(valid("NOT NOT (active = true)", FLAT_DBLM_KQ_NOT));

    CHECK(flat_dblm_key_query_parse("stock >= 2 AND platform = \"mobile\" OR client exists", &q, err, sizeof(err)) == 0);
    root = &q.nodes[q.root];
    CHECK(root->kind == FLAT_DBLM_KQ_OR);
    CHECK(q.nodes[root->left].kind == FLAT_DBLM_KQ_AND);
    flat_dblm_key_query_destroy(&q);

    CHECK(flat_dblm_key_query_parse("stock between 4 and 8", &q, err, sizeof(err)) == 0);
    CHECK(q.nodes[q.root].integer_value == 4 && q.nodes[q.root].integer_upper == 8);
    flat_dblm_key_query_destroy(&q);

    CHECK(invalid("", "empty_expression"));
    CHECK(invalid("stock", "expected_predicate_operator"));
    CHECK(invalid("stock =", "expected_typed_literal"));
    CHECK(invalid("stock = 1.5", "unexpected_character"));
    CHECK(invalid("stock > true", "boolean_operator_invalid"));
    CHECK(invalid("platform > \"mobile\"", "string_operator_invalid"));
    CHECK(invalid("stock between 9 and 2", "between_bounds_reversed"));
    CHECK(invalid("stock between 1 2", "expected_between_and"));
    CHECK(invalid("(stock = 1", "expected_closing_parenthesis"));
    CHECK(invalid("stock = 1)", "unexpected_token"));
    CHECK(invalid("stock = 9223372036854775808", "integer_out_of_range"));
    CHECK(invalid("platform = \"a/b\"", "invalid_string_tag_value"));
    CHECK(invalid("platform = \"a:b\"", "invalid_string_tag_value"));
    CHECK(invalid("stock = 1 XOR active = true", "unexpected_token"));
    CHECK(invalid("AND stock = 1", "expected_field"));
    CHECK(invalid("*", "unexpected_character"));
    CHECK(invalid("=*", "unexpected_character"));
    {
        char deep[1024]; size_t i, at = 0;
        for (i = 0; i < 140; i++) { memcpy(deep + at, "NOT ", 4); at += 4; }
        memcpy(deep + at, "stock exists", 12); at += 12; deep[at] = 0;
        CHECK(invalid(deep, "expression_too_deep"));
    }

    puts("dblm-key-query-parser-ok");
    return 0;
}
