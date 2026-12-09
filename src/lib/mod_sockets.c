#include "flat_sockets_native.h"
#include "flat_task_native.h"
#include "flat_native_util.h"
#include "flat_native_mods.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>

static int sockets_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && why) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    return -1;
}
static int sockets_ok(FlatNativeCtx *ctx) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_OK;
    return 0;
}
static int split_args(char *buf, char **parts, int max_parts, int *count) {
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
        if (*p == '\'' || *p == '"') quote = *p;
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
static int parse_uint(FlatNativeCtx *ctx, const char *expr, uint64_t min_value,
                      uint64_t max_value, uint64_t *out) {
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
static int parse_id(FlatNativeCtx *ctx, const char *expr, uint64_t *out) {
    return parse_uint(ctx, expr, 1, 9007199254740991ULL, out);
}
static int parse_payload(FlatNativeCtx *ctx, const char *expr,
                         const unsigned char **data, size_t *length,
                         FlatValue *value) {
    const uint8_t *p;
    memset(value, 0, sizeof *value);
    if (flat_native_parse_rhs(ctx, expr, value) != 0) return -1;
    if (value->tag == VAL_STR_INLINE) {
        p = (const uint8_t *)value->u.ins.bytes;
        *length = value->u.ins.len;
    } else if (value->tag == VAL_STR_REF) {
        p = flat_pool_read(ctx->pool, value->u.ref_id, length);
        if (!p) {
            flat_native_parse_rhs_release(ctx, value);
            return -1;
        }
    } else {
        flat_native_parse_rhs_release(ctx, value);
        return -1;
    }
    *data = p;
    return 0;
}
static int parse_string(FlatNativeCtx *ctx, const char *expr, char *out, size_t cap) {
    FlatValue v;
    int rc;
    memset(&v, 0, sizeof v);
    if (flat_native_parse_rhs(ctx, expr, &v) != 0) return -1;
    rc = flat_value_get_cstr(&v, ctx->pool, out, cap);
    flat_native_parse_rhs_release(ctx, &v);
    return rc;
}
#if FLAT_WITH_HTTP
static int sockets_utf8_valid(const unsigned char *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        unsigned c = s[i++], need;
        uint32_t cp;
        if (c < 0x80) continue;
        if (c >= 0xc2 && c <= 0xdf) { need = 1; cp = c & 31u; }
        else if (c >= 0xe0 && c <= 0xef) { need = 2; cp = c & 15u; }
        else if (c >= 0xf0 && c <= 0xf4) { need = 3; cp = c & 7u; }
        else return 0;
        if (i + need > n) return 0;
        while (need--) {
            unsigned d = s[i++];
            if ((d & 0xc0u) != 0x80u) return 0;
            cp = (cp << 6) | (d & 0x3fu);
        }
        if (cp > 0x10ffffu || (cp >= 0xd800u && cp <= 0xdfffu) ||
            cp < 0x80u || (cp < 0x800u && c >= 0xe0) ||
            (cp < 0x10000u && c >= 0xf0)) return 0;
    }
    return 1;
}
#endif

#if FLAT_WITH_HTTP
int flat_native_sockets_ws_supported(FlatNativeCtx *ctx) {
    int supported;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->task_bridge ||
        !ctx->task_bridge->socket_supported) return sockets_fail(ctx, "sockets.runtime");
    supported = ctx->task_bridge->socket_supported(ctx->task_bridge->user);
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, supported != 0);
}
int flat_native_sockets_ws_connect(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[3], url[2048];
    uint64_t id = 0, timeout_ms = 10000, max_frame_bytes = 1024u * 1024u;
    int count = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_connect) return sockets_fail(ctx, "sockets.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 3, &count) != 0 || count < 1 || count > 3 ||
        parse_string(ctx, parts[0], url, sizeof url) != 0 || !url[0] ||
        (count >= 2 && parse_uint(ctx, parts[1], 1, 86400000, &timeout_ms) != 0) ||
        (count >= 3 && parse_uint(ctx, parts[2], 1, 1073741824ULL, &max_frame_bytes) != 0))
        return sockets_fail(ctx, "sockets.wsConnect.args");
    if (ctx->task_bridge->socket_connect(ctx->task_bridge->user, url,
            (long)timeout_ms, (size_t)max_frame_bytes, &id) != 0 || !id)
        return sockets_fail(ctx, "sockets.wsConnect.failed");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)id);
}
/* Secure WebSocket client entry point. The underlying WebSocket transport
 * already negotiates TLS for wss:// URLs (libcurl on native hosts and the
 * browser WebSocket implementation in WASM). Keep the scheme check here so
 * the wss module cannot silently create a clear-text ws:// connection. */
