#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_fs.h"
#include "flat_value.h"
#if defined(__EMSCRIPTEN__) && defined(FLAT_WITH_DBSL) && FLAT_WITH_DBSL
#include "flat_dbsl_runtime.h"
#endif

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static int fs_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && why) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    return -1;
}


#if defined(__EMSCRIPTEN__) && defined(FLAT_WITH_DBSL) && FLAT_WITH_DBSL
static const char *fs_resolve_project_path(const char *path, char resolved[4096]) {
    int rc = flat_dbsl_resolve_project_path(path, resolved, 4096);
    return rc == 1 ? resolved : path;
}

static int fs_is_project_sqlite_path(const char *path, char resolved[4096]) {
    return flat_dbsl_resolve_project_path(path, resolved, 4096) == 1;
}

static int fs_merge_sqlite_names(const char *path, char names[][FLAT_FS_NAME_MAX], int *count) {
    int i, j;
    if (flat_dbsl_project_fs_merge_dir(path, names, FLAT_FS_LIST_MAX, count) != 0) return -1;
    for (i = 0; i < *count; i++) {
        for (j = i + 1; j < *count; j++) {
            if (strcmp(names[j], names[i]) < 0) {
                char tmp[FLAT_FS_NAME_MAX];
                memcpy(tmp, names[i], sizeof(tmp));
                memcpy(names[i], names[j], sizeof(tmp));
                memcpy(names[j], tmp, sizeof(tmp));
            }
        }
    }
    return 0;
}
#endif

static int fs_ok(FlatNativeCtx *ctx) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_OK;
    return 0;
}

/* 0 ok; -1 bad type/parse; -2 malloc */
static int value_string(FlatNativeCtx *ctx, const FlatValue *v, char **out, size_t *len) {
    const uint8_t *p;
    size_t n;
    if (!ctx || !v || !out || !len) return -1;
    if (v->tag == VAL_STR_INLINE) {
        n = v->u.ins.len;
        p = (const uint8_t *)v->u.ins.bytes;
    } else if (v->tag == VAL_STR_REF) {
        p = flat_pool_read(ctx->pool, v->u.ref_id, &n);
        if (!p) return -1;
    } else {
        return -1;
    }
    *out = (char *)malloc(n + 1);
    if (!*out) return -2;
    memcpy(*out, p, n);
    (*out)[n] = '\0';
    *len = n;
    return 0;
}

static int unary_path(FlatNativeCtx *ctx, char **out, size_t *len, const char *arg_why,
                      const char *empty_why, const char *mem_why) {
    FlatValue v;
    int vs;
    memset(&v, 0, sizeof v);
    *out = NULL;
    *len = 0;
    if (!ctx || !ctx->inner) return fs_fail(ctx, arg_why);
    if (flat_native_parse_rhs(ctx, ctx->inner, &v) != 0) {
        flat_native_parse_rhs_release(ctx, &v);
        return fs_fail(ctx, arg_why);
    }
    vs = value_string(ctx, &v, out, len);
    flat_native_parse_rhs_release(ctx, &v);
    if (vs == -2) {
        free(*out);
        *out = NULL;
        return fs_fail(ctx, mem_why);
    }
    if (vs != 0) {
        free(*out);
        *out = NULL;
        return fs_fail(ctx, arg_why);
    }
    if (!*out || !*len) {
        free(*out);
        *out = NULL;
        return fs_fail(ctx, empty_why);
    }
    return 0;
}

int flat_native_fs_exists(FlatNativeCtx *ctx) {
    char *p = NULL;
    size_t len = 0;
    int yes;
    if (unary_path(ctx, &p, &len, "fs.exists.args", "fs.exists.empty", "fs.exists.memory") != 0)
        return -1;
#if defined(__EMSCRIPTEN__) && defined(FLAT_WITH_DBSL) && FLAT_WITH_DBSL
    {
        char resolved[4096];
        yes = flat_fs_exists(fs_resolve_project_path(p, resolved));
    }
#else
    yes = flat_fs_exists(p);
#endif
    free(p);
    fs_ok(ctx);
    return flat_value_set_bool(ctx->out, yes ? 1 : 0);
}

int flat_native_fs_is_file(FlatNativeCtx *ctx) {
    char *p = NULL;
    size_t len = 0;
    int yes;
    if (unary_path(ctx, &p, &len, "fs.isFile.args", "fs.isFile.empty", "fs.isFile.memory") != 0)
        return -1;
#if defined(__EMSCRIPTEN__) && defined(FLAT_WITH_DBSL) && FLAT_WITH_DBSL
    {
        char resolved[4096];
        yes = flat_fs_is_file(fs_resolve_project_path(p, resolved));
    }
#else
    yes = flat_fs_is_file(p);
#endif
    free(p);
    fs_ok(ctx);
    return flat_value_set_bool(ctx->out, yes ? 1 : 0);
}

