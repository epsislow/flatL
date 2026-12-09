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
#include <time.h>
#include <signal.h>

typedef enum ServerMode { SERVER_PARTIAL_FRAME, SERVER_BAD_ACCEPT, SERVER_TLS_STALL, SERVER_FRAGMENTED_MESSAGES } ServerMode;
typedef struct TestServer { int listener; unsigned short port; ServerMode mode; int failed; pthread_t thread; } TestServer;

static void pause_ms(long ms) { struct timespec ts; ts.tv_sec=ms/1000; ts.tv_nsec=(ms%1000)*1000000L; nanosleep(&ts,NULL); }
static long long now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return (long long)ts.tv_sec*1000+ts.tv_nsec/1000000; }
static int read_headers(SSL *ssl, char *buf, size_t cap) {
    size_t used=0;
    while (used+1<cap) { int n=SSL_read(ssl,buf+used,(int)(cap-used-1)); if(n<=0)return -1; used+=(size_t)n;buf[used]=0;if(strstr(buf,"\r\n\r\n"))return 0; }
    return -1;
}

static int ssl_read_exact(SSL *ssl, unsigned char *buf, size_t length) {
    size_t used = 0;
    while (used < length) { int n = SSL_read(ssl, buf + used, (int)(length - used)); if (n <= 0) return -1; used += (size_t)n; }
    return 0;
}
static int server_read_client_frame(SSL *ssl, unsigned expected_opcode,
                                    const unsigned char *expected, size_t expected_length) {
    unsigned char h[2], ext[8], mask[4], payload[256]; size_t length, i; unsigned opcode;
    if (ssl_read_exact(ssl, h, 2) != 0 || !(h[1] & 0x80)) return -1;
    opcode = h[0] & 0x0f; length = h[1] & 0x7f;
    if (length == 126) { if (ssl_read_exact(ssl, ext, 2) != 0) return -1; length = ((size_t)ext[0] << 8) | ext[1]; }
    else if (length == 127) return -1;
    if (length > sizeof payload || ssl_read_exact(ssl, mask, 4) != 0 || ssl_read_exact(ssl, payload, length) != 0) return -1;
    for (i = 0; i < length; ++i) payload[i] ^= mask[i & 3];
    return opcode == expected_opcode && length == expected_length &&
           (!length || memcmp(payload, expected, length) == 0) ? 0 : -1;
}
static int ssl_write_exact(SSL *ssl, const unsigned char *buf, size_t length) {
    size_t used = 0;
    while (used < length) { int n = SSL_write(ssl, buf + used, (int)(length - used)); if (n <= 0) return -1; used += (size_t)n; }
    return 0;
}
static int server_write_frame(SSL *ssl, unsigned char first, const void *payload, size_t length) {
    unsigned char h[4]; int n;
    if (length < 126) { h[0] = first; h[1] = (unsigned char)length; n = 2; }
    else { h[0] = first; h[1] = 126; h[2] = (unsigned char)(length >> 8); h[3] = (unsigned char)length; n = 4; }
    return ssl_write_exact(ssl,h,(size_t)n)==0 && (!length || ssl_write_exact(ssl,(const unsigned char*)payload,length)==0) ? 0 : -1;
}

