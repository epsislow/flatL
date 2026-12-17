#include "flat_wss_transport.h"
#include <stdio.h>

#ifndef FLAT_WITH_TLS
#define FLAT_WITH_TLS 0
#endif
#if FLAT_WITH_TLS
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/rand.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#ifndef _WIN32
#include <strings.h>
#else
#define strncasecmp _strnicmp
#endif
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET wss_socket_t;
#define WSS_BAD_SOCKET INVALID_SOCKET
#define wss_close_socket closesocket
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <errno.h>
#include <signal.h>
#include <pthread.h>
#include <time.h>
typedef int wss_socket_t;
#define WSS_BAD_SOCKET (-1)
#define wss_close_socket close
#endif

struct FlatWssConnection {
    wss_socket_t fd;
    SSL_CTX *ctx;
    SSL *ssl;
    unsigned char *receive_buffer;
    size_t receive_length;
    size_t receive_capacity;
    unsigned char *fragment_buffer;
    size_t fragment_length;
    size_t fragment_capacity;
    FlatWsOpcode fragment_opcode;
    int closed;
#ifdef _WIN32
    int winsock_started;
#endif
};

static void wss_error(char *out, size_t cap, const char *message) {
    if (out && cap) snprintf(out, cap, "%s", message ? message : "WSS transport error");
}
static int wss_verbose_enabled(void) {
    const char *value = getenv("FLAT_RUNTIME_VERBOSE");
    return value && value[0] != '\0' && strcmp(value, "0") != 0;
}
static int wss_wait(wss_socket_t fd, int write_ready, long timeout_ms) {
#ifdef _WIN32
    fd_set r, w, e; struct timeval tv; int rc;
    FD_ZERO(&r); FD_ZERO(&w); FD_ZERO(&e);
    if (write_ready) FD_SET(fd, &w); else FD_SET(fd, &r);
    FD_SET(fd, &e); tv.tv_sec = timeout_ms / 1000; tv.tv_usec = (timeout_ms % 1000) * 1000;
    rc = select(0, &r, &w, &e, &tv);
    if (rc <= 0) return rc;
    return FD_ISSET(fd, &e) ? -1 : 1;
#else
    struct pollfd p; int rc; p.fd = fd; p.events = write_ready ? POLLOUT : POLLIN; p.revents = 0;
    do { rc = poll(&p, 1, (int)timeout_ms); } while (rc < 0 && errno == EINTR);
    if (rc <= 0) return rc;
    if (p.revents & (POLLERR | POLLNVAL)) return -1;
    if (write_ready) return (p.revents & POLLOUT) ? 1 : -1;
    return (p.revents & (POLLIN | POLLHUP)) ? 1 : -1;
#endif
}
static long long wss_now_ms(void) {
#ifdef _WIN32
    return (long long)GetTickCount64();
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
#endif
}
static long wss_remaining_ms(long long deadline) {
    long long remaining = deadline - wss_now_ms();
    if (remaining <= 0) return 0;
    return remaining > 2147483647LL ? 2147483647L : (long)remaining;
}
static int ssl_wait_result(SSL *ssl, wss_socket_t fd, int result,
                           long long deadline) {
    int ssl_error = SSL_get_error(ssl, result);
    int ready;
    if (ssl_error == SSL_ERROR_WANT_READ)
        ready = wss_wait(fd, 0, wss_remaining_ms(deadline));
    else if (ssl_error == SSL_ERROR_WANT_WRITE)
        ready = wss_wait(fd, 1, wss_remaining_ms(deadline));
    else
        return -1;
    if (ready > 0) return 0;
    return ready == 0 ? 1 : -1;
}
static int ssl_connect_until(SSL *ssl, wss_socket_t fd, long long deadline) {
    for (;;) {
        int rc = SSL_connect(ssl);
        if (rc == 1) return 0;
        if (ssl_wait_result(ssl, fd, rc, deadline) != 0) return -1;
    }
}
static int ssl_read_until(SSL *ssl, wss_socket_t fd, void *data, size_t capacity,
                          long long deadline) {
    for (;;) {
        int rc = SSL_read(ssl, data, capacity > 0x7fffffffU ? 0x7fffffff : (int)capacity);
        int wait_rc;
        if (rc > 0) return rc;
        wait_rc = ssl_wait_result(ssl, fd, rc, deadline);
        if (wait_rc > 0) return -2; /* deadline elapsed */
        if (wait_rc < 0) return -1;
    }
}
static int wss_set_nonblock(wss_socket_t fd, int enabled) {
#ifdef _WIN32
    u_long mode = enabled ? 1UL : 0UL; return ioctlsocket(fd, FIONBIO, &mode) == 0 ? 0 : -1;
#else
    int flags = fcntl(fd, F_GETFL, 0); if (flags < 0) return -1;
    return fcntl(fd, F_SETFL, enabled ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
#endif
}
static int wss_connect_tcp(const char *host, const char *port, long long deadline, wss_socket_t *out) {
    struct addrinfo hints, *list = NULL, *it; int gai;
    memset(&hints, 0, sizeof hints); hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC;
    gai = getaddrinfo(host, port, &hints, &list); if (gai != 0) return -1;
    for (it = list; it; it = it->ai_next) {
        wss_socket_t fd = socket(it->ai_family, it->ai_socktype, it->ai_protocol); int rc;
        if (fd == WSS_BAD_SOCKET) continue;
        if (wss_set_nonblock(fd, 1) != 0) { wss_close_socket(fd); continue; }
        rc = connect(fd, it->ai_addr, (int)it->ai_addrlen);
        if (rc != 0) {
#ifdef _WIN32
            int err = WSAGetLastError(); if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) { wss_close_socket(fd); continue; }
#else
            if (errno != EINPROGRESS) { wss_close_socket(fd); continue; }
#endif
            rc = wss_wait(fd, 1, wss_remaining_ms(deadline));
            if (rc <= 0) { wss_close_socket(fd); continue; }
            { int soerr = 0;
#ifdef _WIN32
              int slen = sizeof soerr;
#else
              socklen_t slen = sizeof soerr;
#endif
              if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&soerr, &slen) != 0 || soerr) { wss_close_socket(fd); continue; } }
        }
        *out = fd; freeaddrinfo(list); return 0;
    }
    freeaddrinfo(list); return -1;
}
static int ssl_write_all(SSL *ssl, wss_socket_t fd, const void *data, size_t len, long long deadline) {
    const unsigned char *p = (const unsigned char *)data;
#ifndef _WIN32
    sigset_t pipe_set, old_set, pending_before, pending_after;
    struct timespec no_wait = {0, 0};
    int had_pending = 0;
    sigemptyset(&pipe_set); sigaddset(&pipe_set, SIGPIPE);
    (void)pthread_sigmask(SIG_BLOCK, &pipe_set, &old_set);
    (void)sigpending(&pending_before);
    had_pending = sigismember(&pending_before, SIGPIPE);
#endif
    while (len) {
        int n = SSL_write(ssl, p, len > 0x7fffffffU ? 0x7fffffff : (int)len);
        if (n <= 0) {
            int ssl_error = SSL_get_error(ssl, n);
            int wait_rc = ssl_wait_result(ssl, fd, n, deadline);
            if (wait_rc == 0) continue;
            if (wss_verbose_enabled()) {
                fprintf(stderr,
                        "[flat-wss] SSL_write failed: ssl_error=%d errno=%d wait=%d remaining_ms=%ld\n",
                        ssl_error, errno, wait_rc, wss_remaining_ms(deadline));
                ERR_print_errors_fp(stderr);
                fflush(stderr);
            }
#ifndef _WIN32
            (void)sigpending(&pending_after);
            if (!had_pending && sigismember(&pending_after, SIGPIPE))
                (void)sigtimedwait(&pipe_set, NULL, &no_wait);
            (void)pthread_sigmask(SIG_SETMASK, &old_set, NULL);
#endif
            return -1;
        }
        p += n; len -= (size_t)n;
    }
#ifndef _WIN32
    (void)pthread_sigmask(SIG_SETMASK, &old_set, NULL);
#endif
    return 0;
}
static void ssl_shutdown_safe(SSL *ssl, wss_socket_t fd, long timeout_ms) {
    long long deadline = wss_now_ms() + (timeout_ms > 0 ? timeout_ms : 1);
#ifndef _WIN32
    sigset_t pipe_set, old_set, pending_before, pending_after;
    struct timespec no_wait = {0, 0};
    int had_pending = 0;
    sigemptyset(&pipe_set); sigaddset(&pipe_set, SIGPIPE);
    (void)pthread_sigmask(SIG_BLOCK, &pipe_set, &old_set);
    (void)sigpending(&pending_before);
    had_pending = sigismember(&pending_before, SIGPIPE);
#endif
    /* SSL_shutdown() is a two-phase operation: the first successful call
     * sends close_notify (and commonly returns zero), while the second
     * confirms the peer's close_notify.  Keep the exchange bounded by the
     * caller's deadline; never turn runtime shutdown into an unbounded wait. */
    for (;;) {
        int rc = SSL_shutdown(ssl);
        int ssl_error, ready;
        if (wss_verbose_enabled())
            fprintf(stderr, "[flat-wss] SSL_shutdown rc=%d flags=%d errno=%d remaining_ms=%ld\n",
                    rc, SSL_get_shutdown(ssl), errno, wss_remaining_ms(deadline));
        if (rc == 1) break;
        if (rc == 0) {
            ready = wss_wait(fd, 0, wss_remaining_ms(deadline));
            if (wss_verbose_enabled()) fprintf(stderr, "[flat-wss] shutdown wait-read rc=%d\n", ready);
            if (ready <= 0) break;
            continue;
        }
        ssl_error = SSL_get_error(ssl, rc);
        if (ssl_error == SSL_ERROR_WANT_READ)
            ready = wss_wait(fd, 0, wss_remaining_ms(deadline));
        else if (ssl_error == SSL_ERROR_WANT_WRITE)
            ready = wss_wait(fd, 1, wss_remaining_ms(deadline));
        else
            ready = -1;
        if (wss_verbose_enabled()) {
            fprintf(stderr, "[flat-wss] shutdown ssl_error=%d wait=%d flags=%d errno=%d\n",
                    ssl_error, ready, SSL_get_shutdown(ssl), errno);
            ERR_print_errors_fp(stderr);
        }
        if (ready <= 0) break;
    }
#ifndef _WIN32
    (void)sigpending(&pending_after);
    if (!had_pending && sigismember(&pending_after, SIGPIPE))
        (void)sigtimedwait(&pipe_set, NULL, &no_wait);
    (void)pthread_sigmask(SIG_SETMASK, &old_set, NULL);
#endif
}


