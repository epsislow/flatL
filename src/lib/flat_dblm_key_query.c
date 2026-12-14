#include "flat_dblm_key_query.h"
#include "flat_dblm_key_segments.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Key Tags parser limits are intentionally generous and bounded. These are
 * parser resource limits, not primary-key or LMDB key-size limits. */
#define KQ_MAX_TOKENS 8192u
#define KQ_MAX_NODES 4096u
#define KQ_MAX_FIELD_BYTES FLAT_DBLM_KEY_TAG_FIELD_MAX
#define KQ_MAX_STRING_BYTES 4096u
#define KQ_MAX_PARSE_DEPTH 128u

typedef enum {
    T_EOF, T_IDENT, T_STRING, T_INTEGER, T_LPAREN, T_RPAREN,
    T_EQ, T_NE, T_GT, T_GE, T_LT, T_LE, T_AND, T_OR, T_NOT,
    T_EXISTS, T_TRUE, T_FALSE, T_BETWEEN
} TokenKind;

typedef struct { TokenKind kind; char *text; int64_t integer; size_t pos; } Token;
typedef struct { Token *items; size_t count, capacity, at; unsigned depth; const char *src; size_t error_pos; const char *error; } Parser;

static char *kq_dup(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    if (n) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static int token_push(Parser *p, TokenKind kind, const char *text, size_t len,
                      int64_t integer, size_t pos) {
    Token *t;
    size_t cap;
    if (p->count >= KQ_MAX_TOKENS) { p->error = "token_limit"; p->error_pos = pos; return -1; }
    if (p->count == p->capacity) {
        cap = p->capacity ? p->capacity * 2 : 32;
        if (cap > KQ_MAX_TOKENS) cap = KQ_MAX_TOKENS;
        t = (Token *)realloc(p->items, cap * sizeof(*t));
        if (!t) { p->error = "out_of_memory"; p->error_pos = pos; return -1; }
        p->items = t; p->capacity = cap;
    }
    t = &p->items[p->count++];
    t->kind = kind; t->integer = integer; t->pos = pos;
    t->text = text ? kq_dup(text, len) : NULL;
    if (text && !t->text) { p->error = "out_of_memory"; p->error_pos = pos; return -1; }
    return 0;
}

static int word_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

static int lex(Parser *p) {
    const char *s = p->src;
    size_t i = 0;
    while (s[i]) {
        size_t start;
        unsigned char c = (unsigned char)s[i];
        if (isspace(c)) { i++; continue; }
        start = i;
        if (c == '(' || c == ')') {
            if (token_push(p, c == '(' ? T_LPAREN : T_RPAREN, NULL, 0, 0, i)) return -1;
            i++; continue;
        }
        if (c == '=' || c == '!' || c == '>' || c == '<') {
            TokenKind k;
            i++;
            if ((c == '!' || c == '>' || c == '<') && s[i] == '=') { i++; k = c == '!' ? T_NE : c == '>' ? T_GE : T_LE; }
            else if (c == '=') k = T_EQ;
            else if (c == '>') k = T_GT;
            else if (c == '<') k = T_LT;
            else { p->error = "unexpected_character"; p->error_pos = start; return -1; }
            if (token_push(p, k, NULL, 0, 0, start)) return -1;
            continue;
        }
        if (c == '"') {
            char *buf;
            size_t n = 0, cap = 32;
            i++;
            buf = (char *)malloc(cap);
            if (!buf) { p->error = "out_of_memory"; p->error_pos = start; return -1; }
            while (s[i] && s[i] != '"') {
                unsigned char v = (unsigned char)s[i++];
                if (v == '\\') {
                    v = (unsigned char)s[i++];
                    if (!v) { free(buf); p->error = "unterminated_escape"; p->error_pos = i - 1; return -1; }
                    if (v == 'n') v = '\n'; else if (v == 'r') v = '\r'; else if (v == 't') v = '\t';
                    else if (v != '\\' && v != '"') { free(buf); p->error = "invalid_string_escape"; p->error_pos = i - 1; return -1; }
                }
                if (v == 0 || v == ':' || v == '/') { free(buf); p->error = "invalid_string_tag_value"; p->error_pos = i - 1; return -1; }
                if (n >= KQ_MAX_STRING_BYTES) { free(buf); p->error = "string_limit"; p->error_pos = start; return -1; }
                if (n + 1 >= cap) {
                    size_t next = cap * 2; char *grown;
                    if (next > KQ_MAX_STRING_BYTES + 1) next = KQ_MAX_STRING_BYTES + 1;
                    grown = (char *)realloc(buf, next);
                    if (!grown) { free(buf); p->error = "out_of_memory"; p->error_pos = start; return -1; }
                    buf = grown; cap = next;
                }
                buf[n++] = (char)v;
            }
            if (s[i] != '"') { free(buf); p->error = "unterminated_string"; p->error_pos = start; return -1; }
            i++; buf[n] = 0;
            if (token_push(p, T_STRING, buf, n, 0, start)) { free(buf); return -1; }
            free(buf); continue;
        }
        if (isalpha(c) || c == '_') {
            TokenKind k = T_IDENT;
            i++;
            while (isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '-' || s[i] == '.') i++;
            {
                size_t n = i - start;
                char *w = kq_dup(s + start, n);
                if (!w) { p->error = "out_of_memory"; p->error_pos = start; return -1; }
                if (word_eq(w, "and")) k = T_AND;
                else if (word_eq(w, "or")) k = T_OR;
                else if (word_eq(w, "not")) k = T_NOT;
                else if (word_eq(w, "exists")) k = T_EXISTS;
                else if (word_eq(w, "true")) k = T_TRUE;
                else if (word_eq(w, "false")) k = T_FALSE;
                else if (word_eq(w, "between")) k = T_BETWEEN;
                if (token_push(p, k, k == T_IDENT ? w : NULL, k == T_IDENT ? n : 0, 0, start)) { free(w); return -1; }
                free(w);
            }
            continue;
        }
        if (c == '-' || isdigit(c)) {
            char *end = NULL;
            long long value;
            errno = 0;
            value = strtoll(s + i, &end, 10);
            if (end == s + i || errno == ERANGE) { p->error = "integer_out_of_range"; p->error_pos = start; return -1; }
            i = (size_t)(end - s);
            if (token_push(p, T_INTEGER, NULL, 0, (int64_t)value, start)) return -1;
            continue;
        }
        p->error = "unexpected_character"; p->error_pos = i; return -1;
    }
    return token_push(p, T_EOF, NULL, 0, 0, i);
}

static Token *cur(Parser *p) { return &p->items[p->at]; }
static int take(Parser *p, TokenKind k) { if (cur(p)->kind != k) return 0; p->at++; return 1; }
static int add_node(Parser *p, FlatDblmKeyQuery *q, FlatDblmKeyQueryNodeKind kind) {
    FlatDblmKeyQueryNode *n; size_t cap;
    if (q->count >= KQ_MAX_NODES) { p->error = "node_limit"; p->error_pos = cur(p)->pos; return -1; }
    if (q->count == q->capacity) {
        cap = q->capacity ? q->capacity * 2 : 32;
        if (cap > KQ_MAX_NODES) cap = KQ_MAX_NODES;
        n = (FlatDblmKeyQueryNode *)realloc(q->nodes, cap * sizeof(*n));
        if (!n) { p->error = "out_of_memory"; p->error_pos = cur(p)->pos; return -1; }
        q->nodes = n; q->capacity = cap;
    }
    n = &q->nodes[q->count]; memset(n, 0, sizeof(*n));
    n->kind = kind; n->left = n->right = -1;
    return (int)q->count++;
}

static int parse_expr(Parser *, FlatDblmKeyQuery *);
static int parse_predicate(Parser *p, FlatDblmKeyQuery *q) {
    Token *t = cur(p); int id; FlatDblmKeyQueryNode *n;
    char *field;
    if (t->kind != T_IDENT) { p->error = "expected_field"; p->error_pos = t->pos; return -1; }
    if (strlen(t->text) > KQ_MAX_FIELD_BYTES) { p->error = "field_limit"; p->error_pos = t->pos; return -1; }
    field = kq_dup(t->text, strlen(t->text));
    if (!field) { p->error = "out_of_memory"; p->error_pos = t->pos; return -1; }
    p->at++;
    if (take(p, T_EXISTS)) {
        id = add_node(p, q, FLAT_DBLM_KQ_EXISTS);
        if (id < 0) { free(field); return -1; }
        q->nodes[id].field = field; return id;
    }
    if (cur(p)->kind == T_EQ || cur(p)->kind == T_NE || cur(p)->kind == T_GT || cur(p)->kind == T_GE || cur(p)->kind == T_LT || cur(p)->kind == T_LE) {
        TokenKind op = cur(p)->kind; FlatDblmKeyQueryCompare cmp;
        p->at++;
        cmp = op == T_EQ ? FLAT_DBLM_KQ_EQ : op == T_NE ? FLAT_DBLM_KQ_NE : op == T_GT ? FLAT_DBLM_KQ_GT : op == T_GE ? FLAT_DBLM_KQ_GE : op == T_LT ? FLAT_DBLM_KQ_LT : FLAT_DBLM_KQ_LE;
        if (cur(p)->kind == T_TRUE || cur(p)->kind == T_FALSE) {
            if (op != T_EQ && op != T_NE) { free(field); p->error = "boolean_operator_invalid"; p->error_pos = cur(p)->pos; return -1; }
            id = add_node(p, q, FLAT_DBLM_KQ_BOOL);
            if (id < 0) { free(field); return -1; }
            n = &q->nodes[id]; n->field = field; n->compare = cmp; n->boolean_value = cur(p)->kind == T_TRUE; p->at++; return id;
        }
        if (cur(p)->kind == T_INTEGER) {
            id = add_node(p, q, FLAT_DBLM_KQ_INT_CMP);
            if (id < 0) { free(field); return -1; }
            n = &q->nodes[id]; n->field = field; n->compare = cmp; n->integer_value = cur(p)->integer; p->at++; return id;
        }
        if (cur(p)->kind == T_STRING) {
            if (op != T_EQ && op != T_NE) { free(field); p->error = "string_operator_invalid"; p->error_pos = cur(p)->pos; return -1; }
            id = add_node(p, q, FLAT_DBLM_KQ_STRING_CMP);
            if (id < 0) { free(field); return -1; }
            n = &q->nodes[id]; n->field = field; n->compare = cmp; n->string_value = cur(p)->text; cur(p)->text = NULL; p->at++; return id;
        }
        free(field); p->error = "expected_typed_literal"; p->error_pos = cur(p)->pos; return -1;
    }
    if (take(p, T_BETWEEN)) {
        id = add_node(p, q, FLAT_DBLM_KQ_INT_BETWEEN);
        if (id < 0) { free(field); return -1; }
        n = &q->nodes[id]; n->field = field;
        if (cur(p)->kind != T_INTEGER) { p->error = "expected_integer_lower_bound"; p->error_pos = cur(p)->pos; return -1; }
        n->integer_value = cur(p)->integer; p->at++;
        if (!take(p, T_AND)) { p->error = "expected_between_and"; p->error_pos = cur(p)->pos; return -1; }
        if (cur(p)->kind != T_INTEGER) { p->error = "expected_integer_upper_bound"; p->error_pos = cur(p)->pos; return -1; }
        n->integer_upper = cur(p)->integer; p->at++;
        if (n->integer_value > n->integer_upper) { p->error = "between_bounds_reversed"; p->error_pos = cur(p)->pos; return -1; }
        return id;
    }
    free(field); p->error = "expected_predicate_operator"; p->error_pos = cur(p)->pos; return -1;
}

static int parse_primary(Parser *p, FlatDblmKeyQuery *q) {
    int id;
    if (take(p, T_LPAREN)) {
        if (++p->depth > KQ_MAX_PARSE_DEPTH) { p->depth--; p->error = "expression_too_deep"; p->error_pos = cur(p)->pos; return -1; }
        id = parse_expr(p, q);
        p->depth--;
        if (id < 0) return -1;
        if (!take(p, T_RPAREN)) { p->error = "expected_closing_parenthesis"; p->error_pos = cur(p)->pos; return -1; }
        return id;
    }
    return parse_predicate(p, q);
}
static int parse_unary(Parser *p, FlatDblmKeyQuery *q) {
    int child, id;
    if (take(p, T_NOT)) {
        if (++p->depth > KQ_MAX_PARSE_DEPTH) { p->depth--; p->error = "expression_too_deep"; p->error_pos = cur(p)->pos; return -1; }
        child = parse_unary(p, q);
        p->depth--;
        if (child < 0) return -1;
        id = add_node(p, q, FLAT_DBLM_KQ_NOT);
        if (id < 0) return -1;
        q->nodes[id].left = child; return id;
    }
    return parse_primary(p, q);
}
static int parse_and(Parser *p, FlatDblmKeyQuery *q) {
    int left = parse_unary(p, q);
    if (left < 0) return -1;
    while (take(p, T_AND)) {
        int right = parse_unary(p, q), id;
        if (right < 0) return -1;
        id = add_node(p, q, FLAT_DBLM_KQ_AND);
        if (id < 0) return -1;
        q->nodes[id].left = left; q->nodes[id].right = right; left = id;
    }
    return left;
}
static int parse_expr(Parser *p, FlatDblmKeyQuery *q) {
    int left = parse_and(p, q);
    if (left < 0) return -1;
    while (take(p, T_OR)) {
        int right = parse_and(p, q), id;
        if (right < 0) return -1;
        id = add_node(p, q, FLAT_DBLM_KQ_OR);
        if (id < 0) return -1;
        q->nodes[id].left = left; q->nodes[id].right = right; left = id;
    }
    return left;
}

void flat_dblm_key_query_destroy(FlatDblmKeyQuery *q) {
    size_t i;
    if (!q) return;
    for (i = 0; i < q->count; i++) { free(q->nodes[i].field); free(q->nodes[i].string_value); }
    free(q->nodes); memset(q, 0, sizeof(*q)); q->root = -1;
}

int flat_dblm_key_query_parse(const char *expression, FlatDblmKeyQuery *out,
                              char *err, size_t err_size) {
    Parser p; int root, rc = -1;
    if (err && err_size) err[0] = 0;
    if (!out) { if (err && err_size) snprintf(err, err_size, "invalid_output"); return -1; }
    memset(out, 0, sizeof(*out)); out->root = -1;
    memset(&p, 0, sizeof(p)); p.src = expression ? expression : "";
    if (!expression || !*expression) { p.error = "empty_expression"; p.error_pos = 0; goto done; }
    if (lex(&p) != 0) goto done;
    root = parse_expr(&p, out);
    if (root < 0) goto done;
    if (cur(&p)->kind != T_EOF) { p.error = "unexpected_token"; p.error_pos = cur(&p)->pos; goto done; }
    out->root = root; rc = 0;
done:
    if (rc != 0) {
        if (err && err_size) snprintf(err, err_size, "dblm.key_query.syntax:%s@%zu", p.error ? p.error : "invalid", p.error_pos);
        flat_dblm_key_query_destroy(out);
    }
    for (size_t i = 0; i < p.count; i++) free(p.items[i].text);
    free(p.items);
    return rc;
}