static void *server_main(void *opaque) {
    TestServer *s=(TestServer*)opaque; SSL_CTX *ctx=NULL; SSL *ssl=NULL; int fd=-1; char request[4096]={0},key[128]={0},accept_value[128]={0}; unsigned char digest[SHA_DIGEST_LENGTH];
    fd=accept(s->listener,NULL,NULL); if(fd<0)goto fail;
    if(s->mode==SERVER_TLS_STALL){pause_ms(700);goto done;}
    ctx=SSL_CTX_new(TLS_server_method()); if(!ctx)goto fail;
    if(SSL_CTX_use_certificate_file(ctx,getenv("WSS_TEST_CERT"),SSL_FILETYPE_PEM)!=1||SSL_CTX_use_PrivateKey_file(ctx,getenv("WSS_TEST_KEY"),SSL_FILETYPE_PEM)!=1)goto fail;
    ssl=SSL_new(ctx); if(!ssl||SSL_set_fd(ssl,fd)!=1||SSL_accept(ssl)!=1)goto done;
    if(read_headers(ssl,request,sizeof request)!=0) {
        if (s->mode == SERVER_BAD_ACCEPT) goto done;
        goto fail;
    }
    { char *p=strstr(request,"Sec-WebSocket-Key:"); char *e; if(!p)goto fail; p+=18; while(*p==' ')p++; e=strstr(p,"\r\n"); if(!e||(size_t)(e-p)>=sizeof key)goto fail; memcpy(key,p,(size_t)(e-p));key[e-p]=0; }
    if(s->mode==SERVER_BAD_ACCEPT) {
        const char bad[]="HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: invalid\r\n\r\n";
        (void)SSL_write(ssl,bad,sizeof bad-1); goto done;
    }
    { char source[256],response[512]; int n; snprintf(source,sizeof source,"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",key); SHA1((unsigned char*)source,strlen(source),digest); EVP_EncodeBlock((unsigned char*)accept_value,digest,sizeof digest); n=snprintf(response,sizeof response,"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",accept_value); if(SSL_write(ssl,response,n)!=n)goto fail; }
    if (s->mode == SERVER_FRAGMENTED_MESSAGES) {
        const unsigned char ping='!';
        const unsigned char close_payload[5]={0x0f,0xa1,'b','y','e'};
        unsigned char *large=(unsigned char*)malloc(131072); size_t i;
        if(!large)goto fail;
        for(i=0;i<131072;i++)large[i]=(unsigned char)(i%251);
        if (server_write_frame(ssl,0x01,"hel",3)!=0 ||
            server_write_frame(ssl,0x89,&ping,1)!=0 ||
            server_write_frame(ssl,0x80,"lo",2)!=0 ||
            server_write_frame(ssl,0x02,large,60000)!=0 ||
            server_write_frame(ssl,0x00,large+60000,60000)!=0 ||
            server_write_frame(ssl,0x80,large+120000,11072)!=0 ||
            server_write_frame(ssl,0x88,close_payload,sizeof close_payload)!=0) { free(large); goto fail; }
        free(large);
        if (server_read_client_frame(ssl,0x0a,&ping,1)!=0 ||
            server_read_client_frame(ssl,0x08,close_payload,sizeof close_payload)!=0) goto fail;
        goto done;
    }
    /* Deliberately split the WebSocket frame header and never complete it.
     * A receive call must honor its own deadline instead of waiting for the
     * rest of the TLS record/frame indefinitely. */
    { const unsigned char partial=0x81; if(SSL_write(ssl,&partial,1)!=1)goto fail; }
    pause_ms(500);
    goto done;
fail: s->failed=1;
done:
    if(ssl){SSL_shutdown(ssl);SSL_free(ssl);} if(ctx)SSL_CTX_free(ctx); if(fd>=0)close(fd); return NULL;
}
static int server_start(TestServer *s, ServerMode mode) {
    struct sockaddr_in addr; socklen_t len=sizeof addr;
    memset(s,0,sizeof *s); s->mode=mode; s->listener=socket(AF_INET,SOCK_STREAM,0); if(s->listener<0)return -1;
    memset(&addr,0,sizeof addr);addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=0;
    if(bind(s->listener,(struct sockaddr*)&addr,sizeof addr)!=0||listen(s->listener,1)!=0||getsockname(s->listener,(struct sockaddr*)&addr,&len)!=0)return -1;
    s->port=ntohs(addr.sin_port); return pthread_create(&s->thread,NULL,server_main,s);
}
static int server_finish(TestServer *s) { pthread_join(s->thread,NULL);close(s->listener);return s->failed?-1:0; }
static int connect_expected_failure(unsigned short port,const char *host,long timeout) {
    char url[256],error[256]={0}; FlatWsConnection *c=NULL; int rc;
    snprintf(url,sizeof url,"wss://%s:%u/robustness",host,(unsigned)port);
    rc=flat_ws_connect(url,timeout,&c,error,sizeof error);
    if(c)flat_ws_close(c,100);
    return rc!=0;
}
int main(int argc,char **argv) {
    const char *cert,*key; TestServer s; FlatWsConnection *c=NULL; FlatWsMessage m; char url[256],error[256]={0}; long long started; int rc=1;
    signal(SIGPIPE,SIG_IGN);
    if(argc!=3){fprintf(stderr,"usage: %s cert key\n",argv[0]);return 2;}
    cert=argv[1];key=argv[2];setenv("SSL_CERT_FILE",cert,1);setenv("WSS_TEST_CERT",cert,1);setenv("WSS_TEST_KEY",key,1);

    if(server_start(&s,SERVER_PARTIAL_FRAME)!=0)goto done;
    snprintf(url,sizeof url,"wss://localhost:%u/robustness",(unsigned)s.port);
    if(flat_ws_connect(url,2000,&c,error,sizeof error)!=0){fprintf(stderr,"valid connect failed: %s\n",error);server_finish(&s);goto done;}
    memset(&m,0,sizeof m);started=now_ms();
    { int receive_rc=flat_ws_receive(c,150,1024,&m,error,sizeof error); long long elapsed=now_ms()-started;
      if(receive_rc!=1||elapsed<100||elapsed>600){fprintf(stderr,"incomplete-frame timeout rc=%d elapsed=%lld error=%s\n",receive_rc,elapsed,error);flat_ws_close(c,100);c=NULL;server_finish(&s);goto done;} }
    /* Stop/close must not wait for the peer's TLS close_notify indefinitely.
     * This server intentionally remains idle after the partial frame. */
    started=now_ms();
    flat_ws_close(c,150);c=NULL;
    if(now_ms()-started>450){fprintf(stderr,"bounded TLS shutdown exceeded deadline: %lldms\n",now_ms()-started);server_finish(&s);goto done;}
    if(server_finish(&s)!=0)goto done;

    if(server_start(&s,SERVER_BAD_ACCEPT)!=0)goto done;
    if(!connect_expected_failure(s.port,"localhost",1500)){fprintf(stderr,"invalid Upgrade accept was accepted\n");server_finish(&s);goto done;}
    if(server_finish(&s)!=0)goto done;

    if(server_start(&s,SERVER_TLS_STALL)!=0)goto done;
    started=now_ms();
    if(!connect_expected_failure(s.port,"localhost",200)){fprintf(stderr,"TLS stall unexpectedly connected\n");server_finish(&s);goto done;}
    if(now_ms()-started>900){fprintf(stderr,"TLS handshake timeout exceeded: %lldms\n",now_ms()-started);server_finish(&s);goto done;}
    if(server_finish(&s)!=0)goto done;

    if(server_start(&s,SERVER_BAD_ACCEPT)!=0)goto done;
    if(!connect_expected_failure(s.port,"127.0.0.1",1500)){fprintf(stderr,"hostname mismatch was accepted\n");server_finish(&s);goto done;}
    if(server_finish(&s)!=0)goto done;

    if(server_start(&s,SERVER_FRAGMENTED_MESSAGES)!=0)goto done;
    snprintf(url,sizeof url,"wss://localhost:%u/fragmented",(unsigned)s.port);
    if(flat_ws_connect(url,2000,&c,error,sizeof error)!=0){fprintf(stderr,"fragmented-message connect failed: %s\n",error);server_finish(&s);goto done;}
    memset(&m,0,sizeof m);
    if(flat_ws_receive(c,1000,1024,&m,error,sizeof error)!=0 || m.opcode!=FLAT_WS_PING || m.length!=1 || m.data[0]!='!') { fprintf(stderr,"interleaved PING was not received\n");flat_ws_message_free(&m);flat_ws_close(c,100);c=NULL;server_finish(&s);goto done; }
    if(flat_ws_send(c,FLAT_WS_PONG,m.data,m.length,500,error,sizeof error)!=0){flat_ws_message_free(&m);flat_ws_close(c,100);c=NULL;server_finish(&s);goto done;}
    flat_ws_message_free(&m);
    if(flat_ws_receive(c,1000,1024,&m,error,sizeof error)!=0 || m.opcode!=FLAT_WS_TEXT || m.length!=5 || memcmp(m.data,"hello",5)!=0) { fprintf(stderr,"fragmented TEXT message was not assembled: %s\n",error);flat_ws_message_free(&m);flat_ws_close(c,100);c=NULL;server_finish(&s);goto done; }
    flat_ws_message_free(&m);
    if(flat_ws_receive(c,2000,262144,&m,error,sizeof error)!=0 || m.opcode!=FLAT_WS_BINARY || m.length!=131072) { fprintf(stderr,"large fragmented BINARY message was not assembled: %s\n",error);flat_ws_message_free(&m);flat_ws_close(c,100);c=NULL;server_finish(&s);goto done; }
    { size_t i; for(i=0;i<m.length;i++) if(m.data[i]!=(unsigned char)(i%251)){fprintf(stderr,"large BINARY payload mismatch at %zu\n",i);flat_ws_message_free(&m);flat_ws_close(c,100);c=NULL;server_finish(&s);goto done;} }
    flat_ws_message_free(&m);
    { const unsigned char expected_close[5]={0x0f,0xa1,'b','y','e'};
    if(flat_ws_receive(c,1000,1024,&m,error,sizeof error)!=0 || m.opcode!=FLAT_WS_CLOSE || m.length!=5 || memcmp(m.data,expected_close,5)!=0) { fprintf(stderr,"CLOSE status/reason was not preserved: %s\n",error);flat_ws_message_free(&m);flat_ws_close(c,100);c=NULL;server_finish(&s);goto done; }
    if(flat_ws_send(c,FLAT_WS_CLOSE,m.data,m.length,500,error,sizeof error)!=0){flat_ws_message_free(&m);flat_ws_close(c,100);c=NULL;server_finish(&s);goto done;}
    }
    flat_ws_message_free(&m);flat_ws_close(c,100);c=NULL;if(server_finish(&s)!=0)goto done;
    rc=0;
done:
    if(c)flat_ws_close(c,100);
    if(!rc)puts("WSS_ROBUSTNESS_OK");
    return rc;
}