static int parse_url(const char *url, char *host, size_t host_capacity,
                     char *port, size_t port_capacity,
                     char *target, size_t target_capacity) {
    const char *authority, *authority_end, *host_end, *path_end, *path;
    const char *port_start = NULL;
    size_t host_length, port_length, target_length, i;
    if (!url || strncmp(url, "wss://", 6) != 0) return -1;
    authority = url + 6;
    authority_end = authority + strcspn(authority, "/?#");
    if (authority_end == authority || memchr(authority, '@', (size_t)(authority_end - authority)))
        return -1;
    if (*authority == '[') {
        host_end = memchr(authority, ']', (size_t)(authority_end - authority));
        if (!host_end || host_end == authority + 1) return -1;
        host_length = (size_t)(host_end - authority - 1);
        port_start = host_end + 1;
        ++authority;
    } else {
        host_end = memchr(authority, ':', (size_t)(authority_end - authority));
        if (!host_end) host_end = authority_end;
        host_length = (size_t)(host_end - authority);
        port_start = host_end;
    }
    if (!host_length || host_length >= host_capacity) return -1;
    memcpy(host, authority, host_length);
    host[host_length] = '\0';
    for (i = 0; i < host_length; ++i) {
        unsigned char ch = (unsigned char)host[i];
        if (ch <= 0x20 || ch == 0x7f || ch == '/' || ch == '?' || ch == '#') return -1;
    }
    if (port_start < authority_end && *port_start == ':') {
        char *endptr;
        unsigned long value;
        port_start++;
        port_length = (size_t)(authority_end - port_start);
        if (!port_length || port_length >= port_capacity) return -1;
        memcpy(port, port_start, port_length);
        port[port_length] = '\0';
        value = strtoul(port, &endptr, 10);
        if (*endptr || value == 0 || value > 65535) return -1;
    } else {
        if (port_start != authority_end) return -1;
        snprintf(port, port_capacity, "443");
    }
    path = authority_end;
    path_end = path + strcspn(path, "#");
    if (path == path_end || *path != '/') {
        if (path < path_end && *path == '?') {
            if ((size_t)(path_end - path) + 1 >= target_capacity) return -1;
            target[0] = '/';
            memcpy(target + 1, path, (size_t)(path_end - path));
            target[(size_t)(path_end - path) + 1] = '\0';
        } else {
            snprintf(target, target_capacity, "/");
        }
    } else {
        target_length = (size_t)(path_end - path);
        if (target_length >= target_capacity) return -1;
        memcpy(target, path, target_length);
        target[target_length] = '\0';
    }
    for (i = 0; target[i]; ++i) {
        unsigned char ch = (unsigned char)target[i];
        if (ch <= 0x20 || ch == 0x7f) return -1;
    }
    return 0;
}