int flat_native_wss_connect(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[3], url[2048];
    uint64_t id = 0, timeout_ms = 10000, max_frame_bytes = 1024u * 1024u;
    int count = 0;
    if (!ctx || !ctx->inner || !ctx->out)
        return sockets_fail(ctx, "wss.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 3, &count) != 0 || count < 1 || count > 3 ||
        parse_string(ctx, parts[0], url, sizeof url) != 0 || !url[0] ||
        strncmp(url, "wss://", 6) != 0 || !url[6] || url[6] == '/' ||
        (count >= 2 && parse_uint(ctx, parts[1], 1, 86400000, &timeout_ms) != 0) ||
        (count >= 3 && parse_uint(ctx, parts[2], 1, 1073741824ULL, &max_frame_bytes) != 0))
        return sockets_fail(ctx, "wss.connect.args");
    if (!ctx->task_bridge || !ctx->task_bridge->socket_connect)
        return sockets_fail(ctx, "wss.runtime");
    if (ctx->task_bridge->socket_connect(ctx->task_bridge->user, url,
            (long)timeout_ms, (size_t)max_frame_bytes, &id) != 0 || !id)
        return sockets_fail(ctx, "wss.connect.failed");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_wss_listen(FlatNativeCtx *ctx) {
#if !FLAT_WITH_TLS
    return sockets_fail(ctx, "wss.tls.disabled");
#else
    char buf[FGIR_MAX_LINE], *parts[5];
    char host[256], certificate_file[1024], private_key_file[1024];
    uint64_t port = 0, backlog = 128, listener_id = 0;
    uint16_t bound_port = 0;
    int count = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->wss_listen)
        return sockets_fail(ctx, "wss.listen.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 5, &count) != 0 || count < 4 || count > 5 ||
        parse_string(ctx, parts[0], host, sizeof host) != 0 || !host[0] ||
        parse_uint(ctx, parts[1], 0, 65535, &port) != 0 ||
        parse_string(ctx, parts[2], certificate_file, sizeof certificate_file) != 0 ||
        !certificate_file[0] ||
        parse_string(ctx, parts[3], private_key_file, sizeof private_key_file) != 0 ||
        !private_key_file[0] ||
        (count == 5 && parse_uint(ctx, parts[4], 1, 1024, &backlog) != 0))
        return sockets_fail(ctx, "wss.listen.args");
    if (ctx->task_bridge->wss_listen(ctx->task_bridge->user, host,
            (uint16_t)port, (int)backlog, certificate_file, private_key_file,
            &listener_id, &bound_port) != 0 || !listener_id)
        return sockets_fail(ctx, "wss.listen.failed");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)listener_id);
#endif
}

