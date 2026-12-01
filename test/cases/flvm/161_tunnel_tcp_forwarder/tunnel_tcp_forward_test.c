#include "flat_tunnel_tcp_forward.h"
#include "flat_time.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)
typedef struct State { unsigned char received[128]; size_t length; int shutdowns; int closed; int errors; int backpressure; unsigned updates; } State;
static int send_data(void *ctx,uint64_t peer,uint32_t channel,const unsigned char *p,size_t n){State*s=ctx;(void)peer;(void)channel;if(s->backpressure){s->backpressure=0;return 1;}if(n>sizeof(s->received)-s->length)return -1;memcpy(s->received+s->length,p,n);s->length+=n;return 0;}
static int send_window(void *ctx,uint64_t peer,uint32_t channel,uint32_t credit){State*s=ctx;(void)peer;(void)channel;if(!credit)return -1;s->updates+=credit;return 0;}
static int send_shutdown(void *ctx,uint64_t peer,uint32_t channel){State*s=ctx;(void)peer;(void)channel;s->shutdowns++;return 0;}
static void on_event(void *ctx,uint64_t peer,uint32_t channel,FlatTunnelTcpForwardEvent ev,const char *error){State*s=ctx;(void)peer;(void)channel;(void)error;if(ev==FLAT_TUNNEL_TCP_FORWARD_CLOSED)s->closed++;if(ev==FLAT_TUNNEL_TCP_FORWARD_ERROR)s->errors++;}
static void pause_ms(unsigned ms){double end=flat_time_monotonic_ms()+ms;while(flat_time_monotonic_ms()<end){} }
int main(void){
 FlatTcpAddress a,bound;FlatTcpDescriptor listener=FLAT_TCP_INVALID_DESCRIPTOR,client=FLAT_TCP_INVALID_DESCRIPTOR,accepted=FLAT_TCP_INVALID_DESCRIPTOR;
 FlatTunnelTcpForwardConfig cfg;FlatTunnelTcpForwardCallbacks cb;FlatTunnelTcpForwarder*f;State st;unsigned i;char buf[64];long n;int cr;size_t got;unsigned char fill[64];
 CHECK(flat_tcp_platform_init()==0);CHECK(flat_tcp_address_parse("127.0.0.1",0,&a)==0);CHECK(flat_tcp_socket_listen(&a,8,&listener,&bound)==0);
 CHECK(flat_tcp_socket_create_for_address(&bound,&client)==0);cr=flat_tcp_socket_connect(client,&bound);CHECK(cr==0||cr==1);
 for(i=0;i<1000&&accepted==FLAT_TCP_INVALID_DESCRIPTOR;i++){(void)flat_tcp_socket_accept(listener,&accepted,NULL);if(accepted==FLAT_TCP_INVALID_DESCRIPTOR)pause_ms(1);}CHECK(accepted!=FLAT_TCP_INVALID_DESCRIPTOR);
 memset(&cfg,0,sizeof cfg);cfg.max_channels=4;cfg.per_channel_buffer_bytes=64;cfg.total_buffer_bytes=128;cfg.io_budget_bytes=32;cfg.window_bytes=64;cfg.session_window_bytes=96;
 memset(&cb,0,sizeof cb);cb.send_data=send_data;cb.send_shutdown_write=send_shutdown;cb.send_window_update=send_window;cb.on_event=on_event;memset(&st,0,sizeof st);
 f=flat_tunnel_tcp_forward_create(&cfg,&cb,&st);CHECK(f!=NULL);CHECK(flat_tunnel_tcp_forward_attach(f,7,11,accepted)==0);accepted=FLAT_TCP_INVALID_DESCRIPTOR;CHECK(flat_tunnel_tcp_forward_advertise_session_window(f,7)==0);CHECK(flat_tunnel_tcp_forward_advertise_session_window(f,7)==0);
 CHECK(flat_tunnel_tcp_forward_attach(f,7,11,client)==1);CHECK(flat_tunnel_tcp_forward_add_peer_credit(f,7,11,64)==0);CHECK(flat_tunnel_tcp_forward_add_peer_credit(f,7,11,1)==-1);CHECK(flat_tunnel_tcp_forward_add_peer_credit(f,7,0,96)==0);CHECK(flat_tunnel_tcp_forward_add_peer_credit(f,7,0,1)==-1);
 memset(fill,'q',sizeof fill);CHECK(flat_tunnel_tcp_forward_peer_data(f,7,11,fill,sizeof fill)==0);
 CHECK(flat_tunnel_tcp_forward_peer_data(f,7,11,(const unsigned char*)"x",1)==-1);
 CHECK(flat_tunnel_tcp_forward_buffered(f)==sizeof fill);
 got=0;for(i=0;i<1000&&got<sizeof fill;i++){flat_tunnel_tcp_forward_poll(f);n=flat_tcp_socket_read(client,buf,sizeof buf);if(n>0){CHECK(memcmp(buf,"qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqq",(size_t)n<32?(size_t)n:32)==0);got+=(size_t)n;}else pause_ms(1);}CHECK(got==sizeof fill);CHECK(flat_tunnel_tcp_forward_buffered(f)==0);
 CHECK(flat_tunnel_tcp_forward_peer_data(f,7,11,(const unsigned char*)"hello",5)==0);
 for(i=0;i<1000;i++){flat_tunnel_tcp_forward_poll(f);n=flat_tcp_socket_read(client,buf,sizeof buf);if(n>0)break;pause_ms(1);}CHECK(n==5&&memcmp(buf,"hello",5)==0);
 st.backpressure=1;CHECK(flat_tcp_socket_write(client,"world",5)==5);
 for(i=0;i<1000&&st.length<5;i++){flat_tunnel_tcp_forward_poll(f);pause_ms(1);}CHECK(st.length==5&&memcmp(st.received,"world",5)==0);CHECK(st.updates>=69);
 CHECK(flat_tunnel_tcp_forward_peer_shutdown_write(f,7,11)==0);
 for(i=0;i<1000;i++){flat_tunnel_tcp_forward_poll(f);n=flat_tcp_socket_read(client,buf,sizeof buf);if(n==0)break;pause_ms(1);}CHECK(n==0);
 CHECK(flat_tcp_socket_shutdown_write(client)==0);
 for(i=0;i<1000&&st.shutdowns==0;i++){flat_tunnel_tcp_forward_poll(f);pause_ms(1);}CHECK(st.shutdowns==1);
 for(i=0;i<1000&&st.closed==0;i++){flat_tunnel_tcp_forward_poll(f);pause_ms(1);}CHECK(st.closed==1);CHECK(st.errors==0);CHECK(flat_tunnel_tcp_forward_channels(f)==0);CHECK(flat_tunnel_tcp_forward_buffered(f)==0);
 flat_tunnel_tcp_forward_destroy(f);CHECK(flat_tcp_socket_close(client)==0);CHECK(flat_tcp_socket_close(listener)==0);CHECK(flat_tcp_platform_cleanup()==0);
 puts("tunnel-tcp-forwarder-validated");return 0;
}
