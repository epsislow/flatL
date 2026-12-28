#include "flat_value.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static char *trim_mut(char *s) {
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '\0') {
        return s;
    }
    {
        char *e = s + strlen(s) - 1;
        while (e > s && isspace((unsigned char)*e)) {
            *e-- = '\0';
        }
    }
    return s;
}

static const char *find_arrow_outside_quotes(const char *s) {
    int in_s = 0;
    int in_d = 0;
    int in_blob = 0;

    if (!s) {
        return NULL;
    }
    for (; *s; s++) {
        if (!in_s && !in_d && *s == '^') {
            in_blob = !in_blob;
            continue;
        }
        if (in_blob) {
            continue;
        }
        if (*s == '\'' && !in_d) {
            in_s = !in_s;
        } else if (*s == '"' && !in_s) {
            in_d = !in_d;
        } else if (!in_s && !in_d && s[0] == '-' && s[1] == '>') {
            return s;
        }
    }
    return NULL;
}

static char *find_single_assign_eq(char *s) {
    char *p = s;
    int depth = 0;
    int in_s = 0;
    int in_d = 0;
    int in_blob = 0;

    if (!s) {
        return NULL;
    }
    for (p = s; *p; p++) {
        if (!in_s && !in_d && *p == '^') {
            in_blob = !in_blob;
            continue;
        }
        if (in_blob) {
            continue;
        }
        if (*p == '\'' && !in_d) {
            in_s = !in_s;
            continue;
        }
        if (*p == '"' && !in_s) {
            in_d = !in_d;
            continue;
        }
        if (in_s || in_d) {
            continue;
        }
        if (*p == '[') {
            depth++;
        } else if (*p == ']') {
            if (depth > 0) {
                depth--;
            }
        } else if (*p == '=' && depth == 0) {
            if (p[1] == '=' || (p > s && p[-1] == '!')) {
                p++;
                continue;
            }
            return p;
        }
    }
    return NULL;
}

int flat_assign_split_line(char *line_buf, char **bind_out, char **value_out,
                           FlatAssignSplitForm *form_out) {
    char *eq;
    const char *arrow;
    char *arrow_mut;

    if (!line_buf || !bind_out || !value_out || !form_out) {
        return -1;
    }
    eq = find_single_assign_eq(line_buf);
    arrow = find_arrow_outside_quotes(line_buf);
    if (eq && arrow) {
        return -1;
    }
    if (eq) {
        *eq = '\0';
        *bind_out = trim_mut(line_buf);
        *value_out = trim_mut(eq + 1);
        *form_out = FLAT_ASSIGN_SPLIT_EQ;
        return (*bind_out)[0] != '\0' && (*value_out)[0] != '\0' ? 0 : -1;
    }
    if (!arrow) {
        return -1;
    }
    arrow_mut = (char *)arrow;
    *arrow_mut = '\0';
    *value_out = trim_mut(line_buf);
    *bind_out = trim_mut(arrow_mut + 2);
    *form_out = FLAT_ASSIGN_SPLIT_ARROW;
    return (*bind_out)[0] != '\0' && (*value_out)[0] != '\0' ? 0 : -1;
}

static const char *skip_list_axis_specs(const char *p) {
    while (*p == '[') {
        const char *rb = strchr(p, ']');
        if (!rb) {
            return p;
        }
        p = rb + 1;
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }
    }
    return p;
}

/* First `.` or `[` that starts a value path (not `<schema>[N]` list-slot type suffix). */
static const char *lhs_path_start(const char *lhs) {
    const char *colon;
    const char *p;

    if (!lhs) {
        return NULL;
    }
    colon = strchr(lhs, ':');
    if (!colon) {
        return strpbrk(lhs, ".[");
    }
    p = colon + 1;
    while (*p && isspace((unsigned char)*p)) {
        p++;
    }
    if (*p == '<') {
        const char *end = strchr(p, '>');
        if (!end) {
            return NULL;
        }
        p = end + 1;
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }
        p = skip_list_axis_specs(p);
        return strpbrk(p, ".[");
    }
    if (*p == '/') {
        while (*p && !isspace((unsigned char)*p)) {
            p++;
        }
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }
        return strpbrk(p, ".[");
    }
    if (*p == '\0') {
        return NULL;
    }
    if (*p == '[') {
        p = skip_list_axis_specs(p);
        return strpbrk(p, ".[");
    }
    while (*p && !isspace((unsigned char)*p) && *p != '.' && *p != '[') {
        p++;
    }
    while (*p && isspace((unsigned char)*p)) {
        p++;
    }
    p = skip_list_axis_specs(p);
    return strpbrk(p, ".[");
}