int flat_native_sockets_ws_send(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2], message[FGIR_MAX_LINE];
    uint64_t id;
    int count = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_send) return sockets_fail(ctx, "sockets.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 2, &count) != 0 || count != 2 ||
        parse_id(ctx, parts[0], &id) != 0 ||
        parse_string(ctx, parts[1], message, sizeof message) != 0)
        return sockets_fail(ctx, "sockets.wsSend.args");
    if (ctx->task_bridge->socket_send(ctx->task_bridge->user, id, 1,
            message, strlen(message)) != 0)
        return sockets_fail(ctx, "sockets.wsSend.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}
int flat_native_sockets_ws_send_binary(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2];
    uint64_t id;
    const unsigned char *data = NULL;
    size_t length = 0;
    FlatValue payload;
    int count = 0, rc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_send) return sockets_fail(ctx, "sockets.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 2, &count) != 0 || count != 2 ||
        parse_id(ctx, parts[0], &id) != 0 ||
        parse_payload(ctx, parts[1], &data, &length, &payload) != 0)
        return sockets_fail(ctx, "sockets.wsSendBinary.args");
    rc = ctx->task_bridge->socket_send(ctx->task_bridge->user, id, 2, data, length);
    flat_native_parse_rhs_release(ctx, &payload);
    if (rc != 0) return sockets_fail(ctx, "sockets.wsSendBinary.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}
int flat_native_sockets_ws_close(FlatNativeCtx *ctx) {
    uint64_t id;
    if (!ctx || !ctx->inner || !ctx->task_bridge || !ctx->task_bridge->socket_close ||
        parse_id(ctx, ctx->inner, &id) != 0)
        return sockets_fail(ctx, "sockets.wsClose.args");
    if (ctx->task_bridge->socket_close(ctx->task_bridge->user, id) != 0)
        return sockets_fail(ctx, "sockets.wsClose.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}

/* The listener ID is returned as a number; port 0 requests an ephemeral port.
 * The actual bound port is exposed by the host API for now. */
int flat_native_sockets_ws_listen(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[3], host[256];
    uint64_t port, backlog = 128, id = 0;
    uint16_t bound_port = 0;
    int count = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_listen) return sockets_fail(ctx, "sockets.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 3, &count) != 0 || count < 2 || count > 3 ||
        parse_string(ctx, parts[0], host, sizeof host) != 0 || !host[0] ||
        parse_uint(ctx, parts[1], 0, 65535, &port) != 0 ||
        (count == 3 && parse_uint(ctx, parts[2], 1, 1024, &backlog) != 0))
        return sockets_fail(ctx, "sockets.wsListen.args");
    if (ctx->task_bridge->socket_listen(ctx->task_bridge->user, host, (uint16_t)port,
        (int)backlog, &id, &bound_port) != 0 || !id)
        return sockets_fail(ctx, "sockets.wsListen.failed");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)id);
}
int flat_native_sockets_ws_stop(FlatNativeCtx *ctx) {
    uint64_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_stop || parse_id(ctx, ctx->inner, &id) != 0)
        return sockets_fail(ctx, "sockets.wsStop.args");
    if (ctx->task_bridge->socket_stop(ctx->task_bridge->user, id) != 0)
        return sockets_fail(ctx, "sockets.wsStop.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}


/* Resolve the stable event source for a listener. The source publishes one
 * "connection" event per completed HTTP Upgrade handshake. */
int flat_native_sockets_ws_source(FlatNativeCtx *ctx) {
    uint64_t listener_id = 0, source_id = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_listener_source ||
        parse_id(ctx, ctx->inner, &listener_id) != 0)
        return sockets_fail(ctx, "sockets.wsSource.args");
    if (ctx->task_bridge->socket_listener_source(ctx->task_bridge->user,
                                                  listener_id, &source_id) != 0 || !source_id)
        return sockets_fail(ctx, "sockets.wsSource.listener");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)source_id);
}

/* Server sends are deliberately queued and nonblocking. Backpressure is a
 * normal result (false); invalid/closed peers remain native errors. */
