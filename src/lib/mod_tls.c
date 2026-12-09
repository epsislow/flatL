#include "flat_tls_native.h"
#include "flat_task_native.h"
#include "flat_native_util.h"
#include "flat_native_mods.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static int tls_native_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && why) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    return -1;
}
#if FLAT_WITH_TLS
static int tls_native_ok(FlatNativeCtx *ctx) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_OK;
    return 0;
}
static int tls_split_args(char *buf, char **parts, int max_parts, int *count) {
    char *start, *p, quote = 0;
    int depth = 0, n = 0, escaped = 0;
    if (!buf || !parts || !count || max_parts < 1) return -1;
    start = flat_native_trim(buf);
    if (!*start) return -1;
    parts[n++] = start;
    for (p = start; *p; ++p) {
        if (quote) {
            if (escaped) escaped = 0;
            else if (*p == '\\') escaped = 1;
            else if (*p == quote) quote = 0;
            continue;
        }
        if (*p == '\'' || *p == '\"') quote = *p;
        else if (*p == '(' || *p == '[' || *p == '{') depth++;
        else if (*p == ')' || *p == ']' || *p == '}') { if (--depth < 0) return -1; }
        else if (*p == ',' && depth == 0) {
            *p = '\0';
            if (n >= max_parts) return -1;
            start = flat_native_trim(p + 1);
            if (!*start) return -1;
            parts[n++] = start;
            p = start - 1;
        }
    }
    if (quote || depth) return -1;
    *count = n;
    return 0;
}
static int tls_parse_uint(FlatNativeCtx *ctx, const char *expr,
                          uint64_t min_value, uint64_t max_value, uint64_t *out) {
    FlatValue v;
    double n;
    memset(&v, 0, sizeof v);
    if (flat_native_parse_rhs(ctx, expr, &v) != 0 || v.tag != VAL_NUMBER) {
        flat_native_parse_rhs_release(ctx, &v);
        return -1;
    }
    n = flat_number_as_f64(&v);
    flat_native_parse_rhs_release(ctx, &v);
    if (!(n >= (double)min_value) || n > (double)max_value ||
        n != (double)(uint64_t)n) return -1;
    *out = (uint64_t)n;
    return 0;
}
static int tls_parse_string(FlatNativeCtx *ctx, const char *expr,
                            char *out, size_t capacity) {
    FlatValue value;
    int rc;
    memset(&value, 0, sizeof value);
    if (flat_native_parse_rhs(ctx, expr, &value) != 0) return -1;
    rc = flat_value_get_cstr(&value, ctx->pool, out, capacity);
    flat_native_parse_rhs_release(ctx, &value);
    return rc;
}

#endif

int flat_native_tls_connect(FlatNativeCtx *ctx) {
#if !FLAT_WITH_TLS
    return tls_native_fail(ctx, "tls.disabled");
#else
    char args[FGIR_MAX_LINE], *parts[5];
    char host[256], peer_hostname[256], ca_file[1024];
    uint64_t port = 0, timeout_ms = 10000, socket_id = 0, source_id = 0;
    int count = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tls_connect)
        return tls_native_fail(ctx, "tls.runtime");
    snprintf(args, sizeof args, "%s", ctx->inner);
    if (tls_split_args(args, parts, 5, &count) != 0 || count < 2 || count > 5 ||
        tls_parse_string(ctx, parts[0], host, sizeof host) != 0 || !host[0] ||
        tls_parse_uint(ctx, parts[1], 1, 65535, &port) != 0 ||
        (count >= 3 && tls_parse_uint(ctx, parts[2], 1, 300000, &timeout_ms) != 0))
        return tls_native_fail(ctx, "tls.connect.args");
    snprintf(peer_hostname, sizeof peer_hostname, "%s", host);
    ca_file[0] = '\0';
    if (count >= 4 && tls_parse_string(ctx, parts[3], peer_hostname,
                                       sizeof peer_hostname) != 0)
        return tls_native_fail(ctx, "tls.connect.peerHostname");
    if (count >= 5 && tls_parse_string(ctx, parts[4], ca_file, sizeof ca_file) != 0)
        return tls_native_fail(ctx, "tls.connect.caFile");
    if (!peer_hostname[0]) return tls_native_fail(ctx, "tls.connect.peerHostname");
    if (ctx->task_bridge->tls_connect(ctx->task_bridge->user, host,
            (uint16_t)port, (uint32_t)timeout_ms, peer_hostname,
            ca_file[0] ? ca_file : NULL, &socket_id, &source_id) != 0 ||
        !socket_id || !source_id)
        return tls_native_fail(ctx, "tls.connect.failed");
    tls_native_ok(ctx);
    return flat_value_set_number(ctx->out, (double)socket_id);
#endif
}


int flat_native_tls_listen(FlatNativeCtx *ctx) {
#if !FLAT_WITH_TLS
    return tls_native_fail(ctx, "tls.disabled");
#else
    char args[FGIR_MAX_LINE], *parts[5];
    char host[256], certificate_file[1024], private_key_file[1024];
    uint64_t port = 0, backlog = 128, listener_id = 0, source_id = 0;
    uint16_t bound_port = 0;
    int count = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tls_listen)
        return tls_native_fail(ctx, "tls.runtime");
    snprintf(args, sizeof args, "%s", ctx->inner);
    if (tls_split_args(args, parts, 5, &count) != 0 || count < 4 || count > 5 ||
        tls_parse_string(ctx, parts[0], host, sizeof host) != 0 || !host[0] ||
        tls_parse_uint(ctx, parts[1], 0, 65535, &port) != 0 ||
        tls_parse_string(ctx, parts[2], certificate_file, sizeof certificate_file) != 0 ||
        !certificate_file[0] ||
        tls_parse_string(ctx, parts[3], private_key_file, sizeof private_key_file) != 0 ||
        !private_key_file[0] ||
        (count == 5 && tls_parse_uint(ctx, parts[4], 1, 1024, &backlog) != 0))
        return tls_native_fail(ctx, "tls.listen.args");
    if (ctx->task_bridge->tls_listen(ctx->task_bridge->user, host,
            (uint16_t)port, (int)backlog, certificate_file, private_key_file,
            &listener_id, &source_id, &bound_port) != 0 ||
        !listener_id || !source_id)
        return tls_native_fail(ctx, "tls.listen.failed");
    tls_native_ok(ctx);
    return flat_value_set_number(ctx->out, (double)listener_id);
#endif
}
