#include <openssl/ssl.h>
#include <openssl/err.h>
#ifdef _WIN32
#include <stdio.h>
int main(void) {
    puts("wss-public-e2e-ok (skipped on Windows)");
    return 0;
}
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned g_port = 0;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); goto cleanup; } } while (0)

typedef struct Client { int fd; SSL *ssl; } Client;

static int write_all(Client *c, const void *data, size_t length) {
    const unsigned char *p = (const unsigned char *)data;
    while (length) {
        int n = SSL_write(c->ssl, p, (int)length);
        if (n <= 0) return -1;
        p += n; length -= (size_t)n;
    }
    return 0;
}
static int read_all(Client *c, void *data, size_t length) {
    unsigned char *p = (unsigned char *)data;
    while (length) {
        int n = SSL_read(c->ssl, p, (int)length);
        if (n <= 0) return -1;
        p += n; length -= (size_t)n;
    }
    return 0;
}
static int client_open(Client *c, SSL_CTX *ctx) {
    struct sockaddr_in addr;
    struct timeval tv;
    char request[512], response[4096];
    size_t used = 0;
    memset(c, 0, sizeof(*c));
    c->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (c->fd < 0) return -1;
    tv.tv_sec = 5; tv.tv_usec = 0;
    setsockopt(c->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)g_port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(c->fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) return -1;
    c->ssl = SSL_new(ctx);
    if (!c->ssl || SSL_set_fd(c->ssl, c->fd) != 1 ||
        SSL_set_tlsext_host_name(c->ssl, "localhost") != 1 ||
        SSL_set1_host(c->ssl, "localhost") != 1 || SSL_connect(c->ssl) != 1) return -1;
    snprintf(request, sizeof(request),
        "GET /echo HTTP/1.1\r\nHost: localhost:%d\r\n"
        "Upgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n", g_port);
    if (write_all(c, request, strlen(request)) != 0) return -1;
    while (used + 1 < sizeof(response)) {
        if (read_all(c, response + used, 1) != 0) return -1;
        used++;
        response[used] = '\0';
        if (used >= 4 && memcmp(response + used - 4, "\r\n\r\n", 4) == 0) break;
    }
    if (used + 1 >= sizeof(response) || !strstr(response, "101 Switching Protocols") ||
        !strstr(response, "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")) return -1;
    return 0;
}
static void client_close(Client *c) {
    if (!c) return;
    if (c->ssl) { SSL_shutdown(c->ssl); SSL_free(c->ssl); }
    if (c->fd >= 0) close(c->fd);
    c->ssl = NULL; c->fd = -1;
}
static int premature_tls_disconnect(void) {
    struct sockaddr_in addr;
    int fd;
    const unsigned char partial_client_hello[] = {0x16, 0x03, 0x03, 0x00};
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)g_port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) { close(fd); return -1; }
    if (send(fd, partial_client_hello, sizeof(partial_client_hello), 0) !=
        (ssize_t)sizeof(partial_client_hello)) { close(fd); return -1; }
    close(fd);
    return 0;
}
static int expect_tls_close_notify(Client *c) {
    unsigned char byte;
    int n = SSL_read(c->ssl, &byte, 1);
    return n <= 0 && SSL_get_error(c->ssl, n) == SSL_ERROR_ZERO_RETURN ? 0 : -1;
}

static int send_masked(Client *c, unsigned opcode, const unsigned char *data, size_t length) {
    unsigned char frame[512], mask[4] = {0x13, 0x37, 0x42, 0x99};
    size_t i, header;
    if (length > 125 || length + 6 > sizeof(frame)) return -1;
    frame[0] = (unsigned char)(0x80u | opcode);
    frame[1] = (unsigned char)(0x80u | length);
    memcpy(frame + 2, mask, 4);
    for (i = 0; i < length; ++i) frame[6 + i] = data[i] ^ mask[i & 3u];
    header = length + 6;
    return write_all(c, frame, header);
}
static int read_server_frame(Client *c, unsigned *opcode, unsigned char *payload,
                             size_t capacity, size_t *out_length) {
    unsigned char h[2], ext[8];
    uint64_t length;
    size_t i;
    if (read_all(c, h, 2) != 0 || (h[1] & 0x80u)) return -1;
    length = h[1] & 0x7fu;
    if (length == 126) {
        if (read_all(c, ext, 2) != 0) return -1;
        length = ((uint64_t)ext[0] << 8) | ext[1];
    } else if (length == 127) {
        if (read_all(c, ext, 8) != 0) return -1;
        length = 0;
        for (i = 0; i < 8; ++i) length = (length << 8) | ext[i];
    }
    if (length > capacity) return -1;
    if (read_all(c, payload, (size_t)length) != 0) return -1;
    *opcode = h[0] & 0x0fu;
    *out_length = (size_t)length;
    return 0;
}
static int expect_frame(Client *c, unsigned expected_opcode,
                        const unsigned char *expected, size_t expected_length) {
    unsigned char payload[512];
    unsigned opcode = 0;
    size_t length = 0;
    if (read_server_frame(c, &opcode, payload, sizeof(payload), &length) != 0) return -1;
    if (opcode != expected_opcode || length != expected_length ||
        (length && memcmp(payload, expected, length) != 0)) {
        fprintf(stderr, "frame mismatch expected op=%u len=%zu got op=%u len=%zu\n",
                expected_opcode, expected_length, opcode, length);
        return -1;
    }
    return opcode == expected_opcode && length == expected_length &&
           (!length || memcmp(payload, expected, length) == 0) ? 0 : -1;
}

