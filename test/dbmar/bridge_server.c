#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdint.h>
#include <inttypes.h>
#include "flat_dbmar_manager.h"

#define BRIDGE_MAX_HEADER 8192u
#define BRIDGE_MAX_BODY 65536u
#define BRIDGE_DEFAULT_PORT 8765u
#define BRIDGE_MAX_BODY 65536u

static FlatDbmarManager g_manager;

static volatile sig_atomic_t g_stop;
static int g_server_fd = -1;
static void on_signal(int sig) { (void)sig; g_stop = 1; if (g_server_fd >= 0) close(g_server_fd); }

static int send_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t k = send(fd, p, n, 0);
        if (k < 0) { if (errno == EINTR) continue; return -1; }
        if (k == 0) return -1;
        p += (size_t)k; n -= (size_t)k;
    }
    return 0;
}

static int header_end(const char *p, size_t n) {
    size_t i;
    if (n < 4) return 0;
    for (i = 3; i < n; ++i)
        if (p[i-3] == '\r' && p[i-2] == '\n' && p[i-1] == '\r' && p[i] == '\n')
            return (int)(i + 1);
    return 0;
}

static int token_matches(const char *headers, const char *token) {
    const char *p = headers;
    const size_t want = strlen(token);
    while ((p = strstr(p, "\r\n")) != NULL) {
        p += 2;
        if (strncasecmp(p, "Authorization:", 14) == 0) {
            const char *v = p + 14;
            while (*v == ' ' || *v == '\t') ++v;
            if (strncasecmp(v, "Bearer ", 7) != 0) return 0;
            v += 7;
            return strncmp(v, token, want) == 0 && (v[want] == '\r' || v[want] == '\n');
        }
    }
    return 0;
}

static void reply(int fd, int status, const char *reason, const char *body) {
    char h[512];
    int n = snprintf(h, sizeof(h),
        "HTTP/1.1 %d %s\r\nContent-Type: application/json; charset=utf-8\r\n"
        "Content-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n",
        status, reason, strlen(body));
    if (n > 0 && (size_t)n < sizeof(h)) {
        (void)send_all(fd, h, (size_t)n);
        (void)send_all(fd, body, strlen(body));
    }
}

static int json_string(const char *json, const char *key, char *out, size_t cap) {
    char needle[80]; const char *p; size_t n = 0;
    if (snprintf(needle, sizeof(needle), "\"%s\"", key) >= (int)sizeof(needle)) return -1;
    p = strstr(json, needle); if (!p) return -1; p += strlen(needle);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != ':') return -1;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != '"') return -1;
    while (*p && *p != '"') {
        unsigned char c = (unsigned char)*p++;
        if (c == '\\') {
            c = (unsigned char)*p++;
            if (c == 'n') c = '\n'; else if (c == 'r') c = '\r'; else if (c == 't') c = '\t';
            else if (c != '"' && c != '\\' && c != '/') return -1;
        }
        if (c < 0x20 || n + 1 >= cap) return -1;
        out[n++] = (char)c;
    }
    if (*p != '"') return -1;
    out[n] = '\0'; return 0;
}

static int json_u64(const char *json, const char *key, uint64_t *out) {
    char needle[80]; const char *p; char *end; unsigned long long v;
    if (snprintf(needle, sizeof(needle), "\"%s\"", key) >= (int)sizeof(needle)) return -1;
    p = strstr(json, needle); if (!p) return -1; p += strlen(needle);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != ':') return -1;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p < '0' || *p > '9') return -1;
    errno = 0; v = strtoull(p, &end, 10); if (errno || end == p) return -1;
    *out = (uint64_t)v; return 0;
}

static void reply_json(int fd, int status, const char *reason, const char *body) {
    reply(fd, status, reason, body);
}