int flat_assign_lhs_has_path(const char *lhs) {
    return lhs_path_start(lhs) != NULL;
}

int flat_assign_path_build_expr(const char *lhs, char *path_expr, size_t path_sz, char *root_bind,
                                size_t root_bind_sz) {
    const char *colon;
    const char *dot;
    const char *suffix;
    const char *name_end;
    size_t name_len;
    size_t bind_len;

    if (!lhs || !path_expr || path_sz == 0) {
        return -1;
    }
    suffix = lhs_path_start(lhs);
    if (!suffix) {
        return -1;
    }
    colon = strchr(lhs, ':');
    dot = strchr(lhs, '.');
    name_end = suffix;
    if (colon && dot && colon < dot) {
        name_end = colon;
    } else if (colon && colon < suffix) {
        name_end = colon;
    }
    name_len = (size_t)(name_end - lhs);
    if (name_len == 0 || name_len >= path_sz) {
        return -1;
    }
    snprintf(path_expr, path_sz, "%.*s%s", (int)name_len, lhs, suffix);
    if (root_bind && root_bind_sz > 0) {
        if (colon && dot && colon < dot) {
            bind_len = (size_t)(dot - lhs);
        } else {
            bind_len = name_len;
        }
        if (bind_len >= root_bind_sz) {
            return -1;
        }
        memcpy(root_bind, lhs, bind_len);
        root_bind[bind_len] = '\0';
    }
    return 0;
}

int flat_assign_strip_const_prefix(char *line_buf, int *is_const_out) {
    char *p;
    size_t rest_len;

    if (!line_buf) {
        return -1;
    }
    if (is_const_out) {
        *is_const_out = 0;
    }
    p = trim_mut(line_buf);
    if (strncmp(p, "const", 5) != 0) {
        return 0;
    }
    if (p[5] != '\0' && !isspace((unsigned char)p[5])) {
        return 0;
    }
    p += 5;
    while (*p && isspace((unsigned char)*p)) {
        p++;
    }
    rest_len = strlen(p);
    memmove(line_buf, p, rest_len + 1);
    if (is_const_out) {
        *is_const_out = 1;
    }
    return 0;
}

static int path_tail_is_list_delete_bracket(const char *expr) {
    const char *lb;

    if (!expr) {
        return 0;
    }
    lb = strrchr(expr, '[');
    if (!lb) {
        return 0;
    }
    if (strcmp(lb, "[<]") == 0 || strcmp(lb, "[>]") == 0) {
        return 1;
    }
    if (lb[1] == '\0' || lb[strlen(lb) - 1] != ']') {
        return 0;
    }
    return 1;
}

int flat_list_path_delete_normalize(char *line_buf) {
    char *p;
    size_t n;
    unsigned char c0;

    if (!line_buf) {
        return 0;
    }
    p = trim_mut(line_buf);
    if (p[0] == '\0' || strchr(p, '=') != NULL) {
        return 0;
    }
    n = strlen(p);
    if (n < 3 || p[n - 1] != '-') {
        return 0;
    }
    p[n - 1] = '\0';
    p = trim_mut(p);
    n = strlen(p);
    if (n < 2 || p[n - 1] != ']') {
        return 0;
    }
    c0 = (unsigned char)p[0];
    if (!((c0 >= 'a' && c0 <= 'z') || (c0 >= 'A' && c0 <= 'Z') || c0 == '_')) {
        return 0;
    }
    if (!path_tail_is_list_delete_bracket(p)) {
        return 0;
    }
    if (p != line_buf) {
        memmove(line_buf, p, strlen(p) + 1);
    }
    return 1;
}

int flat_assign_lhs_has_type_in_bind(const char *lhs) {
    const char *colon;
    const char *p;

    if (!lhs) {
        return 0;
    }
    colon = strchr(lhs, ':');
    if (!colon) {
        return 0;
    }
    p = colon + 1;
    while (*p && isspace((unsigned char)*p)) {
        p++;
    }
    return *p != '\0';
}