int flat_native_fs_is_dir(FlatNativeCtx *ctx) {
    char *p = NULL;
    size_t len = 0;
    int yes;
    if (unary_path(ctx, &p, &len, "fs.isDir.args", "fs.isDir.empty", "fs.isDir.memory") != 0)
        return -1;
#if defined(__EMSCRIPTEN__) && defined(FLAT_WITH_DBSL) && FLAT_WITH_DBSL
    {
        char resolved[4096];
        yes = flat_fs_is_dir(fs_resolve_project_path(p, resolved));
    }
#else
    yes = flat_fs_is_dir(p);
#endif
    free(p);
    fs_ok(ctx);
    return flat_value_set_bool(ctx->out, yes ? 1 : 0);
}

int flat_native_fs_mkdir(FlatNativeCtx *ctx) {
    char *p = NULL;
    size_t len = 0;
    const char *why = NULL;
    if (unary_path(ctx, &p, &len, "fs.mkdir.args", "fs.mkdir.empty", "fs.mkdir.memory") != 0)
        return -1;
#if defined(__EMSCRIPTEN__) && defined(FLAT_WITH_DBSL) && FLAT_WITH_DBSL
    {
        char resolved[4096];
        if (fs_is_project_sqlite_path(p, resolved)) {
            free(p);
            return fs_fail(ctx, "fs.mkdir.exists");
        }
    }
#endif
    if (flat_fs_mkdir(p, &why) != 0) {
        free(p);
        return fs_fail(ctx, why ? why : "fs.mkdir");
    }
    free(p);
    fs_ok(ctx);
    if (ctx->out) flat_value_set_null(ctx->out);
    return 0;
}

int flat_native_fs_remove(FlatNativeCtx *ctx) {
    char *p = NULL;
    size_t len = 0;
    const char *why = NULL;
    if (unary_path(ctx, &p, &len, "fs.remove.args", "fs.remove.empty", "fs.remove.memory") != 0)
        return -1;
#if defined(__EMSCRIPTEN__) && defined(FLAT_WITH_DBSL) && FLAT_WITH_DBSL
    {
        char resolved[4096];
        if (fs_is_project_sqlite_path(p, resolved)) {
            if (flat_dbsl_project_path_is_open(p) || flat_dbsl_project_path_is_file_open(p)) {
                free(p);
                return fs_fail(ctx, "fs.remove.busy");
            }
            if (flat_fs_remove(resolved, &why) != 0) {
                free(p);
                return fs_fail(ctx, why ? why : "fs.remove");
            }
            (void)flat_dbsl_unregister_project_path(p);
        } else {
            if (flat_dbsl_project_dir_has_children(p)) {
                free(p);
                return fs_fail(ctx, "fs.remove.not_empty");
            }
            if (flat_fs_remove(p, &why) != 0) {
                free(p);
                return fs_fail(ctx, why ? why : "fs.remove");
            }
        }
    }
#else
    if (flat_fs_remove(p, &why) != 0) {
        free(p);
        return fs_fail(ctx, why ? why : "fs.remove");
    }
#endif
    free(p);
    fs_ok(ctx);
    if (ctx->out) flat_value_set_null(ctx->out);
    return 0;
}

int flat_native_fs_list_dir(FlatNativeCtx *ctx) {
    char *p = NULL;
    size_t len = 0;
    char names[FLAT_FS_LIST_MAX][FLAT_FS_NAME_MAX];
    int n = 0, i;
    const char *why = NULL;
    FlatValue *items = NULL;
    uint32_t list_id;
    if (unary_path(ctx, &p, &len, "fs.listDir.args", "fs.listDir.empty", "fs.listDir.memory") !=
        0)
        return -1;
    if (flat_fs_list_dir(p, names, FLAT_FS_LIST_MAX, &n, &why) != 0) {
        free(p);
        return fs_fail(ctx, why ? why : "fs.listDir");
    }
#if defined(__EMSCRIPTEN__) && defined(FLAT_WITH_DBSL) && FLAT_WITH_DBSL
    if (fs_merge_sqlite_names(p, names, &n) != 0) {
        free(p);
        return fs_fail(ctx, "fs.listDir.limit");
    }
#endif
    free(p);
    if (n == 0) {
        if (flat_list_empty(ctx->coll, ctx->pool, &list_id) != 0)
            return fs_fail(ctx, "list.full");
        fs_ok(ctx);
        return flat_value_set_list(ctx->out, list_id);
    }
    items = (FlatValue *)calloc((size_t)n, sizeof *items);
    if (!items) return fs_fail(ctx, "fs.listDir.memory");
    for (i = 0; i < n; i++) {
        size_t sl = strlen(names[i]);
        if (sl <= FLAT_INLINE_STR_MAX) {
            if (flat_value_set_str_inline(&items[i], names[i], sl) != 0) {
                free(items);
                return fs_fail(ctx, "fs.listDir.memory");
            }
        } else {
            uint32_t ref;
            if (flat_pool_alloc_copy(ctx->pool, names[i], sl, &ref) != 0) {
                free(items);
                return fs_fail(ctx, "pool.full");
            }
            if (flat_value_set_str_ref(&items[i], ref) != 0) {
                free(items);
                return fs_fail(ctx, "fs.listDir.memory");
            }
        }
    }
    if (flat_list_build(ctx->coll, ctx->pool, items, n, &list_id) != 0) {
        free(items);
        return fs_fail(ctx, "list.full");
    }
    free(items);
    fs_ok(ctx);
    return flat_value_set_list(ctx->out, list_id);
}