static int sockets_server_send_common(FlatNativeCtx *ctx, int opcode,
                                      const char *args_error, const char *send_error) {
    char buf[FGIR_MAX_LINE], *parts[2];
    uint64_t peer_id = 0;
    const unsigned char *data = NULL;
    size_t length = 0;
    FlatValue payload;
    int count = 0, rc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_server_send) return sockets_fail(ctx, "sockets.runtime");
    memset(&payload, 0, sizeof payload);
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 2, &count) != 0 || count != 2 ||
        parse_id(ctx, parts[0], &peer_id) != 0 ||
        parse_payload(ctx, parts[1], &data, &length, &payload) != 0) {
        flat_native_parse_rhs_release(ctx, &payload);
        return sockets_fail(ctx, args_error);
    }
    if (opcode == 1 && !sockets_utf8_valid(data, length)) {
        flat_native_parse_rhs_release(ctx, &payload);
        return sockets_fail(ctx, args_error);
    }
    rc = ctx->task_bridge->socket_server_send(ctx->task_bridge->user, peer_id,
                                               opcode, data, length);
    flat_native_parse_rhs_release(ctx, &payload);
    if (rc < 0) return sockets_fail(ctx, send_error);
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, rc == 0);
}
int flat_native_sockets_ws_server_send(FlatNativeCtx *ctx) {
    return sockets_server_send_common(ctx, 1, "sockets.wsServerSend.args",
                                      "sockets.wsServerSend.failed");
}
int flat_native_sockets_ws_server_send_binary(FlatNativeCtx *ctx) {
    return sockets_server_send_common(ctx, 2, "sockets.wsServerSendBinary.args",
                                      "sockets.wsServerSendBinary.failed");
}
int flat_native_sockets_ws_server_close(FlatNativeCtx *ctx) {
    uint64_t peer_id = 0;
    int rc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_server_close || parse_id(ctx, ctx->inner, &peer_id) != 0)
        return sockets_fail(ctx, "sockets.wsServerClose.args");
    rc = ctx->task_bridge->socket_server_close(ctx->task_bridge->user, peer_id);
    if (rc < 0) return sockets_fail(ctx, "sockets.wsServerClose.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, rc == 0);
}
int flat_native_sockets_ws_server_close_all(FlatNativeCtx *ctx) {
    uint64_t listener_id = 0;
    int rc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_server_close_all ||
        parse_id(ctx, ctx->inner, &listener_id) != 0)
        return sockets_fail(ctx, "sockets.wsServerCloseAll.args");
    rc = ctx->task_bridge->socket_server_close_all(ctx->task_bridge->user, listener_id);
    if (rc < 0) return sockets_fail(ctx, "sockets.wsServerCloseAll.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, rc == 0);
}

static int sockets_state_value(FlatNativeCtx *ctx, int state, int peer) {
    static const char *peer_states[] = { "unknown", "handshaking", "open", "closing", "closed", "failed" };
    static const char *listener_states[] = { "unknown", "listening", "closing", "closed" };
    const char *value;
    if (peer) value = state >= 0 && state <= 5 ? peer_states[state] : "unknown";
    else value = state >= 0 && state <= 3 ? listener_states[state] : "unknown";
    sockets_ok(ctx);
    return flat_value_set_str_inline(ctx->out, value, strlen(value));
}
int flat_native_sockets_ws_peer_state(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    int state;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_server_peer_state || parse_id(ctx, ctx->inner, &id) != 0)
        return sockets_fail(ctx, "sockets.wsPeerState.args");
    state = ctx->task_bridge->socket_server_peer_state(ctx->task_bridge->user, id);
    return sockets_state_value(ctx, state, 1);
}
int flat_native_sockets_ws_listener_state(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    int state;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->socket_server_listener_state || parse_id(ctx, ctx->inner, &id) != 0)
        return sockets_fail(ctx, "sockets.wsListenerState.args");
    state = ctx->task_bridge->socket_server_listener_state(ctx->task_bridge->user, id);
    return sockets_state_value(ctx, state, 0);
}

int flat_native_sockets_ws_listener_peers(FlatNativeCtx *ctx) {
    uint64_t listener_id = 0, *ids = NULL; size_t count = 0, i;
    FlatValue *items = NULL; uint32_t list_id = 0; int rc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->coll || !ctx->pool || !ctx->task_bridge ||
        !ctx->task_bridge->socket_server_listener_peers ||
        parse_id(ctx, ctx->inner, &listener_id) != 0)
        return sockets_fail(ctx, "sockets.wsListenerPeers.args");
    rc = ctx->task_bridge->socket_server_listener_peers(ctx->task_bridge->user, listener_id, &ids, &count);
    if (rc != 0 || count > 1000000u) { free(ids); return sockets_fail(ctx, "sockets.wsListenerPeers.failed"); }
    if (count) {
        items = (FlatValue *)calloc(count, sizeof *items);
        if (!items) { free(ids); return sockets_fail(ctx, "sockets.wsListenerPeers.memory"); }
        for (i = 0; i < count; ++i) flat_value_set_number(&items[i], (double)ids[i]);
    }
    free(ids);
    rc = flat_list_build(ctx->coll, ctx->pool, items, (int)count, &list_id);
    free(items);
    if (rc != 0) return sockets_fail(ctx, "sockets.wsListenerPeers.memory");
    sockets_ok(ctx);
    return flat_value_set_list(ctx->out, list_id);
}

