#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_virtual_tcp.h"
#include "flat_tunnel_runtime_tcp_client.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); goto done; } } while (0)
typedef struct State { unsigned opens, data, shutdowns, closes, windows; int window_backpressure; uint32_t last_channel; unsigned char last_data[32]; size_t last_length; } State;
static int route(void *ctx,const char *host,uint16_t port){(void)ctx;return strcmp(host,"remote.example")==0&&port==443?1:0;}
static int send_message(void *ctx,const FlatTunnelMessage *m){State*s=ctx;if(m->type==FLAT_TUNNEL_TCP_OPEN){s->opens++;s->last_channel=m->channel_id;}else if(m->type==FLAT_TUNNEL_TCP_DATA){s->data++;s->last_length=m->data_length;memcpy(s->last_data,m->data,m->data_length);}else if(m->type==FLAT_TUNNEL_TCP_SHUTDOWN_WRITE)s->shutdowns++;else if(m->type==FLAT_TUNNEL_TCP_CLOSE)s->closes++;else if(m->type==FLAT_TUNNEL_WINDOW_UPDATE){if(s->window_backpressure)return -2;s->windows+=m->credit;}return 0;}
int main(void){FlatRuntime*r=NULL;FlatVirtualNet*n=NULL;FlatRuntimeVirtualTcp*tcp;FlatTunnelRuntimeTcpClient*c=NULL;FlatTunnelRuntimeTcpClientConfig cfg;FlatTunnelRuntimeTcpClientCallbacks cb;State st;uint64_t id=0,source=0,id2=0,source2=0;FlatEventSubscriptionId open_sub=0,recv_sub=0,close_sub=0,error_sub=0,close_sub2=0;FlatCollectionPool*coll=NULL;FlatStringPool*pool=NULL;FlatValue ev;FlatTunnelMessage m;int rc=1;static const unsigned char in[]="remote-data",out[]="client-data";memset(&st,0,sizeof st);memset(&cfg,0,sizeof cfg);memset(&cb,0,sizeof cb);memset(&ev,0,sizeof ev);cb.route=route;cb.send_message=send_message;cfg.initial_receive_window_bytes=4096;cfg.initial_session_window_bytes=8192;cfg.max_pending_receive_bytes=8192;cfg.max_pending_receive_frames=8;cfg.max_channels=8;r=flat_runtime_create(NULL);n=flat_virtual_net_create(NULL);coll=flat_coll_create();pool=flat_pool_create();CHECK(r&&n&&coll&&pool);CHECK(flat_runtime_virtual_tcp_attach(r,n)==0);tcp=flat_runtime_virtual_tcp_get(r);c=flat_tunnel_runtime_tcp_client_create(tcp,&cfg,&cb,&st);CHECK(c);CHECK(flat_tunnel_runtime_tcp_client_start(c)==0&&st.windows==8192);CHECK(flat_runtime_virtual_tcp_connect(tcp,"remote.example",443,5000,&id,&source)==0);CHECK(id&&st.opens==1&&st.last_channel==(uint32_t)id);CHECK(flat_runtime_virtual_tcp_send(tcp,id,out,sizeof out-1)==1);CHECK(flat_runtime_event_subscribe(r,source,"socket","open",&open_sub)==0);CHECK(flat_runtime_event_subscribe(r,source,"socket","receive",&recv_sub)==0);CHECK(flat_runtime_event_subscribe(r,source,"socket","close",&close_sub)==0);
 memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_TCP_OPENED;m.channel_id=(uint32_t)id;CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==0);CHECK(st.windows==12288);CHECK(flat_runtime_event_next(r,open_sub,coll,pool,NULL,&ev)==1);flat_value_release(coll,pool,&ev);memset(&ev,0,sizeof ev);
 m.type=FLAT_TUNNEL_WINDOW_UPDATE;m.channel_id=0;m.credit=4096;CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==0);m.channel_id=(uint32_t)id;CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==0);CHECK(flat_runtime_virtual_tcp_send(tcp,id,out,sizeof out-1)==0);CHECK(strstr(flat_tunnel_runtime_tcp_client_send_debug(c),"tcpSend: queued")!=NULL);CHECK(st.data==1&&st.last_length==sizeof out-1&&memcmp(st.last_data,out,sizeof out-1)==0);
 { unsigned char oversized[4097]; memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_TCP_DATA;m.channel_id=(uint32_t)id;m.data=oversized;m.data_length=sizeof oversized;CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==-1); }
 memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_TCP_DATA;m.channel_id=(uint32_t)id;m.data=in;m.data_length=sizeof in-1;CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==0);m.data=(const unsigned char*)"second";m.data_length=6;CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==0);CHECK(flat_tunnel_runtime_tcp_client_pending_bytes(c)==6);st.window_backpressure=1;CHECK(flat_runtime_event_next(r,recv_sub,coll,pool,NULL,&ev)==1);flat_value_release(coll,pool,&ev);memset(&ev,0,sizeof ev);CHECK(flat_tunnel_runtime_tcp_client_pending_bytes(c)==0);CHECK(st.windows==12288);st.window_backpressure=0;memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_WINDOW_UPDATE;m.channel_id=0;m.credit=1;CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==0);CHECK(flat_runtime_event_next(r,recv_sub,coll,pool,NULL,&ev)==1);flat_value_release(coll,pool,&ev);memset(&ev,0,sizeof ev);flat_runtime_virtual_tcp_event_consumed(tcp,source);CHECK(st.windows==12288+2*((sizeof in-1)+6));
 memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_TCP_SHUTDOWN_WRITE;m.channel_id=(uint32_t)id;CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==0);CHECK(flat_runtime_event_next(r,recv_sub,coll,pool,NULL,&ev)==1);flat_value_release(coll,pool,&ev);memset(&ev,0,sizeof ev);flat_runtime_virtual_tcp_event_consumed(tcp,source);
 m.type=FLAT_TUNNEL_TCP_CLOSE;CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==0);CHECK(flat_runtime_event_next(r,close_sub,coll,pool,NULL,&ev)==1);flat_value_release(coll,pool,&ev);memset(&ev,0,sizeof ev);CHECK(flat_tunnel_runtime_tcp_client_channels(c)==0);
 /* A persistent WebSocket loss fails active per-run peers and publishes both
  * the socket error and terminal close events without leaking channel state. */
 CHECK(flat_runtime_virtual_tcp_connect(tcp,"remote.example",443,5000,&id2,&source2)==0);
 CHECK(id2 && flat_tunnel_runtime_tcp_client_channels(c)==1);
 CHECK(flat_runtime_event_subscribe(r,source2,"socket","error",&error_sub)==0);
 CHECK(flat_runtime_event_subscribe(r,source2,"socket","close",&close_sub2)==0);
 memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_TCP_OPENED;m.channel_id=(uint32_t)id2;
 CHECK(flat_tunnel_runtime_tcp_client_message(c,&m)==0);
 flat_tunnel_runtime_tcp_client_transport_failed(c,"test transport loss");
 CHECK(flat_tunnel_runtime_tcp_client_channels(c)==0);
 CHECK(flat_runtime_event_next(r,error_sub,coll,pool,NULL,&ev)==1);flat_value_release(coll,pool,&ev);memset(&ev,0,sizeof ev);
 CHECK(flat_runtime_event_next(r,close_sub2,coll,pool,NULL,&ev)==1);flat_value_release(coll,pool,&ev);memset(&ev,0,sizeof ev);
 /* A new authenticated WebSocket session may reuse the idle per-run bridge,
  * but it must re-advertise session credit before accepting channels. */
 CHECK(flat_tunnel_runtime_tcp_client_restart(c)==0);
 CHECK(st.windows >= 8192u * 2u);
 CHECK(flat_runtime_virtual_tcp_connect(tcp,"remote.example",443,5000,&id2,&source2)==0);
 CHECK(flat_tunnel_runtime_tcp_client_channels(c)==1);
 rc=0;
done:if(ev.tag&&coll&&pool)flat_value_release(coll,pool,&ev);if(c)flat_tunnel_runtime_tcp_client_destroy(c);if(r&&open_sub)(void)flat_runtime_event_unsubscribe(r,open_sub);if(r&&recv_sub)(void)flat_runtime_event_unsubscribe(r,recv_sub);if(r&&close_sub)(void)flat_runtime_event_unsubscribe(r,close_sub);if(r&&error_sub)(void)flat_runtime_event_unsubscribe(r,error_sub);if(r&&close_sub2)(void)flat_runtime_event_unsubscribe(r,close_sub2);if(r&&id)(void)flat_runtime_virtual_tcp_close(flat_runtime_virtual_tcp_get(r),id);if(r&&id2)(void)flat_runtime_virtual_tcp_close(flat_runtime_virtual_tcp_get(r),id2);if(r&&flat_runtime_destroy(r)!=0)rc=1;if(n)(void)flat_virtual_net_destroy(n);if(coll)flat_coll_destroy(coll);if(pool)flat_pool_destroy(pool);if(!rc)puts("tunnel-runtime-tcp-client-ok");return rc;}