static int header_value(const char *headers, const char *name, char *out, size_t cap) {
    size_t n=strlen(name); const char *p=headers;
    while ((p=strstr(p,"\r\n")) != NULL) { const char *line=p+2,*colon; p=line; if (!*line || (line[0]=='\r'&&line[1]=='\n')) break; colon=strchr(line,':'); if (!colon) continue; if ((size_t)(colon-line)==n && strncasecmp(line,name,n)==0) { const char *v=colon+1,*e; while (*v==' '||*v=='\t')v++; e=strstr(v,"\r\n"); if(!e)return -1; while(e>v&&(e[-1]==' '||e[-1]=='\t'))e--; if((size_t)(e-v)>=cap)return -1; memcpy(out,v,(size_t)(e-v));out[e-v]=0;return 0; } }
    return -1;
}
static int header_has_token(const char *headers, const char *name, const char *token) {
    char value[256];
    size_t token_len = strlen(token);
    const char *p;
    if (header_value(headers, name, value, sizeof value) != 0) return 0;
    p = value;
    while (*p) {
        const char *start;
        size_t len;
        while (*p == ' ' || *p == '\t' || *p == ',') ++p;
        start = p;
        while (*p && *p != ',') ++p;
        len = (size_t)(p - start);
        while (len && (start[len - 1] == ' ' || start[len - 1] == '\t')) --len;
        if (len == token_len && strncasecmp(start, token, len) == 0) return 1;
    }
    return 0;
}