#endif /* FLAT_WITH_HTTP */

/* Nonblocking TCP client connect. Numeric IPv4/IPv6 addresses start directly;
 * hostnames enter the runtime's bounded asynchronous resolver queue. */
int flat_native_sockets_tcp_connect(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[3], host[256];
    uint64_t port = 0, timeout_ms = 10000, socket_id = 0, source_id = 0;
    int count = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_connect) return sockets_fail(ctx, "sockets.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 3, &count) != 0 || count < 2 || count > 3 ||
        parse_string(ctx, parts[0], host, sizeof host) != 0 || !host[0] ||
        parse_uint(ctx, parts[1], 1, 65535, &port) != 0 ||
        (count == 3 && parse_uint(ctx, parts[2], 1, 300000, &timeout_ms) != 0))
        return sockets_fail(ctx, "sockets.tcpConnect.args");
    if (ctx->task_bridge->tcp_connect(ctx->task_bridge->user, host, (uint16_t)port,
            (uint32_t)timeout_ms, &socket_id, &source_id) != 0 || !socket_id || !source_id)
        return sockets_fail(ctx, "sockets.tcpConnect.failed");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)socket_id);
}
int flat_native_sockets_tcp_peer_source(FlatNativeCtx *ctx) {
    uint64_t socket_id = 0, source_id = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_peer_source ||
        parse_id(ctx, ctx->inner, &socket_id) != 0)
        return sockets_fail(ctx, "sockets.tcpPeerSource.args");
    if (ctx->task_bridge->tcp_peer_source(ctx->task_bridge->user, socket_id, &source_id) != 0 ||
        !source_id) return sockets_fail(ctx, "sockets.tcpPeerSource.peer");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)source_id);
}

/* Raw TCP server API. Unlike WebSocket messages, TCP payloads are byte streams;
 * tcpSend therefore accepts any FlatL string and preserves embedded NUL bytes. */
