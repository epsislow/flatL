#include "fb_v7_values.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int valid_utf8_name(const unsigned char *s) {
    size_t i = 0;
    if (!s || !s[0]) return 0;
    while (s[i]) {
        unsigned int c = s[i++];
        if (c < 0x80u) continue;
        if (c >= 0xc2u && c <= 0xdfu) {
            if (!s[i] || (s[i++] & 0xc0u) != 0x80u) return 0;
        } else if (c >= 0xe0u && c <= 0xefu) {
            unsigned int a, b;
            if (!s[i] || !s[i + 1]) return 0;
            a = s[i++]; b = s[i++];
            if ((a & 0xc0u) != 0x80u || (b & 0xc0u) != 0x80u) return 0;
            if ((c == 0xe0u && a < 0xa0u) || (c == 0xedu && a >= 0xa0u)) return 0;
        } else if (c >= 0xf0u && c <= 0xf4u) {
            unsigned int a, b, d;
            if (!s[i] || !s[i + 1] || !s[i + 2]) return 0;
            a = s[i++]; b = s[i++]; d = s[i++];
            if ((a & 0xc0u) != 0x80u || (b & 0xc0u) != 0x80u || (d & 0xc0u) != 0x80u) return 0;
            if ((c == 0xf0u && a < 0x90u) || (c == 0xf4u && a >= 0x90u)) return 0;
        } else return 0;
    }
    return 1;
}

static size_t find_name(const FlatFbV7Bindings *b, const char *name) {
    size_t i;
    for (i = 0; i < b->binding_count; ++i)
        if (strcmp(b->bindings[i].name, name) == 0) return i;
    return SIZE_MAX;
}

void flat_fb_v7_bindings_init(FlatFbV7Bindings *b) {
    if (b) memset(b, 0, sizeof(*b));
}

void flat_fb_v7_bindings_destroy(FlatFbV7Bindings *b) {
    size_t i;
    if (!b) return;
    for (i = 0; i < b->binding_count; ++i) free(b->bindings[i].name);
    free(b->bindings);
    memset(b, 0, sizeof(*b));
}

int flat_fb_v7_value_id_new(FlatFbV7Bindings *b, FlatFbV7ValueId *out_id) {
    if (!b || !out_id || b->next_value_id == FLAT_FB_V7_VALUE_ID_INVALID) return -1;
    *out_id = b->next_value_id++;
    return 0;
}

int flat_fb_v7_value_id_is_valid(const FlatFbV7Bindings *b, FlatFbV7ValueId id) {
    return b && id != FLAT_FB_V7_VALUE_ID_INVALID && id < b->next_value_id;
}

int flat_fb_v7_bind_name(FlatFbV7Bindings *b, const char *name, FlatFbV7ValueId id) {
    size_t at;
    char *copy;
    if (!b || !valid_utf8_name((const unsigned char *)name) || !flat_fb_v7_value_id_is_valid(b, id)) return -1;
    at = find_name(b, name);
    if (at != SIZE_MAX) {
        b->bindings[at].value_id = id;
        return 0;
    }
    copy = (char *)malloc(strlen(name) + 1u);
    if (!copy) return -1;
    strcpy(copy, name);
    if (b->binding_count == b->binding_capacity) {
        size_t cap = b->binding_capacity ? b->binding_capacity * 2u : 8u;
        FlatFbV7NameBinding *p;
        if (cap < b->binding_capacity || cap > SIZE_MAX / sizeof(*p)) { free(copy); return -1; }
        p = (FlatFbV7NameBinding *)realloc(b->bindings, cap * sizeof(*p));
        if (!p) { free(copy); return -1; }
        b->bindings = p;
        b->binding_capacity = cap;
    }
    b->bindings[b->binding_count].name = copy;
    b->bindings[b->binding_count].value_id = id;
    ++b->binding_count;
    return 0;
}

int flat_fb_v7_lookup_name(const FlatFbV7Bindings *b, const char *name, FlatFbV7ValueId *out_id) {
    size_t at;
    if (!b || !name || !out_id) return -1;
    at = find_name(b, name);
    if (at == SIZE_MAX) return -1;
    *out_id = b->bindings[at].value_id;
    return 0;
}

int flat_fb_v7_unbind_name(FlatFbV7Bindings *b, const char *name) {
    size_t at;
    if (!b || !name) return -1;
    at = find_name(b, name);
    if (at == SIZE_MAX) return -1;
    free(b->bindings[at].name);
    --b->binding_count;
    if (at != b->binding_count) b->bindings[at] = b->bindings[b->binding_count];
    memset(&b->bindings[b->binding_count], 0, sizeof(b->bindings[b->binding_count]));
    return 0;
}