int flat_wss_supported(void) { return 1; }
int flat_wss_connect(const char *url, long timeout_ms, FlatWssConnection **out,
                     char *error, size_t error_capacity) {
    FlatWssConnection *c=NULL; char host[256],port[16],target[2048],host_header[300],key[64],expected[64],actual[128];
    unsigned char nonce[16], digest[SHA_DIGEST_LENGTH]; char request[4096], response[8192];
    size_t used=0; int n, ok=0;
    long long deadline = wss_now_ms() + timeout_ms;
    if(out)*out=NULL;
    if(!out||timeout_ms<=0||parse_url(url,host,sizeof host,port,sizeof port,target,sizeof target)!=0){wss_error(error,error_capacity,"invalid wss:// URL or timeout");return -1;}
    c=(FlatWssConnection*)calloc(1,sizeof *c); if(!c){wss_error(error,error_capacity,"out of memory");return -1;} c->fd=WSS_BAD_SOCKET;
#ifdef _WIN32
    { WSADATA wsa; if (WSAStartup(MAKEWORD(2,2), &wsa) != 0) { wss_error(error,error_capacity,"Winsock initialization failed"); goto done; } c->winsock_started=1; }
#endif
    if(wss_connect_tcp(host,port,deadline,&c->fd)!=0){wss_error(error,error_capacity,"WSS TCP connection failed or timed out");goto done;}
    c->ctx=SSL_CTX_new(TLS_client_method()); if(!c->ctx){wss_error(error,error_capacity,"TLS context creation failed");goto done;}
    SSL_CTX_set_min_proto_version(c->ctx,TLS1_2_VERSION); SSL_CTX_set_options(c->ctx,SSL_OP_NO_COMPRESSION|SSL_OP_NO_RENEGOTIATION);
    SSL_CTX_set_verify(c->ctx,SSL_VERIFY_PEER,NULL); if(SSL_CTX_set_default_verify_paths(c->ctx)!=1){wss_error(error,error_capacity,"default CA trust store unavailable");goto done;}
    c->ssl=SSL_new(c->ctx);
    if (!c->ssl || SSL_set_fd(c->ssl,(int)c->fd)!=1) {
        wss_error(error,error_capacity,"TLS client configuration failed");goto done;
    }
    {
        unsigned char ip[16];
        int is_ip = inet_pton(AF_INET, host, ip) == 1 || inet_pton(AF_INET6, host, ip) == 1;
#if OPENSSL_VERSION_NUMBER >= 0x40000000L
        if ((!is_ip && SSL_set_tlsext_host_name(c->ssl,host)!=1) ||
            (is_ip ? X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(c->ssl),host)!=1
                   : SSL_set1_dnsname(c->ssl,host)!=1)) {
#else
        if ((!is_ip && SSL_set_tlsext_host_name(c->ssl,host)!=1) ||
            (is_ip ? X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(c->ssl),host)!=1
                   : SSL_set1_host(c->ssl,host)!=1)) {
#endif
            wss_error(error,error_capacity,"TLS hostname verification configuration failed");goto done;
        }
    }
    if(ssl_connect_until(c->ssl,c->fd,deadline)!=0||SSL_get_verify_result(c->ssl)!=X509_V_OK){wss_error(error,error_capacity,"TLS handshake or certificate/hostname verification failed or timed out");goto done;}
    if(RAND_bytes(nonce,sizeof nonce)!=1){wss_error(error,error_capacity,"secure random generation failed");goto done;}
    EVP_EncodeBlock((unsigned char*)key,nonce,sizeof nonce);
    if (strchr(host, ':'))
        snprintf(host_header, sizeof host_header, "[%s]%s%s", host,
                 strcmp(port,"443")==0?"":":", strcmp(port,"443")==0?"":port);
    else
        snprintf(host_header, sizeof host_header, "%s%s%s", host,
                 strcmp(port,"443")==0?"":":", strcmp(port,"443")==0?"":port);
    n=snprintf(request,sizeof request,"GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n",target,host_header,key);
    if(n<0||(size_t)n>=sizeof request||ssl_write_all(c->ssl,c->fd,request,(size_t)n,deadline)!=0){wss_error(error,error_capacity,"WebSocket Upgrade request failed");goto done;}
    while(used<sizeof response-1){int r=ssl_read_until(c->ssl,c->fd,response+used,sizeof response-1-used,deadline);if(r<=0){wss_error(error,error_capacity,"WebSocket Upgrade response failed or timed out");goto done;}used+=(size_t)r;response[used]=0;if(strstr(response,"\r\n\r\n"))break;}
    if(!strstr(response,"\r\n\r\n")||(strncmp(response,"HTTP/1.1 101 ",13)!=0&&strncmp(response,"HTTP/1.0 101 ",13)!=0)){wss_error(error,error_capacity,"server rejected WebSocket Upgrade");goto done;}
    { char source[128]; snprintf(source,sizeof source,"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",key); SHA1((unsigned char*)source,strlen(source),digest); EVP_EncodeBlock((unsigned char*)expected,digest,sizeof digest); }
    if (!header_has_token(response, "Upgrade", "websocket") ||
        !header_has_token(response, "Connection", "Upgrade") ||
        header_value(response,"Sec-WebSocket-Accept",actual,sizeof actual)!=0 ||
        strcmp(actual,expected)!=0) {
        wss_error(error,error_capacity,"invalid WebSocket Upgrade response headers");goto done;
    }
    { char *end=strstr(response,"\r\n\r\n")+4; size_t extra=used-(size_t)(end-response); if(extra){c->receive_buffer=(unsigned char*)malloc(extra);if(!c->receive_buffer){wss_error(error,error_capacity,"out of memory");goto done;}memcpy(c->receive_buffer,end,extra);c->receive_length=extra;c->receive_capacity=extra;} }
    *out=c;c=NULL;ok=1;if(error&&error_capacity)error[0]=0;