int flat_native_sockets_tcp_listen(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[3], host[256];
    uint64_t port = 0, backlog = 128, listener_id = 0, source_id = 0;
    uint16_t bound_port = 0;
    int count = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_listen) return sockets_fail(ctx, "sockets.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 3, &count) != 0 || count < 2 || count > 3 ||
        parse_string(ctx, parts[0], host, sizeof host) != 0 || !host[0] ||
        parse_uint(ctx, parts[1], 0, 65535, &port) != 0 ||
        (count == 3 && parse_uint(ctx, parts[2], 1, 1024, &backlog) != 0))
        return sockets_fail(ctx, "sockets.tcpListen.args");
    if (ctx->task_bridge->tcp_listen(ctx->task_bridge->user, host, (uint16_t)port,
            (int)backlog, &listener_id, &source_id, &bound_port) != 0 ||
        !listener_id || !source_id)
        return sockets_fail(ctx, "sockets.tcpListen.failed");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)listener_id);
}
int flat_native_sockets_tcp_source(FlatNativeCtx *ctx) {
    uint64_t listener_id = 0, source_id = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_listener_source || parse_id(ctx, ctx->inner, &listener_id) != 0)
        return sockets_fail(ctx, "sockets.tcpSource.args");
    if (ctx->task_bridge->tcp_listener_source(ctx->task_bridge->user, listener_id, &source_id) != 0 || !source_id)
        return sockets_fail(ctx, "sockets.tcpSource.listener");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)source_id);
}
int flat_native_sockets_tcp_stop(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_stop || parse_id(ctx, ctx->inner, &id) != 0)
        return sockets_fail(ctx, "sockets.tcpStop.args");
    if (ctx->task_bridge->tcp_stop(ctx->task_bridge->user, id) != 0)
        return sockets_fail(ctx, "sockets.tcpStop.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}
int flat_native_sockets_tcp_send(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2];
    uint64_t peer_id = 0;
    const unsigned char *data = NULL;
    size_t length = 0;
    FlatValue payload;
    int count = 0, rc;
    memset(&payload, 0, sizeof payload);
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_send) return sockets_fail(ctx, "sockets.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 2, &count) != 0 || count != 2 ||
        parse_id(ctx, parts[0], &peer_id) != 0 ||
        parse_payload(ctx, parts[1], &data, &length, &payload) != 0) {
        flat_native_parse_rhs_release(ctx, &payload);
        return sockets_fail(ctx, "sockets.tcpSend.args");
    }
    rc = ctx->task_bridge->tcp_send(ctx->task_bridge->user, peer_id, data, length);
    flat_native_parse_rhs_release(ctx, &payload);
    if (rc < 0) return sockets_fail(ctx, "sockets.tcpSend.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, rc == 0);
}
int flat_native_sockets_tcp_shutdown_write(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_shutdown_write || parse_id(ctx, ctx->inner, &id) != 0)
        return sockets_fail(ctx, "sockets.tcpShutdownWrite.args");
    if (ctx->task_bridge->tcp_shutdown_write(ctx->task_bridge->user, id) != 0)
        return sockets_fail(ctx, "sockets.tcpShutdownWrite.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}
int flat_native_sockets_tcp_close(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_close || parse_id(ctx, ctx->inner, &id) != 0)
        return sockets_fail(ctx, "sockets.tcpClose.args");
    if (ctx->task_bridge->tcp_close(ctx->task_bridge->user, id) != 0)
        return sockets_fail(ctx, "sockets.tcpClose.failed");
    sockets_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}
static int sockets_tcp_state_value(FlatNativeCtx *ctx, int state, int peer) {
    const char *value;
    if (peer) value = state == 1 ? "open" : state == 2 ? "read-eof" : state == 3 ? "connecting" : "unknown";
    else value = state == 1 ? "listening" : state == 2 ? "stopped" : "unknown";
    sockets_ok(ctx);
    return flat_value_set_str_inline(ctx->out, value, strlen(value));
}
int flat_native_sockets_tcp_peer_state(FlatNativeCtx *ctx) {
    uint64_t id = 0; int state;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_peer_state || parse_id(ctx, ctx->inner, &id) != 0)
        return sockets_fail(ctx, "sockets.tcpPeerState.args");
    state = ctx->task_bridge->tcp_peer_state(ctx->task_bridge->user, id);
    return sockets_tcp_state_value(ctx, state, 1);
}
int flat_native_sockets_tcp_listener_state(FlatNativeCtx *ctx) {
    uint64_t id = 0; int state;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_listener_state || parse_id(ctx, ctx->inner, &id) != 0)
        return sockets_fail(ctx, "sockets.tcpListenerState.args");
    state = ctx->task_bridge->tcp_listener_state(ctx->task_bridge->user, id);
    return sockets_tcp_state_value(ctx, state, 0);
}
int flat_native_sockets_tcp_bound_port(FlatNativeCtx *ctx) {
    uint64_t listener_id = 0; uint16_t port = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge ||
        !ctx->task_bridge->tcp_listener_port || parse_id(ctx, ctx->inner, &listener_id) != 0)
        return sockets_fail(ctx, "sockets.tcpBoundPort.args");
    if (ctx->task_bridge->tcp_listener_port(ctx->task_bridge->user, listener_id, &port) != 0)
        return sockets_fail(ctx, "sockets.tcpBoundPort.listener");
    sockets_ok(ctx);
    return flat_value_set_number(ctx->out, (double)port);
}

/* Raw UDP preserves one datagram per receive event. A false send result means
 * the local nonblocking socket could not accept this datagram at this time. */
