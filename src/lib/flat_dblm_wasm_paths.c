#include "flat_dblm_runtime.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#if defined(__EMSCRIPTEN__)
#include <sys/stat.h>
#endif

#define FLAT_DBLM_MAX_PROJECT_PATHS 2048
#define FLAT_DBLM_PROJECT_PATH_NAME_MAX 512

static char flat_dblm_path_prefix[FLAT_DBLM_PATH_MAX];

#if defined(__EMSCRIPTEN__)
static char *flat_dblm_project_paths[FLAT_DBLM_MAX_PROJECT_PATHS];
static size_t flat_dblm_project_path_count;

static int flat_dblm_normalize_project_path(const char *path, char *out, size_t out_sz) {
    size_t n = 0;
    const char *p = path;
    if (!path || !out || out_sz < 2) return -1;
    if (strncmp(p, "/fleditor/", 10) == 0) p += 10;
    else if (strcmp(p, "/fleditor") == 0) p += 9;
    else if (p[0] == '/') return -1;
    while (*p) {
        const char *start;
        size_t part;
        while (*p == '/') p++;
        if (!*p) break;
        start = p;
        while (*p && *p != '/') p++;
        part = (size_t)(p - start);
        if (part == 1 && start[0] == '.') continue;
        if (part == 2 && start[0] == '.' && start[1] == '.') return -1;
        if (part == 0 || part >= FLAT_DBLM_PROJECT_PATH_NAME_MAX || n + part + (n ? 1 : 0) >= out_sz) return -1;
        if (n) out[n++] = '/';
        memcpy(out + n, start, part);
        n += part;
    }
    out[n] = 0;
    return n ? 0 : -1;
}

static int flat_dblm_project_path_index(const char *path) {
    char normalized[4096];
    size_t i;
    if (flat_dblm_normalize_project_path(path, normalized, sizeof(normalized)) != 0) return -1;
    for (i = 0; i < flat_dblm_project_path_count; i++)
        if (strcmp(flat_dblm_project_paths[i], normalized) == 0) return (int)i;
    return -1;
}

int flat_dblm_resolve_open_path(const char *path, char *out, size_t out_sz) {
    size_t prefix_len, path_len, i;
    if (!path || !out || !out_sz) return -1;
    prefix_len = strlen(flat_dblm_path_prefix);
    if (!prefix_len || path[0] == '/' || path[0] == ':') {
        path_len = strlen(path);
        if (path_len >= out_sz) return -1;
        memcpy(out, path, path_len + 1);
        return 0;
    }
    path_len = strlen(path);
    if (prefix_len + path_len >= out_sz) return -1;
    for (i = 0; i < path_len; i++) {
        if ((i == 0 || path[i - 1] == '/') && path[i] == '.' && path[i + 1] == '.' &&
            (path[i + 2] == '/' || path[i + 2] == 0))
            return -1;
    }
    memcpy(out, flat_dblm_path_prefix, prefix_len);
    memcpy(out + prefix_len, path, path_len + 1);
    return 0;
}
#endif

int flat_dblm_set_path_prefix(const char *prefix) {
    size_t n = prefix ? strlen(prefix) : 0;
    if (n >= sizeof(flat_dblm_path_prefix)) return -1;
    if (n && prefix[n - 1] != '/') return -1;
    if (n) memcpy(flat_dblm_path_prefix, prefix, n);
    flat_dblm_path_prefix[n] = 0;
    return 0;
}

int flat_dblm_clear_project_paths(void) {
#if defined(__EMSCRIPTEN__)
    size_t i;
    for (i = 0; i < flat_dblm_project_path_count; i++) free(flat_dblm_project_paths[i]);
    memset(flat_dblm_project_paths, 0, sizeof(flat_dblm_project_paths));
    flat_dblm_project_path_count = 0;
#endif
    return 0;
}

int flat_dblm_register_project_path(const char *path) {
#if defined(__EMSCRIPTEN__)
    char normalized[4096];
    char *copy;
    if (flat_dblm_normalize_project_path(path, normalized, sizeof(normalized)) != 0) return -1;
    if (flat_dblm_project_path_index(normalized) >= 0) return 0;
    if (flat_dblm_project_path_count >= FLAT_DBLM_MAX_PROJECT_PATHS) return -2;
    copy = (char *)malloc(strlen(normalized) + 1);
    if (!copy) return -3;
    strcpy(copy, normalized);
    flat_dblm_project_paths[flat_dblm_project_path_count++] = copy;
#else
    (void)path;
#endif
    return 0;
}

int flat_dblm_resolve_project_path(const char *path, char *out, size_t out_sz) {
#if defined(__EMSCRIPTEN__)
    char normalized[4096];
    int n;
    if (!out || !out_sz) return -1;
    if (flat_dblm_normalize_project_path(path, normalized, sizeof(normalized)) != 0 ||
        flat_dblm_project_path_index(normalized) < 0)
        return 0;
    n = snprintf(out, out_sz, "%s%s", flat_dblm_path_prefix, normalized);
    if (n < 0 || (size_t)n >= out_sz) return -1;
    return 1;
#else
    (void)path;
    (void)out;
    (void)out_sz;
    return 0;
#endif
}

int flat_dblm_wasm_register_relative_open_path(const char *path) {
#if defined(__EMSCRIPTEN__)
    char normalized_project_path[4096];
    if (!path || path[0] == '/' || path[0] == ':') return 0;
    if (flat_dblm_normalize_project_path(path, normalized_project_path, sizeof(normalized_project_path)) != 0)
        return -1;
    if (flat_dblm_project_path_index(normalized_project_path) < 0) {
        if (flat_dblm_register_project_path(normalized_project_path) != 0) return -2;
    }
    return 0;
#else
    (void)path;
    return 0;
#endif
}