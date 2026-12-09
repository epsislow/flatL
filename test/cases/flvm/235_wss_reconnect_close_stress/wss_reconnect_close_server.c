#define _POSIX_C_SOURCE 200809L
#include <openssl/ssl.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CYCLES 20
static int read_exact(SSL *s, void *data, size_t n) { unsigned char *p=data; while(n){int r=SSL_read(s,p,(int)n);if(r<=0)return -1;p+=r;n-=(size_t)r;}return 0; }
static int write_all(SSL *s, const void *data, size_t n) { const unsigned char *p=data; while(n){int r=SSL_write(s,p,(int)n);if(r<=0)return -1;p+=r;n-=(size_t)r;}return 0; }
static int upgrade(SSL *ssl) {
    char req[4096]={0}, key[128]={0}, acceptv[128], source[256], response[512], *p, *e;
    unsigned char digest[SHA_DIGEST_LENGTH]; size_t used=0; int n;
    while(used+1<sizeof req){int r=SSL_read(ssl,req+used,(int)(sizeof req-used-1));if(r<=0)return -1;used+=(size_t)r;req[used]=0;if(strstr(req,"\r\n\r\n"))break;}
    p=strstr(req,"Sec-WebSocket-Key:");if(!p)return -1;p+=18;while(*p==' ')p++;e=strstr(p,"\r\n");if(!e||(size_t)(e-p)>=sizeof key)return -1;memcpy(key,p,(size_t)(e-p));key[e-p]=0;
    snprintf(source,sizeof source,"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",key);SHA1((unsigned char*)source,strlen(source),digest);EVP_EncodeBlock((unsigned char*)acceptv,digest,sizeof digest);
    n=snprintf(response,sizeof response,"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",acceptv);return write_all(ssl,response,(size_t)n);
}
static int read_close(SSL *ssl) {
    unsigned char h[2], ext[8], mask[4], payload[125]; unsigned long long len; size_t i;
    if (read_exact(ssl, h, 2) != 0) return -1;
    len = h[1] & 127;
    if(len==126){if(read_exact(ssl,ext,2)!=0)return -1;len=((unsigned long long)ext[0]<<8)|ext[1];}
    else if(len==127){if(read_exact(ssl,ext,8)!=0)return -1;len=0;for(i=0;i<8;i++)len=(len<<8)|ext[i];}
    if((h[1]&0x80)==0||len>sizeof payload||read_exact(ssl,mask,4)!=0||read_exact(ssl,payload,(size_t)len)!=0)return -1;
    for(i=0;i<(size_t)len;i++)payload[i]^=mask[i&3];
    return ((h[0]&15)==8 && len>=2) ? 0 : -1;
}
int main(int argc,char **argv) {
    int listener=-1, i, rc=1; struct sockaddr_in addr; socklen_t alen=sizeof addr; SSL_CTX *ctx=NULL;
    signal(SIGPIPE,SIG_IGN);
    if(argc==2&&!strcmp(argv[1],"--pick-port")){int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 2;memset(&addr,0,sizeof addr);addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(bind(fd,(struct sockaddr*)&addr,sizeof addr)||getsockname(fd,(struct sockaddr*)&addr,&alen))return 2;printf("%u\n",ntohs(addr.sin_port));close(fd);return 0;}
    if(argc!=4||strcmp(argv[1],"--server"))return 2;
    ctx=SSL_CTX_new(TLS_server_method());if(!ctx||SSL_CTX_use_certificate_file(ctx,argv[2],SSL_FILETYPE_PEM)!=1||SSL_CTX_use_PrivateKey_file(ctx,argv[3],SSL_FILETYPE_PEM)!=1)goto done;
    listener=socket(AF_INET,SOCK_STREAM,0);if(listener<0)goto done;memset(&addr,0,sizeof addr);addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons((unsigned short)atoi(getenv("FLAT_TEST_WSS_PORT")));
    if(bind(listener,(struct sockaddr*)&addr,sizeof addr)||listen(listener,8))goto done;
    puts("WSS_RECONNECT_SERVER_READY");fflush(stdout);
    for(i=0;i<CYCLES;i++){
        int fd=accept(listener,NULL,NULL);SSL *ssl;unsigned char close_frame[4]={0x88,0x02,0x03,0xe8};
        if (fd < 0) goto done;
        ssl = SSL_new(ctx);
        if (!ssl || SSL_set_fd(ssl, fd) != 1 || SSL_accept(ssl) != 1 || upgrade(ssl) != 0) {
            if (ssl) SSL_free(ssl);
            close(fd);
            goto done;
        }
        if(i&1){if(write_all(ssl,close_frame,sizeof close_frame)!=0||read_close(ssl)!=0){SSL_free(ssl);close(fd);goto done;}}
        else {if(read_close(ssl)!=0||write_all(ssl,close_frame,sizeof close_frame)!=0){SSL_free(ssl);close(fd);goto done;}}
        (void)SSL_shutdown(ssl);SSL_free(ssl);close(fd);
    }
    puts("WSS_RECONNECT_SERVER_DONE");rc=0;
done:if(listener>=0)close(listener);if(ctx)SSL_CTX_free(ctx);return rc;
}