int flat_native_sockets_udp_bind(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[2], host[256];
    uint64_t port = 0, id = 0, source = 0; uint16_t bound = 0; int count = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge || !ctx->task_bridge->udp_bind) return sockets_fail(ctx, "sockets.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 2, &count) != 0 || count != 2 || parse_string(ctx, parts[0], host, sizeof host) != 0 || parse_uint(ctx, parts[1], 0, 65535, &port) != 0)
        return sockets_fail(ctx, "sockets.udpBind.args");
    if (ctx->task_bridge->udp_bind(ctx->task_bridge->user, host, (uint16_t)port, &id, &source, &bound) != 0 || !id || !source) return sockets_fail(ctx, "sockets.udpBind.failed");
    sockets_ok(ctx); return flat_value_set_number(ctx->out, (double)id);
}
int flat_native_sockets_udp_source(FlatNativeCtx *ctx) {
    uint64_t id = 0, source = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge || !ctx->task_bridge->udp_source || parse_id(ctx, ctx->inner, &id) != 0) return sockets_fail(ctx, "sockets.udpSource.args");
    if (ctx->task_bridge->udp_source(ctx->task_bridge->user, id, &source) != 0 || !source) return sockets_fail(ctx, "sockets.udpSource.socket");
    sockets_ok(ctx); return flat_value_set_number(ctx->out, (double)source);
}
int flat_native_sockets_udp_bound_port(FlatNativeCtx *ctx) {
    uint64_t id = 0; uint16_t port = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge || !ctx->task_bridge->udp_bound_port || parse_id(ctx, ctx->inner, &id) != 0) return sockets_fail(ctx, "sockets.udpBoundPort.args");
    if (ctx->task_bridge->udp_bound_port(ctx->task_bridge->user, id, &port) != 0) return sockets_fail(ctx, "sockets.udpBoundPort.socket");
    sockets_ok(ctx); return flat_value_set_number(ctx->out, (double)port);
}
int flat_native_sockets_udp_send_to(FlatNativeCtx *ctx) {
    char buf[FGIR_MAX_LINE], *parts[4], host[256]; uint64_t id = 0, port = 0;
    const unsigned char *data = NULL; size_t length = 0; FlatValue payload; int count = 0, rc;
    memset(&payload, 0, sizeof payload);
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge || !ctx->task_bridge->udp_send_to) return sockets_fail(ctx, "sockets.runtime");
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    if (split_args(buf, parts, 4, &count) != 0 || count != 4 || parse_id(ctx, parts[0], &id) != 0 || parse_string(ctx, parts[1], host, sizeof host) != 0 || parse_uint(ctx, parts[2], 1, 65535, &port) != 0 || parse_payload(ctx, parts[3], &data, &length, &payload) != 0) {
        flat_native_parse_rhs_release(ctx, &payload); return sockets_fail(ctx, "sockets.udpSendTo.args");
    }
    rc = ctx->task_bridge->udp_send_to(ctx->task_bridge->user, id, host, (uint16_t)port, data, length);
    flat_native_parse_rhs_release(ctx, &payload);
    if (rc < 0) return sockets_fail(ctx, "sockets.udpSendTo.failed");
    sockets_ok(ctx); return flat_value_set_bool(ctx->out, rc == 0);
}
int flat_native_sockets_udp_close(FlatNativeCtx *ctx) {
    uint64_t id = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge || !ctx->task_bridge->udp_close || parse_id(ctx, ctx->inner, &id) != 0) return sockets_fail(ctx, "sockets.udpClose.args");
    if (ctx->task_bridge->udp_close(ctx->task_bridge->user, id) != 0) return sockets_fail(ctx, "sockets.udpClose.failed");
    sockets_ok(ctx); return flat_value_set_bool(ctx->out, 1);
}
int flat_native_sockets_udp_state(FlatNativeCtx *ctx) {
    uint64_t id = 0; int state;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->task_bridge || !ctx->task_bridge->udp_state || parse_id(ctx, ctx->inner, &id) != 0) return sockets_fail(ctx, "sockets.udpState.args");
    state = ctx->task_bridge->udp_state(ctx->task_bridge->user, id);
    sockets_ok(ctx); return flat_value_set_str_inline(ctx->out, state == 1 ? "bound" : "unknown", state == 1 ? 5 : 7);
}
