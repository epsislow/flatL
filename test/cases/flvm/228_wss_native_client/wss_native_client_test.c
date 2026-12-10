#define _POSIX_C_SOURCE 200809L
#include "flat_ws_transport.h"
#include <openssl/ssl.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <signal.h>
#include <errno.h>
#include <poll.h>
#include <sys/time.h>
#include <openssl/err.h>

typedef struct Server { int listener; int failed; int expect_ping; } Server;

/* The public-client E2E harness must never leave the test runner blocked on a
 * server-side accept/read/TLS shutdown.  Keep every blocking socket operation
 * bounded, including the TLS handshake and the final close_notify exchange. */
static int set_socket_timeouts(int fd, long timeout_ms) {
    struct timeval tv;
    tv.tv_sec = (time_t)(timeout_ms / 1000);
    tv.tv_usec = (suseconds_t)((timeout_ms % 1000) * 1000);
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) != 0) return -1;
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) != 0) return -1;
    return 0;
}
static int read_exact_ssl(SSL *ssl, void *data, size_t n) { unsigned char *p=data; while(n){int r=SSL_read(ssl,p,(int)n);if(r<=0)return -1;p+=r;n-=(size_t)r;}return 0; }
static int write_all_ssl(SSL *ssl,const void *data,size_t n){const unsigned char*p=data;while(n){int r=SSL_write(ssl,p,(int)n);if(r<=0)return -1;p+=r;n-=(size_t)r;}return 0;}
static void *server_main(void *opaque) {
    Server *s = opaque;
    SSL_CTX *ctx = NULL;
    SSL *ssl = NULL;
    int fd = -1;
    char request[4096], key[128] = {0}, accept_value[128];
    size_t used = 0;
    unsigned char digest[SHA_DIGEST_LENGTH];
    const char *phase = "TLS context setup";
    struct pollfd listener_poll;
    int poll_rc;

    ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx) goto fail;
    if (SSL_CTX_use_certificate_file(ctx, getenv("WSS_TEST_CERT"), SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, getenv("WSS_TEST_KEY"), SSL_FILETYPE_PEM) != 1) goto fail;

    phase = "accept timeout";
    listener_poll.fd = s->listener;
    listener_poll.events = POLLIN;
    listener_poll.revents = 0;
    do { poll_rc = poll(&listener_poll, 1, 15000); } while (poll_rc < 0 && errno == EINTR);
    if (poll_rc <= 0 || !(listener_poll.revents & POLLIN)) goto fail;

    phase = "accept client";
    fd = accept(s->listener, NULL, NULL);
    if (fd < 0 || set_socket_timeouts(fd, 10000) != 0) goto fail;
    ssl = SSL_new(ctx);
    if (!ssl || SSL_set_fd(ssl, fd) != 1) goto fail;

    phase = "TLS handshake";
    if (SSL_accept(ssl) != 1) goto fail;

    phase = "HTTP Upgrade request";
    while (used < sizeof request - 1) {
        int r = SSL_read(ssl, request + used, (int)(sizeof request - 1 - used));
        if (r <= 0) goto fail;
        used += (size_t)r;
        request[used] = 0;
        if (strstr(request, "\r\n\r\n")) break;
    }
    {
        char *p = strstr(request, "Sec-WebSocket-Key:");
        char *e;
        if (!p) goto fail;
        p += 18;
        while (*p == ' ') p++;
        e = strstr(p, "\r\n");
        if (!e || (size_t)(e - p) >= sizeof key) goto fail;
        memcpy(key, p, (size_t)(e - p));
        key[e - p] = 0;
    }
    {
        char source[256];
        snprintf(source, sizeof source, "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
        SHA1((unsigned char *)source, strlen(source), digest);
        EVP_EncodeBlock((unsigned char *)accept_value, digest, sizeof digest);
    }
    {
        char response[512];
        int n = snprintf(response, sizeof response,
                         "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",
                         accept_value);
        phase = "HTTP Upgrade response";
        if (write_all_ssl(ssl, response, (size_t)n) != 0) goto fail;
    }

    if (s->expect_ping) {
        const unsigned char ping[4] = {0x89, 0x02, 'p', '1'};
        unsigned char h[2], mask[4], payload[16];
        size_t i;
        uint64_t n;
        phase = "WebSocket ping/pong";
        if (write_all_ssl(ssl, ping, sizeof ping) != 0 || read_exact_ssl(ssl, h, 2) != 0) goto fail;
        n = h[1] & 127;
        if ((h[0] & 15) != 10 || !(h[1] & 128) || n != 2 ||
            read_exact_ssl(ssl, mask, 4) != 0 || read_exact_ssl(ssl, payload, (size_t)n) != 0) goto fail;
        for (i = 0; i < n; ++i) payload[i] ^= mask[i & 3];
        if (memcmp(payload, "p1", 2) != 0) goto fail;
    }

    {
        unsigned char h[2], ext[8], mask[4], payload[64];
        uint64_t n;
        size_t i;
        phase = "WebSocket TEXT echo";
        if (read_exact_ssl(ssl, h, 2) != 0) goto fail;
        n = h[1] & 127;
        if (n == 126) {
            if (read_exact_ssl(ssl, ext, 2) != 0) goto fail;
            n = ((uint64_t)ext[0] << 8) | ext[1];
        } else if (n == 127) goto fail;
        if (!(h[1] & 128) || n > sizeof payload || read_exact_ssl(ssl, mask, 4) != 0 ||
            read_exact_ssl(ssl, payload, (size_t)n) != 0) goto fail;
        for (i = 0; i < n; i++) payload[i] ^= mask[i & 3];
        if ((h[0] & 15) != 1 || n != 5 || memcmp(payload, "hello", 5) != 0) goto fail;
        h[0] = 0x81;
        h[1] = 5;
        if (write_all_ssl(ssl, h, 2) != 0 || write_all_ssl(ssl, "world", 5) != 0) goto fail;
    }

    /* The client sends a WebSocket CLOSE frame before its TLS close_notify.
     * Drain that application-data frame before beginning TLS shutdown; calling
     * SSL_shutdown first would send close_notify and then reject the already
     * in-flight WebSocket CLOSE as application data after close_notify. */
    {
        unsigned char h[2], mask[4], payload[125];
        uint64_t n;
        size_t i;
        phase = "WebSocket CLOSE frame";
        if (read_exact_ssl(ssl, h, 2) != 0) goto fail;
        n = h[1] & 127;
        if ((h[0] & 0x8f) != 0x88 || (h[1] & 0x80) == 0 || n > sizeof payload || n == 1)
            goto fail;
        if (read_exact_ssl(ssl, mask, sizeof mask) != 0 ||
            read_exact_ssl(ssl, payload, (size_t)n) != 0) goto fail;
        for (i = 0; i < n; ++i) payload[i] ^= mask[i & 3];
        if (n != 2 || payload[0] != 3 || payload[1] != 232) goto fail;
    }

    /* The test's protocol assertion ends once the peer's WebSocket CLOSE
     * frame is validated. The client performs its own bounded TLS close_notify
     * best-effort; do not make this echo test depend on a reciprocal shutdown
     * race after the application-level close has already completed. */
    SSL_free(ssl);
    close(fd);
    SSL_CTX_free(ctx);
    return NULL;

fail:
    fprintf(stderr, "WSS_NATIVE_SERVER_ERROR: %s (errno=%d)\n", phase, errno);
    ERR_print_errors_fp(stderr);
    s->failed = 1;
    if (ssl) SSL_free(ssl);
    if (fd >= 0) close(fd);
    if (ctx) SSL_CTX_free(ctx);
    return NULL;
}

