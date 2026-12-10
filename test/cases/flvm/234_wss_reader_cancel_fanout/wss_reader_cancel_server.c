#define _POSIX_C_SOURCE 200809L
#include <openssl/ssl.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <errno.h>
#include <openssl/err.h>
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

typedef struct Session { SSL *ssl; int fd; int index; int frames_sent; int writer_errno; } Session;

static int set_io_timeouts(int fd) {
    struct timeval tv;
    tv.tv_sec = 4;
    tv.tv_usec = 0;
    return setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) == 0 &&
           setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) == 0 ? 0 : -1;
}

static void report_ssl_error(const char *phase) {
    int saved_errno = errno;
    fprintf(stderr, "WSS_READER_CANCEL_SERVER_ERROR: phase=%s errno=%d\n",
            phase, saved_errno);
    ERR_print_errors_fp(stderr);
    fflush(stderr);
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
        if (write_all(s->ssl, frame, (size_t)n + 2) != 0) {
            s->writer_errno = errno;
            fprintf(stderr, "WSS_READER_CANCEL_SERVER_WRITER_STOP: client=%d frame=%d errno=%d\n",
                    s->index, i, s->writer_errno);
            fflush(stderr);
            break;
        }
        s->frames_sent++;
        nanosleep(&delay, NULL);
    }
    return NULL;
}
/* Runtime-wide CANCEL closes the client transports. Unlike an application
 * wsClose(), that shutdown is not required to exchange a WebSocket CLOSE
 * frame or TLS close_notify. Drain any bytes already in flight, then accept
 * only a clean TLS close or the expected TCP EOF/reset produced by CANCEL.
 * Socket timeouts and unrelated TLS errors remain failures. */
static int wait_for_cancel_disconnect(SSL *ssl) {
    unsigned char buffer[512];
    for (;;) {
        int n = SSL_read(ssl, buffer, sizeof buffer);
        int ssl_error;
        int saved_errno;
        unsigned long ssl_code;
        if (n > 0) continue;
        saved_errno = errno;
        ssl_error = SSL_get_error(ssl, n);
        if (ssl_error == SSL_ERROR_ZERO_RETURN) return 0;
        if (ssl_error == SSL_ERROR_SYSCALL &&
            (saved_errno == 0 || saved_errno == ECONNRESET ||
             saved_errno == EPIPE || saved_errno == ENOTCONN)) return 0;
        if (ssl_error == SSL_ERROR_SSL) {
            ssl_code = ERR_peek_last_error();
#ifdef SSL_R_UNEXPECTED_EOF_WHILE_READING
            if (ssl_code != 0 && ERR_GET_REASON(ssl_code) == SSL_R_UNEXPECTED_EOF_WHILE_READING)
                return 0;
#endif
        }
        return -1;
    }
}

int main(int argc, char **argv) {
    int listener = -1, i, rc = 1; struct sockaddr_in addr; socklen_t alen = sizeof addr;
    SSL_CTX *ctx = NULL; Session sessions[CLIENTS]; pthread_t writers[CLIENTS]; int writers_started = 0;
    const char *phase = "initialization";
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
    phase = "TLS context/certificate setup";
    ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx || SSL_CTX_use_certificate_file(ctx, argv[2], SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, argv[3], SSL_FILETYPE_PEM) != 1) goto done;
    listener = socket(AF_INET, SOCK_STREAM, 0); if (listener < 0) goto done;
    memset(&addr, 0, sizeof addr); addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); addr.sin_port = htons((unsigned short)atoi(argv[4]));
    if (bind(listener, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(listener, CLIENTS) != 0) goto done;
    puts("WSS_READER_CANCEL_SERVER_READY"); fflush(stdout);
    for (i = 0; i < CLIENTS; ++i) {
        phase = "accept client";
        sessions[i].fd = accept(listener, NULL, NULL); sessions[i].index = i + 1;
        if (sessions[i].fd < 0) goto done;
        if (set_io_timeouts(sessions[i].fd) != 0) { phase = "set client socket timeouts"; goto done; }
        phase = "TLS accept";
        sessions[i].ssl = SSL_new(ctx);
        if (!sessions[i].ssl || SSL_set_fd(sessions[i].ssl, sessions[i].fd) != 1 ||
            SSL_accept(sessions[i].ssl) != 1) goto done;
        phase = "WebSocket upgrade";
        if (accept_upgrade(sessions[i].ssl) != 0) goto done;
    }
    phase = "start frame writers";
    for (i = 0; i < CLIENTS; ++i) {
        if (pthread_create(&writers[i], NULL, send_frames, &sessions[i]) != 0) goto done;
        writers_started++;
    }
    /* OpenSSL SSL objects must not be used concurrently by separate threads.
     * Let each writer finish (or observe the client's CANCEL/close) before the
     * main thread reads the peer CLOSE frame from that same SSL session. */
    phase = "join frame writers";
    for (i = 0; i < writers_started; ++i) pthread_join(writers[i], NULL);
    writers_started = 0;
    for (i = 0; i < CLIENTS; ++i) {
        char label[96];
        /* Every reader must have received enough frames to exercise its
         * event queue before CANCEL closes the transport. A writer may stop
         * early only because the client has already closed that connection. */
        if (sessions[i].frames_sent < 2 ||
            (sessions[i].frames_sent < FRAME_COUNT &&
             sessions[i].writer_errno != EPIPE &&
             sessions[i].writer_errno != ECONNRESET &&
             sessions[i].writer_errno != ENOTCONN)) {
            snprintf(label, sizeof label, "validate writer shutdown client=%d", i + 1);
            phase = label;
            goto done;
        }
        snprintf(label, sizeof label, "wait CANCEL disconnect client=%d", i + 1);
        phase = label;
        if (wait_for_cancel_disconnect(sessions[i].ssl) != 0) goto done;
    }
    phase = "complete";
    rc = 0;
    puts("WSS_READER_CANCEL_SERVER_DONE");
done:
    if (rc != 0) report_ssl_error(phase);
    for (i = 0; i < writers_started; ++i) pthread_join(writers[i], NULL);
    for (i = 0; i < CLIENTS; ++i) {
        if (sessions[i].ssl) SSL_free(sessions[i].ssl);
        if (sessions[i].fd >= 0) close(sessions[i].fd);
    }
    if (listener >= 0) close(listener);
    if (ctx) SSL_CTX_free(ctx);
    return rc;
}
