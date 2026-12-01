#include "flat_tunnel_tcp_bridge.h"
#include "flat_time.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)
typedef struct State { int opened, open_failed, closed, shutdowns, errors; unsigned window_updates; unsigned char data[64]; size_t data_len; } State;
static int send_message(void *ctx,uint64_t peer,const FlatTunnelMessage *m){State*s=ctx;(void)peer;if(m->type==FLAT_TUNNEL_TCP_OPENED){if(m->status==0)s->opened++;else s->open_failed++;}else if(m->type==FLAT_TUNNEL_TCP_DATA){if(m->data_length>sizeof(s->data)-s->data_len)return -1;memcpy(s->data+s->data_len,m->data,m->data_length);s->data_len+=m->data_length;}else if(m->type==FLAT_TUNNEL_TCP_SHUTDOWN_WRITE)s->shutdowns++;else if(m->type==FLAT_TUNNEL_TCP_CLOSE)s->closed++;else if(m->type==FLAT_TUNNEL_WINDOW_UPDATE)s->window_updates+=m->credit;return 0;}
static void on_event(void *ctx,uint64_t peer,uint32_t channel,const char *event,const char *error){State*s=ctx;(void)peer;(void)channel;(void)error;if(strcmp(event,"error")==0)s->errors++;}
static void pause_ms(unsigned ms){double end=flat_time_monotonic_ms()+ms;while(flat_time_monotonic_ms()<end){}}
int main(void){
 FlatTcpAddress a,bound;FlatTcpDescriptor listener=FLAT_TCP_INVALID_DESCRIPTOR,accepted=FLAT_TCP_INVALID_DESCRIPTOR;FlatTunnelDestinationPolicyConfig pc;FlatTunnelPortRange pr;FlatTunnelDestinationPolicy*policy;FlatTunnelTcpBridgeConfig cfg;FlatTunnelTcpBridgeCallbacks cb;FlatTunnelTcpBridge*b;FlatTunnelMessage m;State st;unsigned i;char buf[32];long n;
 CHECK(flat_tcp_platform_init()==0);CHECK(flat_tcp_address_parse("127.0.0.1",0,&a)==0);CHECK(flat_tcp_socket_listen(&a,8,&listener,&bound)==0);
 memset(&pc,0,sizeof pc);pr.first=bound.port;pr.last=bound.port;pc.allowed_hosts=(const char*const[]){"localhost"};pc.allowed_host_count=1;pc.allowed_ports=&pr;pc.allowed_port_count=1;pc.allow_loopback_addresses=1;policy=flat_tunnel_destination_policy_create(&pc,NULL,0);CHECK(policy!=NULL);
 memset(&cfg,0,sizeof cfg);cfg.open.resolver_workers=1;cfg.open.max_pending=4;cfg.open.max_channels=4;cfg.open.timeout_ms=5000;cfg.forward.max_channels=4;cfg.forward.per_channel_buffer_bytes=4096;cfg.forward.total_buffer_bytes=16384;cfg.forward.io_budget_bytes=4096;cfg.forward.window_bytes=4096;cfg.forward.session_window_bytes=8192;
 memset(&cb,0,sizeof cb);cb.send_message=send_message;cb.on_channel_event=on_event;memset(&st,0,sizeof st);b=flat_tunnel_tcp_bridge_create(policy,&cfg,&cb,&st);CHECK(b!=NULL);
 memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_TCP_OPEN;m.channel_id=21;m.host=(const unsigned char*)"localhost";m.host_length=9;m.port=bound.port;CHECK(flat_tunnel_tcp_bridge_message(b,55,&m)==0);
 for(i=0;i<2000&&!st.opened&&!st.open_failed;i++){flat_tunnel_tcp_bridge_poll(b);if(accepted==FLAT_TCP_INVALID_DESCRIPTOR)(void)flat_tcp_socket_accept(listener,&accepted,NULL);pause_ms(2);}CHECK(st.opened==1&&st.open_failed==0);CHECK(st.window_updates==12288);CHECK(accepted!=FLAT_TCP_INVALID_DESCRIPTOR);CHECK(flat_tunnel_tcp_bridge_channels(b)==1);
 memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_TCP_DATA;m.channel_id=21;m.data=(const unsigned char*)"hello";m.data_length=5;CHECK(flat_tunnel_tcp_bridge_message(b,55,&m)==0);
 n=-1;for(i=0;i<1000&&n<0;i++){flat_tunnel_tcp_bridge_poll(b);n=flat_tcp_socket_read(accepted,buf,sizeof buf);if(n<0)pause_ms(1);}CHECK(n==5&&memcmp(buf,"hello",5)==0);
 memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_WINDOW_UPDATE;m.channel_id=0;m.credit=8192;CHECK(flat_tunnel_tcp_bridge_message(b,55,&m)==0);m.channel_id=21;m.credit=4096;CHECK(flat_tunnel_tcp_bridge_message(b,55,&m)==0);CHECK(flat_tcp_socket_write(accepted,"world",5)==5);for(i=0;i<1000&&st.data_len<5;i++){flat_tunnel_tcp_bridge_poll(b);pause_ms(1);}CHECK(st.data_len==5&&memcmp(st.data,"world",5)==0);
 memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_TCP_SHUTDOWN_WRITE;m.channel_id=21;CHECK(flat_tunnel_tcp_bridge_message(b,55,&m)==0);
 for(i=0;i<1000;i++){flat_tunnel_tcp_bridge_poll(b);n=flat_tcp_socket_read(accepted,buf,sizeof buf);if(n==0)break;pause_ms(1);}CHECK(n==0);
 CHECK(flat_tcp_socket_shutdown_write(accepted)==0);for(i=0;i<1000&&st.shutdowns==0;i++){flat_tunnel_tcp_bridge_poll(b);pause_ms(1);}CHECK(st.shutdowns==1);
 for(i=0;i<1000&&st.closed==0;i++){flat_tunnel_tcp_bridge_poll(b);pause_ms(1);}CHECK(st.closed==1);CHECK(st.errors==0);CHECK(flat_tunnel_tcp_bridge_channels(b)==0);CHECK(flat_tunnel_tcp_bridge_buffered(b)==0);
 /* A peer disconnect tears down an established channel without echoing TCP_CLOSE. */
 m.type=FLAT_TUNNEL_TCP_OPEN;m.channel_id=22;m.host=(const unsigned char*)"localhost";m.host_length=9;m.port=bound.port;CHECK(flat_tunnel_tcp_bridge_message(b,55,&m)==0);
 for(i=0;i<2000&&st.opened<2&&!st.open_failed;i++){flat_tunnel_tcp_bridge_poll(b);if(accepted==FLAT_TCP_INVALID_DESCRIPTOR)(void)flat_tcp_socket_accept(listener,&accepted,NULL);pause_ms(2);}
 CHECK(st.opened==2&&accepted!=FLAT_TCP_INVALID_DESCRIPTOR);{int close_count=st.closed;flat_tunnel_tcp_bridge_peer_closed(b,55);CHECK(st.closed==close_count);}
 CHECK(flat_tunnel_tcp_bridge_channels(b)==0);CHECK(flat_tcp_socket_close(accepted)==0);accepted=FLAT_TCP_INVALID_DESCRIPTOR;
 flat_tunnel_tcp_bridge_destroy(b);flat_tunnel_destination_policy_destroy(policy);if(accepted!=FLAT_TCP_INVALID_DESCRIPTOR)CHECK(flat_tcp_socket_close(accepted)==0);CHECK(flat_tcp_socket_close(listener)==0);CHECK(flat_tcp_platform_cleanup()==0);puts("tunnel-tcp-bridge-validated");return 0;
}