done:
    if(c){if(c->ssl)SSL_free(c->ssl);if(c->ctx)SSL_CTX_free(c->ctx);if(c->fd!=WSS_BAD_SOCKET)wss_close_socket(c->fd);free(c->receive_buffer);
#ifdef _WIN32
    if(c->winsock_started) WSACleanup();
#endif
    free(c);}return ok?0:-1;
}
static int send_frame(FlatWssConnection*c,FlatWsOpcode op,const void*data,size_t len,long timeout,char*e,size_t ec){unsigned char h[14],mask[4],*buf=NULL;size_t hn=2,off=0;uint64_t l=(uint64_t)len;int rc=-1;long long deadline=wss_now_ms()+(timeout>0?timeout:1);if(!c||(!data&&len)||len>0x7fffffffffffffffULL)return -1;if(RAND_bytes(mask,4)!=1){wss_error(e,ec,"WebSocket mask generation failed");return -1;}h[0]=(unsigned char)(0x80|(unsigned char)op);if(l<126)h[1]=(unsigned char)(0x80|l);else if(l<=65535){h[1]=0x80|126;h[2]=(unsigned char)(l>>8);h[3]=(unsigned char)l;hn=4;}else{int i;h[1]=0x80|127;for(i=0;i<8;i++)h[2+i]=(unsigned char)(l>>(56-8*i));hn=10;}memcpy(h+hn,mask,4);hn+=4;if(ssl_write_all(c->ssl,c->fd,h,hn,deadline)!=0)goto fail;if(len){buf=(unsigned char*)malloc(len);if(!buf)goto fail;for(off=0;off<len;off++)buf[off]=((const unsigned char*)data)[off]^mask[off&3];if(ssl_write_all(c->ssl,c->fd,buf,len,deadline)!=0)goto fail;}rc=0;if(e&&ec)e[0]=0;goto done;fail:
    if (wss_verbose_enabled()) {
        fprintf(stderr, "[flat-wss] frame send failed: opcode=%d length=%zu errno=%d\n",
                (int)op, len, errno);
        fflush(stderr);
    }
    wss_error(e,ec,"WebSocket frame write failed");
done:free(buf);return rc;}
int flat_wss_send(FlatWssConnection*c,FlatWsOpcode op,const void*d,size_t n,long ms,char*e,size_t ec){int rc;if(op!=FLAT_WS_TEXT&&op!=FLAT_WS_BINARY&&op!=FLAT_WS_CLOSE&&op!=FLAT_WS_PING&&op!=FLAT_WS_PONG){wss_error(e,ec,"unsupported WebSocket opcode");return -1;}if((op&8)&&n>125){wss_error(e,ec,"WebSocket control payload exceeds 125 bytes");return -1;}if(op==FLAT_WS_CLOSE&&n==1){wss_error(e,ec,"WebSocket CLOSE payload cannot contain a single byte");return -1;}if(!c||c->closed){wss_error(e,ec,"WebSocket is closed");return -1;}rc=send_frame(c,op,d,n,ms,e,ec);if(rc==0&&op==FLAT_WS_CLOSE)c->closed=1;return rc;}
static int wss_receive_fill(FlatWssConnection *c, long long deadline,
                            char *error, size_t error_capacity) {
    unsigned char chunk[8192];
    int ready, received;
    if (!SSL_pending(c->ssl)) {
        ready = wss_wait(c->fd, 0, wss_remaining_ms(deadline));
        if (ready == 0) return 1;
        if (ready < 0) goto receive_error;
    }
    received = ssl_read_until(c->ssl, c->fd, chunk, sizeof chunk, deadline);
    if (received == -2) return 1;
    if (received <= 0) goto receive_error;
    if (c->receive_length + (size_t)received > c->receive_capacity) {
        size_t needed = c->receive_length + (size_t)received;
        size_t next = c->receive_capacity ? c->receive_capacity : 8192;
        unsigned char *grown;
        while (next < needed) {
            if (next > SIZE_MAX / 2) { next = needed; break; }
            next *= 2;
        }
        grown = (unsigned char *)realloc(c->receive_buffer, next);
        if (!grown) {
            wss_error(error, error_capacity, "out of memory buffering WSS frame");
            return -1;
        }
        c->receive_buffer = grown;
        c->receive_capacity = next;
    }
    memcpy(c->receive_buffer + c->receive_length, chunk, (size_t)received);
    c->receive_length += (size_t)received;
    return 0;
receive_error:
    wss_error(error, error_capacity, "WSS TLS read failed");
    return -1;
}

