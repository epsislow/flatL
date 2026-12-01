#include "flat_tunnel_tcp_listener.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)
typedef struct State {
    uint16_t port;
    uint32_t listener_channel, accepted_channels[4];
    uint64_t peer;
    int listen_ok, accepted, stopped;
    FlatTcpDescriptor accepted_sockets[4];
    FlatTcpAddress remotes[4];
} State;
static int on_accept(void *ctx,uint64_t peer,uint32_t listener,uint32_t channel,FlatTcpDescriptor socket,const FlatTcpAddress *remote){State*s=ctx;int i=s->accepted;(void)listener;if(i>=4)return -1;s->peer=peer;s->accepted_channels[i]=channel;s->accepted_sockets[i]=socket;s->remotes[i]=*remote;s->accepted++;return 0;}
static void on_listen(void *ctx,uint64_t peer,uint32_t channel,int status,uint16_t port,const char *error){State*s=ctx;(void)peer;(void)error;s->listener_channel=channel;s->port=port;s->listen_ok=status==0?1:-1;}
static void on_stopped(void *ctx,uint64_t peer,uint32_t channel){State*s=ctx;(void)peer;(void)channel;s->stopped++;}
int main(void){
 FlatTunnelTcpListenerConfig cfg;FlatTunnelTcpListenerCallbacks cb;FlatTunnelTcpListenerManager*m;FlatTunnelMessage msg;FlatTcpAddress address;FlatTcpDescriptor clients[2]={FLAT_TCP_INVALID_DESCRIPTOR,FLAT_TCP_INVALID_DESCRIPTOR};State st;unsigned i;
 memset(&st,0,sizeof st);for(i=0;i<4;i++)st.accepted_sockets[i]=FLAT_TCP_INVALID_DESCRIPTOR;
 CHECK(flat_tcp_platform_init()==0);memset(&cfg,0,sizeof cfg);cfg.max_listeners=4;cfg.max_peers=4;cfg.max_accepted_sockets=1;cfg.max_accepts_per_poll=4;cfg.default_backlog=8;
 memset(&cb,0,sizeof cb);cb.on_accepted=on_accept;cb.on_listen_result=on_listen;cb.on_listener_stopped=on_stopped;m=flat_tunnel_tcp_listener_create(&cfg,&cb,&st);CHECK(m!=NULL);
 memset(&msg,0,sizeof msg);msg.type=FLAT_TUNNEL_TCP_LISTEN;msg.channel_id=7;msg.host=(const unsigned char*)"127.0.0.1";msg.host_length=9;msg.port=0;msg.backlog=8;
 CHECK(flat_tunnel_tcp_listener_message(m,99,&msg)==0);CHECK(st.listen_ok==1&&st.port!=0);CHECK(flat_tunnel_tcp_listener_count(m)==1);
 CHECK(flat_tcp_address_parse("127.0.0.1",st.port,&address)==0);
 CHECK(flat_tcp_socket_create_for_address(&address,&clients[0])==0);CHECK(flat_tcp_socket_connect(clients[0],&address)>=0);
 for(i=0;i<1000&&!st.accepted;i++) (void)flat_tunnel_tcp_listener_poll(m);
 CHECK(st.accepted==1);CHECK(st.peer==99&&st.listener_channel==7);CHECK((st.accepted_channels[0]&0x80000000u)!=0);CHECK(st.remotes[0].family==4&&st.remotes[0].port!=0);CHECK(flat_tunnel_tcp_listener_accepted_count(m)==1);
 /* The aggregate accepted-socket quota pauses further accept work. */
 CHECK(flat_tcp_socket_create_for_address(&address,&clients[1])==0);CHECK(flat_tcp_socket_connect(clients[1],&address)>=0);
 for(i=0;i<100;i++) (void)flat_tunnel_tcp_listener_poll(m);
 CHECK(st.accepted==1&&flat_tunnel_tcp_listener_accepted_count(m)==1);
 flat_tunnel_tcp_listener_accepted_closed(m,99,st.accepted_channels[0]);CHECK(flat_tunnel_tcp_listener_accepted_count(m)==0);
 for(i=0;i<1000&&st.accepted<2;i++) (void)flat_tunnel_tcp_listener_poll(m);
 CHECK(st.accepted==2&&st.accepted_channels[1]!=st.accepted_channels[0]);CHECK(flat_tunnel_tcp_listener_accepted_count(m)==1);
 memset(&msg,0,sizeof msg);msg.type=FLAT_TUNNEL_TCP_STOP_LISTENER;msg.channel_id=7;CHECK(flat_tunnel_tcp_listener_message(m,99,&msg)==0);CHECK(st.stopped==1&&flat_tunnel_tcp_listener_count(m)==0);
 /* Stopping the listener leaves accepted sockets alive and accounted. */
 CHECK(flat_tunnel_tcp_listener_accepted_count(m)==1);
 flat_tunnel_tcp_listener_peer_closed(m,99);CHECK(flat_tunnel_tcp_listener_accepted_count(m)==0);
 for(i=0;i<2;i++){CHECK(flat_tcp_socket_close(st.accepted_sockets[i])==0);CHECK(flat_tcp_socket_close(clients[i])==0);}
 flat_tunnel_tcp_listener_destroy(m);CHECK(flat_tcp_platform_cleanup()==0);
 puts("tunnel-tcp-listener-validated");return 0;
}