static void handle_client(int fd, const char *token) {
    char headers[BRIDGE_MAX_HEADER + 1], body[BRIDGE_MAX_BODY + 1];
    size_t used = 0, body_len = 0; int end = 0; char method[8] = {0}, path[128] = {0};
    size_t content_len = 0; const char *cl;
    while (used < BRIDGE_MAX_HEADER && !end) {
        ssize_t n = recv(fd, headers + used, BRIDGE_MAX_HEADER - used, 0);
        if (n < 0) { if (errno == EINTR) continue; return; }
        if (n == 0) return;
        used += (size_t)n; headers[used] = '\0'; end = header_end(headers, used);
    }
    if (!end) { reply(fd, 431, "Request Header Fields Too Large", "{\"ok\":false,\"error\":\"headers-too-large\"}"); return; }
    if (sscanf(headers, "%7s %127s", method, path) != 2) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"bad-request\"}"); return; }
    if (strcmp(method, "GET") == 0 && strcmp(path, "/health") == 0) {
        reply(fd, 200, "OK", "{\"service\":\"dbmar-bridge\",\"protocol\":1,\"state\":\"ready\"}"); return;
    }
    if (!token_matches(headers, token)) { reply(fd, 401, "Unauthorized", "{\"ok\":false,\"error\":\"unauthorized\"}"); return; }
    if (strcmp(method, "POST") != 0 || strcmp(path, "/v1") != 0) {
        reply(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"not-found\"}"); return;
    }
    cl = headers;
    while (*cl && strncasecmp(cl, "\r\nContent-Length:", 17) != 0) ++cl;
    if (!*cl) cl = NULL;
    if (!cl) { reply(fd, 411, "Length Required", "{\"ok\":false,\"error\":\"content-length-required\"}"); return; }
    cl += 17; while (*cl == ' ' || *cl == '\t') ++cl;
    { char *ep; unsigned long v = strtoul(cl, &ep, 10); if (ep == cl || v > BRIDGE_MAX_BODY) { reply(fd, 413, "Payload Too Large", "{\"ok\":false,\"error\":\"body-too-large\"}"); return; } content_len = (size_t)v; }
    /* Preserve any body bytes already read after the header terminator. */
    {
        size_t already = used - (size_t)end;
        if (already > content_len) already = content_len;
        if (already) memcpy(body, headers + end, already);
        body_len = already;
        while (body_len < content_len) {
            ssize_t n = recv(fd, body + body_len, content_len - body_len, 0);
            if (n < 0) { if (errno == EINTR) continue; return; }
            if (n == 0) return;
            body_len += (size_t)n;
        }
        body[body_len] = '\0';
    }
    {
        char op[16], value[BRIDGE_MAX_BODY + 1], err[1024] = {0}, out[1400];
        uint64_t id; int rc;
        if (json_string(body, "op", op, sizeof(op)) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid-json-op\"}"); return; }
        if (strcmp(op, "open") == 0) {
            if (json_string(body, "dsn", value, sizeof(value)) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-dsn\"}"); return; }
            rc = flat_dbmar_manager_open(&g_manager, value, &id, err, sizeof(err));
            if (rc != 0) { snprintf(out, sizeof(out), "{\"ok\":false,\"error\":\"dbmar-open-failed\"}"); reply_json(fd, 400, "Bad Request", out); return; }
            snprintf(out, sizeof(out), "{\"ok\":true,\"dbid\":\"%" PRIu64 "\"}", id); reply_json(fd, 200, "OK", out); return;
        }
        if (strcmp(op, "close") == 0) {
            if (json_u64(body, "dbid", &id) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-dbid\"}"); return; }
            rc = flat_dbmar_manager_close(&g_manager, id, err, sizeof(err));
            if (rc != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"dbmar-close-failed\"}"); return; }
            reply(fd, 200, "OK", "{\"ok\":true}"); return;
        }
        if (strcmp(op, "exec") == 0) {
            if (json_u64(body, "dbid", &id) != 0 || json_string(body, "sql", value, sizeof(value)) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-dbid-or-sql\"}"); return; }
            rc = flat_dbmar_manager_exec(&g_manager, id, value, err, sizeof(err));
            if (rc != 0) { snprintf(out, sizeof(out), "{\"ok\":false,\"error\":\"dbmar-exec-failed\"}"); reply_json(fd, 400, "Bad Request", out); return; }
            reply(fd, 200, "OK", "{\"ok\":true}"); return;
        }
        reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"unknown-operation\"}");
    }
}

int main(int argc, char **argv) {
    unsigned long port = BRIDGE_DEFAULT_PORT;
    const char *token = getenv("FLAT_DBMAR_BRIDGE_TOKEN");
    int server, one = 1;
    struct sockaddr_in addr;
    if (argc > 2 || !token || !*token) {
        fprintf(stderr, "usage: FLAT_DBMAR_BRIDGE_TOKEN=<secret> %s [port]\n", argv[0]); return 2;
    }
    if (argc == 2) { char *end = NULL; port = strtoul(argv[1], &end, 10); if (!end || *end || port < 1 || port > 65535) { fprintf(stderr, "invalid port\n"); return 2; } }
    if (flat_dbmar_manager_init(&g_manager) != 0) { fprintf(stderr, "DBMAR manager init failed\n"); return 1; }
    signal(SIGINT, on_signal); signal(SIGTERM, on_signal); signal(SIGPIPE, SIG_IGN);
    server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) { perror("socket"); flat_dbmar_manager_destroy(&g_manager); return 1; }
    g_server_fd = server; (void)setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&addr, 0, sizeof(addr)); addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); addr.sin_port = htons((uint16_t)port);
    if (bind(server, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(server, 16) != 0) { perror("bind/listen"); close(server); flat_dbmar_manager_destroy(&g_manager); return 1; }
    printf("DBMAR bridge listening on 127.0.0.1:%lu (protocol v1)\n", port); fflush(stdout);
    while (!g_stop) { int client = accept(server, NULL, NULL); if (client < 0) { if (errno == EINTR) continue; if (g_stop) break; perror("accept"); break; } handle_client(client, token); close(client); }
    g_server_fd = -1; close(server); flat_dbmar_manager_destroy(&g_manager); return 0;
}