static int pick_ephemeral_port(void) {
    struct sockaddr_in addr;
    socklen_t length = sizeof(addr);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    unsigned port;
    if (fd < 0) return 1;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        getsockname(fd, (struct sockaddr *)&addr, &length) != 0) {
        close(fd);
        return 1;
    }
    port = (unsigned)ntohs(addr.sin_port);
    close(fd);
    printf("%u\n", port);
    return 0;
}

int main(int argc, char **argv) {
    SSL_CTX *ctx = NULL;
    Client a = {-1, NULL}, b = {-1, NULL};
    const unsigned char a_text[] = "client-A-text";
    const unsigned char b_text[] = "client-B-text";
    const unsigned char binary[] = {'B', 0, 'I', 'N', 0xff};
    const unsigned char ping[] = {'p', 'i', 'n', 'g'};
    const unsigned char stop[] = "STOP";
    const unsigned char close_code[] = {0x03, 0xe8};
    unsigned char close_payload[512];
    unsigned opcode = 0;
    size_t length = 0;
    int rc = 1, attempt;
    if (argc == 2 && strcmp(argv[1], "--pick-port") == 0)
        return pick_ephemeral_port();
    if (argc != 3) { fprintf(stderr, "usage: %s ca-file port | --pick-port\n", argv[0]); return 2; }
    {
        char *end = NULL;
        unsigned long parsed = strtoul(argv[2], &end, 10);
        if (!end || *end || parsed == 0 || parsed > 65535) return 2;
        g_port = (unsigned)parsed;
    }
    OPENSSL_init_ssl(0, NULL);
    ctx = SSL_CTX_new(TLS_client_method());
    CHECK(ctx != NULL);
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    CHECK(SSL_CTX_load_verify_locations(ctx, argv[1], NULL) == 1);
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    for (attempt = 0; attempt < 50; ++attempt) {
        if (client_open(&a, ctx) == 0) break;
        client_close(&a);
        usleep(100000);
    }
    CHECK(attempt < 50);
    CHECK(premature_tls_disconnect() == 0);
    CHECK(client_open(&b, ctx) == 0);

    CHECK(send_masked(&a, 1, a_text, sizeof(a_text) - 1) == 0);
    CHECK(expect_frame(&a, 1, a_text, sizeof(a_text) - 1) == 0);
    CHECK(send_masked(&b, 1, b_text, sizeof(b_text) - 1) == 0);
    CHECK(expect_frame(&b, 1, b_text, sizeof(b_text) - 1) == 0);
    CHECK(send_masked(&a, 2, binary, sizeof(binary)) == 0);
    CHECK(expect_frame(&a, 2, binary, sizeof(binary)) == 0);

    CHECK(send_masked(&a, 9, ping, sizeof(ping)) == 0);
    CHECK(expect_frame(&a, 10, ping, sizeof(ping)) == 0);

    CHECK(send_masked(&a, 8, close_code, sizeof(close_code)) == 0);
    CHECK(read_server_frame(&a, &opcode, close_payload, sizeof(close_payload), &length) == 0);
    if (!(opcode == 8 && length >= 2 && memcmp(close_payload, close_code, 2) == 0))
        fprintf(stderr, "client-close response opcode=%u length=%zu bytes=%02x %02x\n", opcode, length,
                length > 0 ? close_payload[0] : 0, length > 1 ? close_payload[1] : 0);
    CHECK(opcode == 8 && length >= 2 && memcmp(close_payload, close_code, 2) == 0);
    CHECK(expect_tls_close_notify(&a) == 0);

    CHECK(send_masked(&b, 1, stop, sizeof(stop) - 1) == 0);
    CHECK(expect_frame(&b, 1, stop, sizeof(stop) - 1) == 0);
    CHECK(read_server_frame(&b, &opcode, close_payload, sizeof(close_payload), &length) == 0);
    CHECK(opcode == 8 && (length == 0 ||
        (length >= 2 && memcmp(close_payload, close_code, 2) == 0)));
    CHECK(expect_tls_close_notify(&b) == 0);

    rc = 0;
    puts("wss-public-e2e-ok");
cleanup:
    client_close(&a);
    client_close(&b);
    if (ctx) SSL_CTX_free(ctx);
    return rc;
}

#endif /* !_WIN32 */
