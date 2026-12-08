#include "flat_tls_tcp_bridge.h"
#include <stdio.h>
typedef struct Probe { size_t cipher_calls, plain_calls; } Probe;
static int enqueue(void *p, const void *data, size_t n) { Probe *x=(Probe*)p; if(!data||!n)return -1; x->cipher_calls++; return 0; }
static int deliver(void *p, const void *data, size_t n) { Probe *x=(Probe*)p; if(!data||!n)return -1; x->plain_calls++; return 0; }
int main(int argc,char **argv) {
 FlatTlsContext *c=NULL,*s=NULL; FlatTlsStream *cs=NULL,*ss=NULL; FlatTlsTcpBridge *cb=NULL,*sb=NULL; Probe cp={0,0},sp={0,0}; int rc=1;
 if(argc!=3)return 2;
 c=flat_tls_client_context_create(0,NULL); s=flat_tls_server_context_create(argv[1],argv[2],0,NULL); if(!c||!s)goto done;
 cs=flat_tls_stream_create(c,FLAT_TLS_CLIENT,"localhost",65536,65536); ss=flat_tls_stream_create(s,FLAT_TLS_SERVER,NULL,65536,65536); if(!cs||!ss)goto done;
 cb=flat_tls_tcp_bridge_create(cs,enqueue,deliver,&cp,65536); sb=flat_tls_tcp_bridge_create(ss,enqueue,deliver,&sp,65536); if(!cb||!sb)goto done;
 (void)flat_tls_tcp_bridge_pump(cb); if(!cp.cipher_calls)goto done;
 rc=0; puts("TLS TCP bridge callback and handshake-output smoke: PASS");
done: flat_tls_tcp_bridge_destroy(cb); flat_tls_tcp_bridge_destroy(sb); flat_tls_stream_destroy(cs); flat_tls_stream_destroy(ss); flat_tls_context_destroy(c); flat_tls_context_destroy(s); return rc;
}