int main(int argc,char **argv){Server s;pthread_t thread;struct sockaddr_in addr;socklen_t alen=sizeof addr;FlatWsConnection*c=NULL;FlatWsMessage m;char url[256],error[256]={0};int rc=1;
    signal(SIGPIPE,SIG_IGN);
    if(argc==2&&strcmp(argv[1],"--pick-port")==0){int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 2;memset(&addr,0,sizeof addr);addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=0;if(bind(fd,(struct sockaddr*)&addr,sizeof addr)!=0||getsockname(fd,(struct sockaddr*)&addr,&alen)!=0)return 2;printf("%u\n",(unsigned)ntohs(addr.sin_port));close(fd);return 0;}
    if(argc==5&&(strcmp(argv[1],"--server")==0||strcmp(argv[1],"--server-ping")==0)){setenv("WSS_TEST_CERT",argv[2],1);setenv("WSS_TEST_KEY",argv[3],1);s.listener=socket(AF_INET,SOCK_STREAM,0);s.failed=0;s.expect_ping=strcmp(argv[1],"--server-ping")==0;if(s.listener<0)return 2;memset(&addr,0,sizeof addr);addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons((unsigned short)atoi(argv[4]));if(bind(s.listener,(struct sockaddr*)&addr,sizeof addr)!=0||listen(s.listener,1)!=0)return 2;puts("WSS_NATIVE_SERVER_READY");fflush(stdout);server_main(&s);close(s.listener);if(s.failed)return 1;puts("WSS_NATIVE_SERVER_DONE");return 0;}
    if(argc!=3){fprintf(stderr,"usage: %s cert key | --server cert key port | --server-ping cert key port | --pick-port\n",argv[0]);return 2;}setenv("SSL_CERT_FILE",argv[1],1);setenv("WSS_TEST_CERT",argv[1],1);setenv("WSS_TEST_KEY",argv[2],1);
    s.listener=socket(AF_INET,SOCK_STREAM,0);s.failed=0;s.expect_ping=0;if(s.listener<0)return 2;memset(&addr,0,sizeof addr);addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=0;if(bind(s.listener,(struct sockaddr*)&addr,sizeof addr)!=0||listen(s.listener,1)!=0||getsockname(s.listener,(struct sockaddr*)&addr,&alen)!=0)return 2;
    if(pthread_create(&thread,NULL,server_main,&s)!=0)return 2;
    snprintf(url,sizeof url,"wss://localhost:%u/native",(unsigned)ntohs(addr.sin_port));
    if(flat_ws_connect(url,5000,&c,error,sizeof error)!=0){fprintf(stderr,"connect: %s\n",error);goto done;}
    if(flat_ws_send(c,FLAT_WS_TEXT,"hello",5,1000,error,sizeof error)!=0){fprintf(stderr,"send: %s\n",error);goto done;}
    memset(&m,0,sizeof m);if(flat_ws_receive(c,2000,1024,&m,error,sizeof error)!=0){fprintf(stderr,"receive: %s\n",error);goto done;}
    if(m.opcode!=FLAT_WS_TEXT||m.length!=5||memcmp(m.data,"world",5)!=0){fprintf(stderr,"unexpected echo\n");flat_ws_message_free(&m);goto done;}flat_ws_message_free(&m);rc=0;
done:if(c)flat_ws_close(c,100);pthread_join(thread,NULL);close(s.listener);if(s.failed)rc=1;if(!rc)puts("wss-native-client-ok");return rc;}
