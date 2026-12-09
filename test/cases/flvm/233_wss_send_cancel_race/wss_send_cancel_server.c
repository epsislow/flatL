#define _POSIX_C_SOURCE 200809L
#include <openssl/ssl.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>

static int read_exact(SSL *ssl, void *data, size_t length) {
    unsigned char *p = (unsigned char *)data;
    while (length) { int n = SSL_read(ssl, p, (int)length); if (n <= 0) return -1; p += n; length -= (size_t)n; }
    return 0;
}
static int write_all(SSL *ssl, const void *data, size_t length) {
    const unsigned char *p = (const unsigned char *)data;
    while (length) { int n = SSL_write(ssl, p, (int)length); if (n <= 0) return -1; p += n; length -= (size_t)n; }
    return 0;
}
static int accept_upgrade(SSL *ssl) {
    char request[4096] = {0}, key[128] = {0}, accept_value[128], source[256], response[512];
    unsigned char digest[SHA_DIGEST_LENGTH]; size_t used = 0; char *p, *end; int n;
    while (used + 1 < sizeof request) {
        int got = SSL_read(ssl, request + used, (int)(sizeof request - used - 1));
        if (got <= 0) return -1;
        used += (size_t)got; request[used] = 0;
        if (strstr(request, "\r\n\r\n")) break;
    }
    p = strstr(request, "Sec-WebSocket-Key:"); if (!p) return -1;
    p += 18; while (*p == ' ') ++p; end = strstr(p, "\r\n");
    if (!end || (size_t)(end - p) >= sizeof key) return -1;
    memcpy(key, p, (size_t)(end - p)); key[end - p] = 0;
    snprintf(source, sizeof source, "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
    SHA1((unsigned char *)source, strlen(source), digest);
    EVP_EncodeBlock((unsigned char *)accept_value, digest, sizeof digest);
    n = snprintf(response, sizeof response,
        "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", accept_value);
    return write_all(ssl, response, (size_t)n);
}
static int verify_close(SSL *ssl) {
    unsigned long frames = 0;
    for (;;) {
        unsigned char h[2], ext[8], mask[4], payload[125];
        unsigned long long n;
        size_t i, take;
        unsigned int opcode;
        if (read_exact(ssl, h, sizeof h) != 0) return -1;
        opcode = h[0] & 0x0f;
        n = h[1] & 0x7f;
        if (n == 126) {
            if (read_exact(ssl, ext, 2) != 0) return -1;
            n = ((unsigned long long)ext[0] << 8) | ext[1];
        } else if (n == 127) {
            if (read_exact(ssl, ext, 8) != 0) return -1;
            n = 0;
            for (i = 0; i < 8; ++i) n = (n << 8) | ext[i];
        }
        if (!(h[1] & 0x80) || n > 16ULL * 1024ULL * 1024ULL ||
            read_exact(ssl, mask, sizeof mask) != 0) return -1;
        if (opcode == 8) {
            if (n != 2 || read_exact(ssl, payload, 2) != 0) return -1;
            for (i = 0; i < 2; ++i) payload[i] ^= mask[i & 3];
            return payload[0] == 0x03 && payload[1] == 0xe8 ? (int)frames : -1;
        }
        while (n) {
            unsigned char discard[4096];
            take = n > sizeof discard ? sizeof discard : (size_t)n;
            if (read_exact(ssl, discard, take) != 0) return -1;
            for (i = 0; i < take; ++i) discard[i] ^= mask[(frames + i) & 3];
            n -= take;
        }
        ++frames;
    }
}

int main(int argc, char **argv) {
    int listener = -1, count, i, rc = 1; struct sockaddr_in addr; socklen_t alen = sizeof addr;
    SSL_CTX *ctx = NULL; SSL **sessions = NULL; int *fds = NULL;
    signal(SIGPIPE, SIG_IGN);
    if (argc == 2 && strcmp(argv[1], "--pick-port") == 0) {
        int fd = socket(AF_INET, SOCK_STREAM, 0); if (fd < 0) return 2;
        memset(&addr, 0, sizeof addr); addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); addr.sin_port = 0;
        if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 || getsockname(fd, (struct sockaddr *)&addr, &alen) != 0) return 2;
        printf("%u\n", (unsigned)ntohs(addr.sin_port)); close(fd); return 0;
    }
    if (argc != 6 || strcmp(argv[1], "--server") != 0) return 2;
    count = atoi(argv[5]); if (count < 1 || count > 16) return 2;
    ctx = SSL_CTX_new(TLS_server_method()); sessions = calloc((size_t)count, sizeof *sessions); fds = malloc((size_t)count * sizeof *fds);
    if (fds) for (i = 0; i < count; ++i) fds[i] = -1;
    if (!ctx || !sessions || !fds || SSL_CTX_use_certificate_file(ctx, argv[2], SSL_FILETYPE_PEM) != 1 || SSL_CTX_use_PrivateKey_file(ctx, argv[3], SSL_FILETYPE_PEM) != 1) goto done;
    listener = socket(AF_INET, SOCK_STREAM, 0); if (listener < 0) goto done;
    memset(&addr, 0, sizeof addr); addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); addr.sin_port = htons((unsigned short)atoi(argv[4]));
    if (bind(listener, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(listener, count) != 0) goto done;
    puts("WSS_SEND_CANCEL_SERVER_READY"); fflush(stdout);
    for (i = 0; i < count; ++i) {
        fds[i] = accept(listener, NULL, NULL); if (fds[i] < 0) goto done;
        sessions[i] = SSL_new(ctx); if (!sessions[i] || SSL_set_fd(sessions[i], fds[i]) != 1 || SSL_accept(sessions[i]) != 1 || accept_upgrade(sessions[i]) != 0) goto done;
    }
    for (i = 0; i < count; ++i) if (verify_close(sessions[i]) < 0) goto done;
    rc = 0;
    puts("WSS_SEND_CANCEL_SERVER_DONE");
done:
    if (sessions) for (i = 0; i < count; ++i) if (sessions[i]) { (void)SSL_shutdown(sessions[i]); SSL_free(sessions[i]); }
    if (fds) for (i = 0; i < count; ++i) if (fds[i] >= 0) close(fds[i]);
    if (listener >= 0) close(listener);
    if (ctx) SSL_CTX_free(ctx);
    free(sessions); free(fds);
    return rc;
}