static int wss_fragment_append(FlatWssConnection *c, const unsigned char *data,
                               size_t length, size_t maximum,
                               char *error, size_t error_capacity) {
    size_t needed, next;
    unsigned char *grown;
    if (length > maximum || c->fragment_length > maximum - length) {
        wss_error(error, error_capacity, "fragmented WebSocket message exceeds configured limit");
        return -1;
    }
    needed = c->fragment_length + length;
    if (needed > c->fragment_capacity) {
        next = c->fragment_capacity ? c->fragment_capacity : 1024;
        while (next < needed) {
            if (next > maximum / 2) { next = maximum; break; }
            next *= 2;
        }
        if (next < needed) next = needed;
        grown = (unsigned char *)realloc(c->fragment_buffer, next ? next : 1);
        if (!grown) {
            wss_error(error, error_capacity, "out of memory assembling fragmented WebSocket message");
            return -1;
        }
        c->fragment_buffer = grown;
        c->fragment_capacity = next;
    }
    if (length) memcpy(c->fragment_buffer + c->fragment_length, data, length);
    c->fragment_length = needed;
    return 0;
}

int flat_wss_receive(FlatWssConnection *c, long timeout_ms,
                     size_t max_frame_bytes, FlatWsMessage *out,
                     char *error, size_t error_capacity) {
    long long deadline;
    if (out) memset(out, 0, sizeof *out);
    if (!c || !out || timeout_ms <= 0 || max_frame_bytes == 0) {
        wss_error(error, error_capacity, "invalid WSS receive arguments");
        return -1;
    }
    deadline = wss_now_ms() + timeout_ms;

    /* Return control frames independently, but assemble data-message
     * fragments across calls and allow control frames between fragments. */
    for (;;) {
        size_t header_length, payload_offset, frame_length;
        uint64_t payload_length;
        unsigned char first, second;
        int fin, fill_rc;
        unsigned int opcode;
        if (c->receive_length < 2) {
            fill_rc = wss_receive_fill(c, deadline, error, error_capacity);
            if (fill_rc != 0) return fill_rc;
            continue;
        }
        first = c->receive_buffer[0];
        second = c->receive_buffer[1];
        fin = (first & 0x80) != 0;
        opcode = first & 0x0f;
        if ((first & 0x70) || (second & 0x80) ||
            (opcode != 0 && opcode != FLAT_WS_TEXT &&
             opcode != FLAT_WS_BINARY && opcode != FLAT_WS_CLOSE &&
             opcode != FLAT_WS_PING && opcode != FLAT_WS_PONG)) goto protocol_error;
        payload_length = second & 0x7f;
        header_length = 2;
        if (payload_length == 126) {
            if (c->receive_length < 4) {
                fill_rc = wss_receive_fill(c, deadline, error, error_capacity);
                if (fill_rc != 0) return fill_rc;
                continue;
            }
            payload_length = ((uint64_t)c->receive_buffer[2] << 8) | c->receive_buffer[3];
            if (payload_length < 126) goto protocol_error;
            header_length = 4;
        } else if (payload_length == 127) {
            size_t i;
            if (c->receive_length < 10) {
                fill_rc = wss_receive_fill(c, deadline, error, error_capacity);
                if (fill_rc != 0) return fill_rc;
                continue;
            }
            payload_length = 0;
            for (i = 0; i < 8; ++i)
                payload_length = (payload_length << 8) | c->receive_buffer[2 + i];
            if (payload_length <= 65535 || (payload_length >> 63)) goto protocol_error;
            header_length = 10;
        }
        if (payload_length > max_frame_bytes ||
            ((opcode & 8u) && (!fin || payload_length > 125)) ||
            payload_length > SIZE_MAX - header_length) goto protocol_error;
        frame_length = header_length + (size_t)payload_length;
        if (c->receive_length < frame_length) {
            fill_rc = wss_receive_fill(c, deadline, error, error_capacity);
            if (fill_rc != 0) return fill_rc;
            continue;
        }
        payload_offset = header_length;

        if (opcode & 8u) {
            if (opcode == FLAT_WS_CLOSE && payload_length == 1) goto protocol_error;
            out->data = (unsigned char *)malloc(payload_length ? (size_t)payload_length : 1);
            if (!out->data) { wss_error(error, error_capacity, "out of memory allocating WSS control frame"); return -1; }
            if (payload_length) memcpy(out->data, c->receive_buffer + payload_offset, (size_t)payload_length);
            out->length = (size_t)payload_length;
            out->opcode = (FlatWsOpcode)opcode;
        } else if (opcode == FLAT_WS_TEXT || opcode == FLAT_WS_BINARY) {
            if (c->fragment_opcode != 0) goto protocol_error;
            if (fin) {
                out->data = (unsigned char *)malloc(payload_length ? (size_t)payload_length : 1);
                if (!out->data) { wss_error(error, error_capacity, "out of memory allocating WSS message"); return -1; }
                if (payload_length) memcpy(out->data, c->receive_buffer + payload_offset, (size_t)payload_length);
                out->length = (size_t)payload_length;
                out->opcode = (FlatWsOpcode)opcode;
            } else {
                c->fragment_opcode = (FlatWsOpcode)opcode;
                if (wss_fragment_append(c, c->receive_buffer + payload_offset,
                                        (size_t)payload_length, max_frame_bytes,
                                        error, error_capacity) != 0) return -1;
            }
        } else {
            if (c->fragment_opcode == 0) goto protocol_error;
            if (wss_fragment_append(c, c->receive_buffer + payload_offset,
                                    (size_t)payload_length, max_frame_bytes,
                                    error, error_capacity) != 0) return -1;
            if (fin) {
                out->data = (unsigned char *)malloc(c->fragment_length ? c->fragment_length : 1);
                if (!out->data) { wss_error(error, error_capacity, "out of memory completing WSS message"); return -1; }
                if (c->fragment_length) memcpy(out->data, c->fragment_buffer, c->fragment_length);
                out->length = c->fragment_length;
                out->opcode = c->fragment_opcode;
                c->fragment_length = 0;
                c->fragment_opcode = 0;
            }
        }
        c->receive_length -= frame_length;
        if (c->receive_length)
            memmove(c->receive_buffer, c->receive_buffer + frame_length, c->receive_length);
        if (out->data) {
            if (error && error_capacity) error[0] = '\0';
            return 0;
        }
        /* A non-final data frame was consumed; continue under the same
         * deadline until a control frame or complete logical message exists. */
    }
protocol_error:
    wss_error(error, error_capacity, "invalid, oversized, or incomplete WebSocket frame sequence");
    return -1;
}

