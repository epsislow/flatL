#ifndef _WIN32
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static int request(unsigned port, const char *path, const char *status,
                   const char *body) {
    int fd, n; struct sockaddr_in addr; char response[8192]; ssize_t got;
    fd = socket(AF_INET, SOCK_STREAM, 0); if (fd < 0) return 1;
    memset(&addr, 0, sizeof addr); addr.sin_family=AF_INET;
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK); addr.sin_port=htons((unsigned short)port);
    if (connect(fd,(struct sockaddr *)&addr,sizeof addr)!=0) { close(fd); return 2; }
    n=snprintf(response,sizeof response,"GET %s HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n",path);
    if(n<0 || (size_t)n>=sizeof response || send(fd,response,(size_t)n,0)!=n){close(fd);return 3;}
    got=recv(fd,response,sizeof response-1,0); if(got<=0){close(fd);return 4;}
    { size_t used=(size_t)got; while(used<sizeof response-1u) { got=recv(fd,response+used,sizeof response-1u-used,0); if(got<=0)break; used+=(size_t)got; } response[used]='\0'; }
    close(fd);
    if(!strstr(response,status) || (body && !strstr(response,body))) {
        fprintf(stderr,"unexpected response for %s: %s\n",path,response); return 5;
    }
    return 0;
}
int main(int argc,char **argv){unsigned long p;if(argc!=2)return 2;p=strtoul(argv[1],NULL,10);if(!p||p>65535)return 2;
    if(request((unsigned)p,"/health","200 OK","\"status\":\"ok\""))return 10;
    if(request((unsigned)p,"/ready","200 OK","ready"))return 11;
    if(request((unsigned)p,"/metrics","200 OK","flat_tunnel_up 1"))return 12;
    if(request((unsigned)p,"/metrics","200 OK","flat_tunnel_tenant_peers_active{tenant=\"alpha\"} 0"))return 14;
    if(request((unsigned)p,"/missing","404 Not Found","not found"))return 13;
    return 0;
}
#else
int main(void){return 0;}
#endif
