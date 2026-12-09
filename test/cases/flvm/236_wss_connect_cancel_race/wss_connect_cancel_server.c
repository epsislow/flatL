#define _POSIX_C_SOURCE 200809L
#include <openssl/ssl.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
static void pause_ms(long ms) { struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }
static int read_request(SSL *ssl, char *request, size_t cap) { size_t used=0; while (used+1<cap) { int n=SSL_read(ssl,request+used,(int)(cap-used-1)); if(n<=0)return -1; used+=(size_t)n; request[used]=0; if(strstr(request,"\r\n\r\n"))return 0; } return -1; }
static int send_upgrade(SSL *ssl, const char *request) { char key[128]={0},src[256],accept[128],response[512]; unsigned char digest[SHA_DIGEST_LENGTH]; char *p=strstr(request,"Sec-WebSocket-Key:"); if(!p)return -1; p+=18; while(*p==' ')p++; char *e=strstr(p,"\r\n"); if(!e||(size_t)(e-p)>=sizeof key)return -1; memcpy(key,p,(size_t)(e-p)); key[e-p]=0; snprintf(src,sizeof src,"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",key); SHA1((unsigned char*)src,strlen(src),digest); EVP_EncodeBlock((unsigned char*)accept,digest,sizeof digest); int n=snprintf(response,sizeof response,"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",accept); return SSL_write(ssl,response,n)==n?0:-1; }
int main(int argc,char **argv) {
    int fd=-1,client[3]={-1,-1,-1},rc=1,i; struct sockaddr_in a; socklen_t alen=sizeof a;
    SSL_CTX *ctx=NULL; SSL *ssl[3]={NULL,NULL,NULL}; char req[3][4096];
    signal(SIGPIPE,SIG_IGN);
    if(argc==2&&strcmp(argv[1],"--pick-port")==0){fd=socket(AF_INET,SOCK_STREAM,0);memset(&a,0,sizeof a);a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(bind(fd,(void*)&a,sizeof a)||getsockname(fd,(void*)&a,&alen))return 2;printf("%u\n",ntohs(a.sin_port));close(fd);return 0;}
    if(argc!=6||strcmp(argv[1],"--server"))return 2;
    ctx=SSL_CTX_new(TLS_server_method());if(!ctx||SSL_CTX_use_certificate_file(ctx,argv[2],SSL_FILETYPE_PEM)!=1||SSL_CTX_use_PrivateKey_file(ctx,argv[3],SSL_FILETYPE_PEM)!=1)goto done;
    fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)goto done;memset(&a,0,sizeof a);a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons((unsigned short)atoi(argv[4]));if(bind(fd,(void*)&a,sizeof a)||listen(fd,3))goto done;
    puts("WSS_CONNECT_CANCEL_SERVER_READY");fflush(stdout);
    for(i=0;i<1;i++){
        char count_text[16];
        client[i]=accept(fd,NULL,NULL);if(client[i]<0)goto done;
        ssl[i]=SSL_new(ctx);if(!ssl[i]||SSL_set_fd(ssl[i],client[i])!=1||SSL_accept(ssl[i])!=1||read_request(ssl[i],req[i],sizeof req[i]))goto done;
        {FILE *m=fopen(argv[5],"w");if(m){snprintf(count_text,sizeof count_text,"%d",i+1);fputs(count_text,m);fclose(m);}}
        pause_ms(300);
        if(send_upgrade(ssl[i],req[i])!=0)goto done;
        /* The client closes this connection after observing runtime cancellation. */
        pause_ms(50);
        (void)SSL_shutdown(ssl[i]);SSL_free(ssl[i]);ssl[i]=NULL;close(client[i]);client[i]=-1;
    }
    /* Keep listening briefly: queued callers must be rejected locally after
     * CANCEL, not allowed to start another TCP/TLS/Upgrade attempt. */
    {
        fd_set readfds; struct timeval tv; int ready;
        FD_ZERO(&readfds); FD_SET(fd, &readfds); tv.tv_sec=1; tv.tv_usec=0;
        ready=select(fd+1,&readfds,NULL,NULL,&tv);
        if(ready>0){int extra=accept(fd,NULL,NULL);if(extra>=0){close(extra);fprintf(stderr,"unexpected post-CANCEL connection attempt\n");goto done;}}
        else if(ready<0) goto done;
    }
    rc=0;puts("WSS_CONNECT_CANCEL_SERVER_DONE accepted=1 post_cancel_attempts=0");
done:
    for(i=0;i<3;i++){if(ssl[i]){(void)SSL_shutdown(ssl[i]);SSL_free(ssl[i]);}if(client[i]>=0)close(client[i]);}
    if(fd>=0) close(fd);
    if(ctx) SSL_CTX_free(ctx);
    return rc;
}
