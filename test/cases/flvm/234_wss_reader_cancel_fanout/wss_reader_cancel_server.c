#define _POSIX_C_SOURCE 200809L
#include <openssl/ssl.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>

#define CLIENTS 3
#define FRAME_COUNT 160

typedef struct Session { SSL *ssl; int fd; int index; } Session;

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
static void *send_frames(void *opaque) {
    Session *s = (Session *)opaque;
    int i;
    struct timespec delay = {0, 2000000L};
    for (i = 0; i < FRAME_COUNT; ++i) {
        char payload[64]; unsigned char frame[128]; int n;
        n = snprintf(payload, sizeof payload, "reader-%d-message-%d", s->index, i);
        frame[0] = 0x81; frame[1] = (unsigned char)n;
        memcpy(frame + 2, payload, (size_t)n);
        if (write_all(s->ssl, frame, (size_t)n + 2) != 0) break;
        nanosleep(&delay, NULL);
    }
    return NULL;
}
static int read_client_close(SSL *ssl) {
    for (;;) {
        unsigned char h[2], ext[8], mask[4], payload[125];
        unsigned long long length; unsigned int opcode; size_t i;
        if (read_exact(ssl, h, 2) != 0) return -1;
        opcode = h[0] & 0x0f; length = h[1] & 0x7f;
        if (length == 126) { if (read_exact(ssl, ext, 2) != 0) return -1; length = ((unsigned long long)ext[0] << 8) | ext[1]; }
        else if (length == 127) { if (read_exact(ssl, ext, 8) != 0) return -1; length = 0; for (i = 0; i < 8; ++i) length = (length << 8) | ext[i]; }
        if (!(h[1] & 0x80) || length > sizeof payload || read_exact(ssl, mask, 4) != 0) return -1;
        if (read_exact(ssl, payload, (size_t)length) != 0) return -1;
        for (i = 0; i < (size_t)length; ++i) payload[i] ^= mask[i & 3];
        if (opcode == 8) return length == 2 && payload[0] == 0x03 && payload[1] == 0xe8 ? 0 : -1;
    }
}

int main(int argc, char **argv) {
    int listener = -1, i, rc = 1; struct sockaddr_in addr; socklen_t alen = sizeof addr;
    SSL_CTX *ctx = NULL; Session sessions[CLIENTS]; pthread_t writers[CLIENTS]; int writers_started = 0;
    memset(sessions, 0, sizeof sessions); memset(writers, 0, sizeof writers);
    for (i = 0; i < CLIENTS; ++i) sessions[i].fd = -1;
    signal(SIGPIPE, SIG_IGN);
    if (argc == 2 && strcmp(argv[1], "--pick-port") == 0) {
        int fd = socket(AF_INET, SOCK_STREAM, 0); if (fd < 0) return 2;
        memset(&addr, 0, sizeof addr); addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); addr.sin_port = 0;
        if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 || getsockname(fd, (struct sockaddr *)&addr, &alen) != 0) return 2;
        printf("%u\n", (unsigned)ntohs(addr.sin_port)); close(fd); return 0;
    }
    if (argc != 5 || strcmp(argv[1], "--server") != 0) return 2;
    ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx || SSL_CTX_use_certificate_file(ctx, argv[2], SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, argv[3], SSL_FILETYPE_PEM) != 1) goto done;
    listener = socket(AF_INET, SOCK_STREAM, 0); if (listener < 0) goto done;
    memset(&addr, 0, sizeof addr); addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); addr.sin_port = htons((unsigned short)atoi(argv[4]));
    if (bind(listener, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(listener, CLIENTS) != 0) goto done;
    puts("WSS_READER_CANCEL_SERVER_READY"); fflush(stdout);
    for (i = 0; i < CLIENTS; ++i) {
        sessions[i].fd = accept(listener, NULL, NULL); sessions[i].index = i + 1;
        if (sessions[i].fd < 0) goto done;
        sessions[i].ssl = SSL_new(ctx);
        if (!sessions[i].ssl || SSL_set_fd(sessions[i].ssl, sessions[i].fd) != 1 ||
            SSL_accept(sessions[i].ssl) != 1 || accept_upgrade(sessions[i].ssl) != 0) goto done;
    }
    for (i = 0; i < CLIENTS; ++i) {
        if (pthread_create(&writers[i], NULL, send_frames, &sessions[i]) != 0) goto done;
        writers_started++;
    }
    for (i = 0; i < CLIENTS; ++i) if (read_client_close(sessions[i].ssl) != 0) goto done;
    for (i = 0; i < writers_started; ++i) pthread_join(writers[i], NULL);
    writers_started = 0;
    rc = 0;
    puts("WSS_READER_CANCEL_SERVER_DONE");
done:
    for (i = 0; i < writers_started; ++i) pthread_join(writers[i], NULL);
    for (i = 0; i < CLIENTS; ++i) {
        if (sessions[i].ssl) { (void)SSL_shutdown(sessions[i].ssl); SSL_free(sessions[i].ssl); }
        if (sessions[i].fd >= 0) close(sessions[i].fd);
    }
    if (listener >= 0) close(listener);
    if (ctx) SSL_CTX_free(ctx);
    return rc;
}
