#include "flat_runtime.h"
#include "flat_runtime_ws_server.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET TestSocket;
#define TEST_INVALID_SOCKET INVALID_SOCKET
static void test_close(TestSocket s){if(s!=INVALID_SOCKET)closesocket(s);}
static void test_pause(void){Sleep(5);}
static int test_send(TestSocket s,const unsigned char*p,size_t n){size_t o=0;while(o<n){int k=send(s,(const char*)p+o,(int)(n-o),0);if(k<=0)return -1;o+=(size_t)k;}return 0;}
static int test_recv_all(TestSocket s,unsigned char*p,size_t n){size_t o=0;while(o<n){int k=recv(s,(char*)p+o,(int)(n-o),0);if(k<=0)return -1;o+=(size_t)k;}return 0;}
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <time.h>
typedef int TestSocket;
#define TEST_INVALID_SOCKET (-1)
static void test_close(TestSocket s){if(s>=0)close(s);}
static void test_pause(void){struct timespec ts;ts.tv_sec=0;ts.tv_nsec=5000000L;nanosleep(&ts,NULL);}
static int test_send(TestSocket s,const unsigned char*p,size_t n){size_t o=0;while(o<n){ssize_t k=send(s,p+o,n-o,0);if(k<=0)return -1;o+=(size_t)k;}return 0;}
static int test_recv_all(TestSocket s,unsigned char*p,size_t n){size_t o=0;while(o<n){ssize_t k=recv(s,p+o,n-o,0);if(k<=0)return -1;o+=(size_t)k;}return 0;}
#endif
static const char request[]="GET /queued HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
int main(void){
 FlatRuntime*runtime=NULL;uint64_t listener=0,peer=0,got_listener=0,got_peer=0;uint16_t port=0;
 TestSocket client=TEST_INVALID_SOCKET;struct sockaddr_in addr;char error[256]={0},response[1024];
 const size_t payload_len=3u*1024u*1024u;unsigned char*payload=NULL;unsigned char header[10];unsigned char*received=NULL;
 size_t header_len=0,i;int rc=1,n;
#ifdef _WIN32
 WSADATA wsa;if(WSAStartup(MAKEWORD(2,2),&wsa)!=0)return 2;
#endif
 runtime=flat_runtime_create(NULL);if(!runtime){rc=3;goto done;}
 if(flat_runtime_ws_server_listen(runtime,"127.0.0.1",0,8,&listener,&port,error,sizeof error)!=0||!port)goto done;
 memset(&addr,0,sizeof addr);addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons(port);
 client=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(client==TEST_INVALID_SOCKET)goto done;
 {int receive_window=4096;(void)setsockopt(client,SOL_SOCKET,SO_RCVBUF,(const char*)&receive_window,(int)sizeof receive_window);}
 if(connect(client,(struct sockaddr*)&addr,sizeof addr)!=0||test_send(client,(const unsigned char*)request,sizeof request-1)!=0)goto done;
 for(i=0;i<1000;i++){int q=flat_runtime_ws_server_next_peer(runtime,&got_listener,&got_peer);if(q==1)break;if(q<0)goto done;test_pause();}
 if(i==1000||got_listener!=listener||!got_peer)goto done;peer=got_peer;
 n=(int)recv(client,response,sizeof response-1,0);if(n<=0)goto done;response[n]='\0';if(!strstr(response,"HTTP/1.1 101 Switching Protocols"))goto done;
 payload=(unsigned char*)malloc(payload_len);if(!payload)goto done;for(i=0;i<payload_len;i++)payload[i]=(unsigned char)((i*31u+7u)&255u);
 /* A single frame larger than the per-peer queue is rejected before payload
  * allocation/copying, using the documented backpressure return code. */
 if(flat_runtime_ws_server_send_queued(runtime,peer,FLAT_WS_SERVER_BINARY,
        payload,(unsigned long)(4u*1024u*1024u+1u),error,sizeof error)!=1)goto done;
 /* Queueing copies the payload and must return without waiting for the slow peer. */
 if(flat_runtime_ws_server_send_queued(runtime,peer,FLAT_WS_SERVER_BINARY,payload,(unsigned long)payload_len,error,sizeof error)!=0){fprintf(stderr,"enqueue failed: %s\n",error);goto done;}
 /* Delay reads and constrain the receive window so the service must retain a
  * partial-write offset and resume on subsequent WRITE readiness. */
 test_pause();test_pause();test_pause();
 if(test_recv_all(client,header,2)!=0)goto done;
 if(header[0]!=0x82||header[1]!=127)goto done;
 if(test_recv_all(client,header+2,8)!=0)goto done;
 {uint64_t wire_len=0;for(i=0;i<8;i++)wire_len=(wire_len<<8)|header[2+i];if(wire_len!=payload_len)goto done;}
 received=(unsigned char*)malloc(payload_len);if(!received)goto done;
 if(test_recv_all(client,received,payload_len)!=0||memcmp(received,payload,payload_len)!=0){fprintf(stderr,"queued payload mismatch\n");goto done;}
 if(flat_runtime_ws_server_close_peer(runtime,peer)!=0)goto done;peer=0;
 if(flat_runtime_ws_server_close_listener(runtime,listener)!=0)goto done;listener=0;rc=0;
done:
 free(received);free(payload);
 if(runtime){if(peer)(void)flat_runtime_ws_server_close_peer(runtime,peer);if(listener)(void)flat_runtime_ws_server_close_listener(runtime,listener);}
 test_close(client);if(runtime&&flat_runtime_destroy(runtime)!=0){fprintf(stderr,"runtime destroy failed\n");rc=9;}
#ifdef _WIN32
 WSACleanup();
#endif
 if(rc==0)puts("runtime-ws-outbound-queue-ok");return rc;
}