void flat_wss_close(FlatWssConnection *c, long timeout_ms) {
    if (!c) return;
    if (timeout_ms <= 0) timeout_ms = 100;
    if (c->ssl) {
        if (!c->closed) {
            const unsigned char close_payload[2] = {3, 232};
            (void)send_frame(c, FLAT_WS_CLOSE, close_payload, sizeof close_payload,
                             timeout_ms, NULL, 0);
            c->closed = 1;
        }
        /* Even when the WebSocket CLOSE was already sent/echoed, complete
         * TLS shutdown before releasing the SSL object. */
        ssl_shutdown_safe(c->ssl, c->fd, timeout_ms);
    }
    if (c->ssl) SSL_free(c->ssl);
    if (c->ctx) SSL_CTX_free(c->ctx);
    if (c->fd != WSS_BAD_SOCKET) wss_close_socket(c->fd);
    free(c->receive_buffer);
    free(c->fragment_buffer);
#ifdef _WIN32
    if (c->winsock_started) WSACleanup();
#endif
    free(c);
}
#else
static void wss_error(char *out, size_t cap, const char *message) {
    if (out && cap) snprintf(out, cap, "%s", message ? message : "WSS transport unavailable");
}
struct FlatWssConnection { int unavailable; };
int flat_wss_supported(void){return 0;}
int flat_wss_connect(const char*u,long t,FlatWssConnection**o,char*e,size_t c){(void)u;(void)t;if(o)*o=NULL;wss_error(e,c,"native WSS requires a build with TLS enabled");return -1;}
int flat_wss_send(FlatWssConnection*c,FlatWsOpcode o,const void*d,size_t n,long t,char*e,size_t z){(void)c;(void)o;(void)d;(void)n;(void)t;wss_error(e,z,"native WSS requires TLS");return -1;}
int flat_wss_receive(FlatWssConnection*c,long t,size_t m,FlatWsMessage*o,char*e,size_t z){(void)c;(void)t;(void)m;(void)o;wss_error(e,z,"native WSS requires TLS");return -1;}
void flat_wss_close(FlatWssConnection*c,long t){(void)c;(void)t;}
#endif
