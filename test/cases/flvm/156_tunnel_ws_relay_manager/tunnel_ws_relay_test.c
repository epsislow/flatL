#include "flat_tunnel_ws_relay.h"
#include "flat_tunnel_messages.h"
#include "flat_tunnel_protocol.h"
#include "flat_tunnel_tcp_bridge.h"
#include "flat_tunnel_destination_policy.h"
#include "flat_tcp_transport.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return 1; } } while (0)
#ifndef _WIN32
static int opened_count, closed_count, message_count, error_count, window_update_count;
static int udp_bound_event_count, udp_closed_event_count, bridge_event_context_error;
static FlatTunnelWsRelay *bridge_event_relay;
static uint64_t opened_ids[8];
static int verify_auth(const unsigned char *token,size_t n,void *ctx){(void)ctx;return n==6&&memcmp(token,"secret",6)==0;}
static void on_open(void *ctx,uint64_t id){(void)ctx;if(opened_count<8)opened_ids[opened_count]=id;opened_count++;}
static void on_close(void *ctx,uint64_t id){(void)ctx;(void)id;closed_count++;}
static void on_message(void *ctx,uint64_t id,const FlatTunnelMessage *m){(void)ctx;(void)id;if(m->type==FLAT_TUNNEL_TCP_OPEN)message_count++;else if(m->type==FLAT_TUNNEL_WINDOW_UPDATE)window_update_count++;}
static void on_error(void *ctx,uint64_t id,int code,const char *msg){(void)ctx;(void)id;(void)code;(void)msg;error_count++;}
static void on_bridge_channel_event(void *ctx,uint64_t id,uint32_t channel,const char *event,const char *error){(void)id;(void)channel;(void)error;if(ctx!=bridge_event_relay){bridge_event_context_error++;return;}if(event&&strcmp(event,"bound")==0&&channel==302)udp_bound_event_count++;if(event&&strcmp(event,"closed")==0&&channel==302)udp_closed_event_count++;}
static int authorize_tcp_open(void *ctx,uint64_t id,const unsigned char *host,uint16_t n,uint16_t port){(void)ctx;(void)id;(void)port;return n==15&&memcmp(host,"blocked.example",15)==0?-1:0;}
static int authorize_tcp_listen(void *ctx,uint64_t id,const unsigned char *host,uint16_t n,uint16_t port){(void)ctx;(void)id;return n==9&&memcmp(host,"127.0.0.1",9)==0&&port==0?0:-1;}
static int authorize_udp_bind(void *ctx,uint64_t id,const unsigned char *host,uint16_t n,uint16_t port){(void)ctx;(void)id;return n==9&&memcmp(host,"127.0.0.1",9)==0&&port==0?0:-1;}
static int send_all(int fd,const unsigned char *p,size_t n){while(n){ssize_t k=send(fd,p,n,MSG_NOSIGNAL);if(k<0&&errno==EINTR)continue;if(k<=0)return -1;p+=k;n-=(size_t)k;}return 0;}
static int recv_all(int fd,unsigned char *p,size_t n){while(n){ssize_t k=recv(fd,p,n,0);if(k<0&&errno==EINTR)continue;if(k<=0)return -1;p+=k;n-=(size_t)k;}return 0;}
static int connect_tcp(uint16_t port){int fd;struct sockaddr_in a;struct timeval tv={2,0};fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return -1;setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);memset(&a,0,sizeof a);a.sin_family=AF_INET;a.sin_port=htons(port);a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(connect(fd,(struct sockaddr*)&a,sizeof a)!=0){close(fd);return -1;}return fd;}
static int send_upgrade(int fd,uint16_t port){char req[512];int n=snprintf(req,sizeof req,"GET /tunnel HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n",(unsigned)port);return n>0&&(size_t)n<sizeof req?send_all(fd,(unsigned char*)req,(size_t)n):-1;}
static int connect_ws(uint16_t port){int fd=connect_tcp(port);if(fd<0)return -1;if(send_upgrade(fd,port)!=0){close(fd);return -1;}return fd;}
static int read_upgrade(int fd){char b[1024];size_t n=0;while(n+1<sizeof b){if(recv_all(fd,(unsigned char*)b+n,1)!=0)return -1;n++;if(n>=4&&!memcmp(b+n-4,"\r\n\r\n",4))break;}b[n]=0;return strstr(b,"101 Switching Protocols")?0:-1;}
static int send_ws_binary(int fd,const unsigned char *p,size_t n){unsigned char *b,mask[4]={0x21,0x43,0x65,0x87};size_t i;if(n>=126)return -1;b=(unsigned char*)malloc(n+6);if(!b)return -1;b[0]=0x82;b[1]=(unsigned char)(0x80|n);memcpy(b+2,mask,4);for(i=0;i<n;i++)b[6+i]=p[i]^mask[i&3];i=(size_t)(send_all(fd,b,n+6)==0);free(b);return i?0:-1;}
static int send_tunnel(int fd,const FlatTunnelMessage *m){unsigned char frame[2048];size_t n=0;if(flat_tunnel_message_encode(m,frame,sizeof frame,&n)!=0)return -1;return send_ws_binary(fd,frame,n);}
static int send_tunnel_large(int fd,const FlatTunnelMessage *m){unsigned char *payload,*frame,mask[4]={0x21,0x43,0x65,0x87};size_t n=0,i;int rc=-1;payload=(unsigned char*)malloc(65536);if(!payload)return -1;if(flat_tunnel_message_encode(m,payload,65536,&n)!=0||n>65535)goto done;frame=(unsigned char*)malloc(n+8);if(!frame)goto done;frame[0]=0x82;frame[1]=0xfe;frame[2]=(unsigned char)(n>>8);frame[3]=(unsigned char)n;memcpy(frame+4,mask,4);for(i=0;i<n;i++)frame[8+i]=payload[i]^mask[i&3];rc=send_all(fd,frame,n+8);free(frame);done:free(payload);return rc;}
static int send_tunnel_split(int fd,const FlatTunnelMessage *m,FlatTunnelWsRelay *relay){unsigned char payload[2048],frame[2054],mask[4]={0x21,0x43,0x65,0x87};size_t n=0,i;char error[128];if(flat_tunnel_message_encode(m,payload,sizeof payload,&n)!=0||n>=126)return -1;frame[0]=0x82;frame[1]=(unsigned char)(0x80|n);memcpy(frame+2,mask,4);for(i=0;i<n;i++)frame[6+i]=payload[i]^mask[i&3];if(send_all(fd,frame,1)!=0||flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)<0)return -1;if(send_all(fd,frame+1,2)!=0||flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)<0)return -1;if(send_all(fd,frame+3,3)!=0||flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)<0)return -1;if(send_all(fd,frame+6,n/2?n/2:1)!=0||flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)<0)return -1;if(send_all(fd,frame+6+(n/2?n/2:1),n-(n/2?n/2:1))!=0||flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)<0)return -1;return 0;}
static int recv_tunnel(int fd,FlatTunnelMessage *m,unsigned char *storage,size_t cap){unsigned char h[2],ext[2];size_t n;FlatTunnelFrame f;if(recv_all(fd,h,2)!=0||(h[0]&15)!=2||(h[1]&128))return -1;n=h[1]&127;if(n==126){if(recv_all(fd,ext,2)!=0)return -1;n=((size_t)ext[0]<<8)|ext[1];}else if(n==127)return -1;if(n>cap||recv_all(fd,storage,n)!=0)return -1;if(flat_tunnel_frame_decode(storage,n,&f)!=0||flat_tunnel_message_decode(&f,m)!=0)return -1;return 0;}
static int handshake(FlatTunnelWsRelay *relay,int fd){FlatTunnelMessage m,r;unsigned char storage[2048];char err[256];memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_HELLO;m.min_version=1;m.max_version=1;if(send_tunnel(fd,&m)!=0||flat_tunnel_ws_relay_poll(relay,0,err,sizeof err)<0||recv_tunnel(fd,&r,storage,sizeof storage)!=0||r.type!=FLAT_TUNNEL_HELLO_ACK)return -1;memset(&m,0,sizeof m);m.type=FLAT_TUNNEL_AUTH;m.data=(const unsigned char*)"secret";m.data_length=6;if(send_tunnel(fd,&m)!=0||flat_tunnel_ws_relay_poll(relay,0,err,sizeof err)<0||recv_tunnel(fd,&r,storage,sizeof storage)!=0||r.type!=FLAT_TUNNEL_AUTH_OK)return -1;return 0;}
static int close_ws(int fd){unsigned char f[8]={0x88,0x82,1,2,3,4,0};f[6]=0x03^0x01;f[7]=0xe8^0x02;return send_all(fd,f,sizeof f);}
static void pause_ms(unsigned ms){struct timespec ts;ts.tv_sec=ms/1000;ts.tv_nsec=(long)(ms%1000)*1000000L;nanosleep(&ts,NULL);}
static int wait_relay_stats(FlatTunnelWsRelay *relay,unsigned active,unsigned pending,FlatTunnelWsRelayStats *stats,char *error,size_t error_cap){size_t i;for(i=0;i<2000;i++){if(flat_tunnel_ws_relay_poll(relay,1,error,error_cap)<0)return -1;flat_tunnel_ws_relay_get_stats(relay,stats);if(stats->active_peers==active&&stats->pending_upgrades==pending)return 0;pause_ms(1);}return -1;}
#endif
int main(void){
#ifdef _WIN32
    puts("tunnel-ws-relay-manager-skipped-platform");return 0;
#else
    FlatTunnelWsRelayConfig cfg;FlatTunnelWsRelay *relay=NULL;FlatTunnelWsRelayStats stats;uint16_t port=0;char error[256]={0};int a=-1,b=-1,c=-1,slow=-1;FlatTunnelMessage op;size_t i;
    int target_listener=-1,target_peer=-1,accepted_client=-1,udp_fd=-1;uint16_t remote_listener_port=0;struct sockaddr_in target_addr,udp_local;socklen_t target_addr_len=sizeof target_addr,udp_len=sizeof udp_local;uint16_t target_port=0;
    FlatTunnelDestinationPolicyConfig policy_cfg;FlatTunnelPortRange allowed_ports[2];FlatTunnelDestinationPolicy *policy=NULL;
    FlatTunnelTcpBridgeConfig bridge_cfg;FlatTunnelTcpBridgeCallbacks bridge_callbacks;FlatTunnelTcpBridge *bridge=NULL;
    target_listener=socket(AF_INET,SOCK_STREAM,0);CHECK(target_listener>=0);memset(&target_addr,0,sizeof target_addr);target_addr.sin_family=AF_INET;target_addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);target_addr.sin_port=0;CHECK(bind(target_listener,(struct sockaddr*)&target_addr,sizeof target_addr)==0);CHECK(listen(target_listener,4)==0);CHECK(getsockname(target_listener,(struct sockaddr*)&target_addr,&target_addr_len)==0);target_port=ntohs(target_addr.sin_port);
    udp_fd=socket(AF_INET,SOCK_DGRAM,0);CHECK(udp_fd>=0);memset(&udp_local,0,sizeof udp_local);udp_local.sin_family=AF_INET;udp_local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);udp_local.sin_port=0;CHECK(bind(udp_fd,(struct sockaddr*)&udp_local,sizeof udp_local)==0);CHECK(getsockname(udp_fd,(struct sockaddr*)&udp_local,&udp_len)==0);
    memset(&policy_cfg,0,sizeof policy_cfg);allowed_ports[0].first=target_port;allowed_ports[0].last=target_port;allowed_ports[1].first=ntohs(udp_local.sin_port);allowed_ports[1].last=ntohs(udp_local.sin_port);policy_cfg.allowed_hosts=(const char *const[]) {"localhost"};policy_cfg.allowed_host_count=1;policy_cfg.allowed_ports=allowed_ports;policy_cfg.allowed_port_count=2;policy_cfg.allow_loopback_addresses=1;policy_cfg.allow_ip_literals=1;policy=flat_tunnel_destination_policy_create(&policy_cfg,NULL,0);CHECK(policy!=NULL);CHECK(flat_tunnel_destination_policy_check_host(policy,(const unsigned char*)"localhost",9,target_port));
    memset(&cfg,0,sizeof cfg);cfg.backlog=8;cfg.max_peers=2;cfg.max_pending_upgrades=2;cfg.max_frame_bytes=65536;cfg.max_peer_queue_bytes=4096;cfg.max_peer_queue_frames=4;cfg.max_total_queue_bytes=4096;cfg.callbacks.verify_auth=verify_auth;cfg.callbacks.on_peer_open=on_open;cfg.callbacks.on_peer_close=on_close;cfg.callbacks.on_peer_message=on_message;cfg.callbacks.on_peer_error=on_error;cfg.callbacks.authorize_tcp_open=authorize_tcp_open;cfg.callbacks.authorize_tcp_listen=authorize_tcp_listen;cfg.callbacks.authorize_udp_bind=authorize_udp_bind;
    CHECK(flat_tunnel_ws_relay_start("127.0.0.1",0,&cfg,&relay,&port,error,sizeof error)==0&&relay&&port!=0);
    slow=connect_tcp(port);CHECK(slow>=0);
    /* A completed client connect can become visible to the listener just
     * after the first nonblocking poll; wait for the accept queue to settle. */
    for(i=0;i<1000;i++){CHECK(flat_tunnel_ws_relay_poll(relay,1,error,sizeof error)>=0);flat_tunnel_ws_relay_get_stats(relay,&stats);if(stats.pending_upgrades==1)break;pause_ms(1);}
    CHECK(stats.pending_upgrades==1);
    a=connect_ws(port);CHECK(a>=0);CHECK(wait_relay_stats(relay,1,1,&stats,error,sizeof error)==0);CHECK(read_upgrade(a)==0);CHECK(handshake(relay,a)==0);
    b=connect_ws(port);CHECK(b>=0);CHECK(wait_relay_stats(relay,2,1,&stats,error,sizeof error)==0);CHECK(read_upgrade(b)==0);CHECK(handshake(relay,b)==0);
    flat_tunnel_ws_relay_get_stats(relay,&stats);CHECK(stats.active_peers==2&&stats.pending_upgrades==1&&opened_count==2&&opened_ids[0]!=opened_ids[1]);
    memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_TCP_OPEN;op.channel_id=10;op.host=(const unsigned char*)"blocked.example";op.host_length=15;op.port=443;
    CHECK(send_tunnel(b,&op)==0);CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);
    { FlatTunnelMessage denied; unsigned char denied_storage[512];
      CHECK(recv_tunnel(b,&denied,denied_storage,sizeof denied_storage)==0);
      CHECK(denied.type==FLAT_TUNNEL_TCP_OPENED&&denied.channel_id==10&&denied.status==1&&denied.error_length>0); }
    memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_TCP_OPEN;op.channel_id=9;op.host=(const unsigned char*)"localhost";op.host_length=9;op.port=8080;
    CHECK(send_tunnel_split(a,&op,relay)==0);for(i=0;i<100&&message_count==0;i++){usleep(1000);CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);}CHECK(message_count==1);
    /* Attach the bridge and prove authenticated WebSocket TCP_OPEN reaches a
     * real destination socket, with data flowing in both directions. */
    memset(&bridge_cfg,0,sizeof bridge_cfg);bridge_cfg.open.resolver_workers=1;bridge_cfg.open.max_pending=4;bridge_cfg.open.max_channels=4;bridge_cfg.open.timeout_ms=10000;bridge_cfg.forward.max_channels=8;bridge_cfg.forward.per_channel_buffer_bytes=4096;bridge_cfg.forward.total_buffer_bytes=32768;bridge_cfg.forward.io_budget_bytes=4096;bridge_cfg.listener.max_listeners=4;bridge_cfg.listener.max_peers=2;bridge_cfg.listener.max_accepted_sockets=4;bridge_cfg.listener.max_accepts_per_poll=4;bridge_cfg.listener.default_backlog=8;bridge_cfg.udp.max_sockets=8;bridge_cfg.udp.max_sockets_per_peer=4;bridge_cfg.udp.max_datagrams_per_poll=8;bridge_cfg.udp.max_datagram_bytes=2048;
    memset(&bridge_callbacks,0,sizeof bridge_callbacks);bridge_callbacks.send_message=flat_tunnel_ws_relay_tcp_bridge_send;
    bridge_event_relay=relay;bridge_callbacks.on_channel_event=on_bridge_channel_event;
    bridge=flat_tunnel_tcp_bridge_create(policy,&bridge_cfg,&bridge_callbacks,relay);CHECK(bridge!=NULL);CHECK(flat_tunnel_ws_relay_attach_tcp_bridge(relay,bridge)==0);
    { struct timeval short_timeout={0,20000};CHECK(setsockopt(a,SOL_SOCKET,SO_RCVTIMEO,&short_timeout,sizeof short_timeout)==0); }
    memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_TCP_OPEN;op.channel_id=77;op.host=(const unsigned char*)"localhost";op.host_length=9;op.port=target_port;CHECK(send_tunnel(a,&op)==0);
    { FlatTunnelMessage opened;unsigned char opened_storage[512];int got=0;
      for(i=0;i<2000&&!got;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);if(recv_tunnel(a,&opened,opened_storage,sizeof opened_storage)==0)got=1;else usleep(1000);}
      CHECK(got&&opened.type==FLAT_TUNNEL_TCP_OPENED&&opened.channel_id==77&&opened.status==0&&opened.port==target_port); }
    target_peer=accept(target_listener,NULL,NULL);CHECK(target_peer>=0);
    /* WINDOW_UPDATE must be consumed by the attached TCP bridge rather than
     * leaking to the generic authenticated-peer callback. */
    memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_WINDOW_UPDATE;op.channel_id=77;op.credit=1;
    CHECK(send_tunnel(a,&op)==0);CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);CHECK(window_update_count==0);
    memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_TCP_DATA;op.channel_id=77;op.data=(const unsigned char*)"ping";op.data_length=4;CHECK(send_tunnel(a,&op)==0);
    for(i=0;i<1000;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);{char q[8];ssize_t qn=recv(target_peer,q,sizeof q,MSG_DONTWAIT);if(qn==4){CHECK(memcmp(q,"ping",4)==0);break;}}usleep(1000);}CHECK(i<1000);
    CHECK(send_all(target_peer,(const unsigned char*)"pong",4)==0);
    { FlatTunnelMessage data;unsigned char data_storage[512];int got=0;for(i=0;i<1000&&!got;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);if(recv_tunnel(a,&data,data_storage,sizeof data_storage)==0)got=1;else usleep(1000);}CHECK(got&&data.type==FLAT_TUNNEL_TCP_DATA&&data.channel_id==77&&data.data_length==4&&memcmp(data.data,"pong",4)==0); }
    /* Inbound backpressure regression: with a one-frame bridge buffer, later
     * WebSocket TCP_DATA frames must remain pending and resume byte-exactly. */
    {
        unsigned char chunks[3][4096], received[sizeof chunks];
        size_t received_n=0;
        for (i=0;i<sizeof chunks[0];i++) { chunks[0][i]=0x31; chunks[1][i]=0x32; chunks[2][i]=0x33; }
        CHECK(setsockopt(target_peer,SOL_SOCKET,SO_RCVBUF,&(int){1024},sizeof(int))==0);
        memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_TCP_DATA;op.channel_id=77;
        for (i=0;i<3;i++) { op.data=chunks[i];op.data_length=sizeof chunks[i];CHECK(send_tunnel_large(a,&op)==0); }
        for (i=0;i<4000 && received_n<sizeof received;i++) {
            ssize_t n;
            CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);
            do { n=recv(target_peer,received+received_n,sizeof received-received_n,MSG_DONTWAIT); if(n>0) received_n+=(size_t)n; } while(n>0 && received_n<sizeof received);
            if (n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR) CHECK(0);
            if (received_n<sizeof received) usleep(500);
        }
        CHECK(received_n==sizeof received);
        CHECK(memcmp(received,chunks[0],sizeof chunks[0])==0);
        CHECK(memcmp(received+sizeof chunks[0],chunks[1],sizeof chunks[1])==0);
        CHECK(memcmp(received+2*sizeof chunks[0],chunks[2],sizeof chunks[2])==0);
        flat_tunnel_ws_relay_get_stats(relay,&stats);CHECK(stats.tcp_channels==1&&stats.active_peers==2);
    }
    memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_TCP_CLOSE;op.channel_id=77;CHECK(send_tunnel(a,&op)==0);CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);flat_tunnel_ws_relay_get_stats(relay,&stats);CHECK(stats.tcp_channels==0&&stats.tcp_buffered_bytes==0);
    { struct timeval normal_timeout={2,0};CHECK(setsockopt(a,SOL_SOCKET,SO_RCVTIMEO,&normal_timeout,sizeof normal_timeout)==0); }
    /* Outbound sends enqueue without blocking. Aggregate and per-peer limits
     * return backpressure while preserving the authenticated peer for retry. */
    {
        unsigned char payload[3500];
        FlatTunnelMessage outbound, received;
        unsigned char storage[4096];
        FlatTunnelWsRelayStats qstats;
        memset(payload,0x5a,sizeof payload);
        memset(&outbound,0,sizeof outbound);
        outbound.type=FLAT_TUNNEL_TCP_DATA;outbound.channel_id=9;
        outbound.data=payload;outbound.data_length=(uint32_t)sizeof payload;
        CHECK(flat_tunnel_ws_relay_send(relay,opened_ids[0],&outbound)==0);
        CHECK(flat_tunnel_ws_relay_send(relay,opened_ids[1],&outbound)==-2);
        flat_tunnel_ws_relay_get_stats(relay,&qstats);
        CHECK(qstats.queued_frames==1&&qstats.queued_bytes>3400&&qstats.backpressure_events==1);
        /* Bulk data is capped below the full queue by the reserve. A control
         * frame must still fit after the data frame has consumed its budget. */
        memset(&outbound,0,sizeof outbound);outbound.type=FLAT_TUNNEL_TCP_CLOSE;outbound.channel_id=9;
        CHECK(flat_tunnel_ws_relay_send(relay,opened_ids[0],&outbound)==0);
        flat_tunnel_ws_relay_get_stats(relay,&qstats);
        CHECK(qstats.queued_control_frames==1&&qstats.queued_control_bytes>0&&qstats.queued_frames==2);
        CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);
        CHECK(recv_tunnel(a,&received,storage,sizeof storage)==0);
        CHECK(received.type==FLAT_TUNNEL_TCP_DATA&&received.data_length==sizeof payload);
        CHECK(recv_tunnel(a,&received,storage,sizeof storage)==0&&received.type==FLAT_TUNNEL_TCP_CLOSE);
        memset(&outbound,0,sizeof outbound);outbound.type=FLAT_TUNNEL_TCP_DATA;outbound.channel_id=9;
        outbound.data=payload;outbound.data_length=(uint32_t)sizeof payload;
        CHECK(flat_tunnel_ws_relay_send(relay,opened_ids[0],&outbound)==0);
        CHECK(flat_tunnel_ws_relay_send(relay,opened_ids[0],&outbound)==-2);
        flat_tunnel_ws_relay_get_stats(relay,&qstats);
        CHECK(qstats.queued_frames==1&&qstats.backpressure_events==2);
        CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);
        CHECK(recv_tunnel(a,&received,storage,sizeof storage)==0);
        flat_tunnel_ws_relay_get_stats(relay,&qstats);
        CHECK(qstats.queued_bytes==0&&qstats.queued_frames==0);
        /* UDP_DATAGRAM is also bulk traffic and must not consume the control reserve. */
        memset(&outbound,0,sizeof outbound);outbound.type=FLAT_TUNNEL_UDP_DATAGRAM;
        outbound.channel_id=10;outbound.host=(const unsigned char*)"127.0.0.1";
        outbound.host_length=9;outbound.port=1234;outbound.data=payload;
        outbound.data_length=(uint32_t)sizeof payload;
        CHECK(flat_tunnel_ws_relay_send(relay,opened_ids[0],&outbound)==0);
        CHECK(flat_tunnel_ws_relay_send(relay,opened_ids[0],&outbound)==-2);
        memset(&outbound,0,sizeof outbound);outbound.type=FLAT_TUNNEL_TCP_CLOSE;outbound.channel_id=10;
        CHECK(flat_tunnel_ws_relay_send(relay,opened_ids[0],&outbound)==0);
        flat_tunnel_ws_relay_get_stats(relay,&qstats);
        CHECK(qstats.queued_control_frames==1&&qstats.queued_frames==2);
        CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);
        CHECK(recv_tunnel(a,&received,storage,sizeof storage)==0&&received.type==FLAT_TUNNEL_UDP_DATAGRAM&&received.data_length==sizeof payload);
        CHECK(recv_tunnel(a,&received,storage,sizeof storage)==0&&received.type==FLAT_TUNNEL_TCP_CLOSE);
    }
    /* UDP bind is deny-by-default and forwards datagrams in both directions
     * through the authenticated WebSocket relay without changing datagram boundaries. */
    {
        struct sockaddr_in udp_remote;
        struct timeval udp_timeout = {2, 0};
        FlatTunnelMessage response;
        unsigned char udp_storage[2048], udp_payload[64];
        int got = 0;
        CHECK(udp_fd >= 0);
        CHECK(setsockopt(udp_fd, SOL_SOCKET, SO_RCVTIMEO, &udp_timeout, sizeof udp_timeout) == 0);
        memset(&op, 0, sizeof op); op.type = FLAT_TUNNEL_UDP_BIND; op.channel_id = 301;
        op.host = (const unsigned char *)"0.0.0.0"; op.host_length = 7; op.port = 0;
        CHECK(send_tunnel(a, &op) == 0);
        for (i=0;i<1000&&!got;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);if(recv_tunnel(a,&response,udp_storage,sizeof udp_storage)==0)got=1;else usleep(1000);}
        CHECK(got&&response.type==FLAT_TUNNEL_UDP_BOUND&&response.channel_id==301&&response.status==1);
        got=0; memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_UDP_BIND;op.channel_id=302;
        op.host=(const unsigned char*)"127.0.0.1";op.host_length=9;op.port=0;
        CHECK(send_tunnel(a,&op)==0);
        for(i=0;i<1000&&!got;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);if(recv_tunnel(a,&response,udp_storage,sizeof udp_storage)==0)got=1;else usleep(1000);}
        CHECK(got&&response.type==FLAT_TUNNEL_UDP_BOUND&&response.channel_id==302&&response.status==0&&response.port!=0);
        CHECK(udp_bound_event_count==1&&bridge_event_context_error==0);
        memset(&udp_remote,0,sizeof udp_remote);udp_remote.sin_family=AF_INET;udp_remote.sin_addr.s_addr=htonl(INADDR_LOOPBACK);udp_remote.sin_port=htons(response.port);
        CHECK(sendto(udp_fd,"udp-in",6,0,(struct sockaddr*)&udp_remote,sizeof udp_remote)==6);
        got=0;
        for(i=0;i<1000&&!got;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);if(recv_tunnel(a,&response,udp_storage,sizeof udp_storage)==0)got=1;else usleep(1000);}
        CHECK(got&&response.type==FLAT_TUNNEL_UDP_DATAGRAM&&response.channel_id==302&&response.data_length==6&&memcmp(response.data,"udp-in",6)==0);
        memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_UDP_DATAGRAM;op.channel_id=302;
        op.host=(const unsigned char*)"127.0.0.1";op.host_length=9;op.port=ntohs(udp_local.sin_port);
        op.data=(const unsigned char*)"udp-out";op.data_length=7;
        CHECK(send_tunnel(a,&op)==0);CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);flat_tunnel_ws_relay_get_stats(relay,&stats);CHECK(stats.udp_sockets==1&&error_count==0);
        { ssize_t got_n=recvfrom(udp_fd,udp_payload,sizeof udp_payload,0,NULL,NULL);CHECK(got_n==7&&memcmp(udp_payload,"udp-out",7)==0); }
        memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_UDP_CLOSE;op.channel_id=302;
        CHECK(send_tunnel(a,&op)==0);
        for(i=0;i<1000;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);flat_tunnel_ws_relay_get_stats(relay,&stats);if(stats.udp_sockets==0)break;usleep(1000);}
        CHECK(stats.udp_sockets==0&&stats.udp_pending_bytes==0);
        CHECK(udp_closed_event_count==1&&bridge_event_context_error==0);
        close(udp_fd);
    }

    /* Bind authorization rejects wildcard exposure even for authenticated peers. */
    memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_TCP_LISTEN;op.channel_id=89;
    op.host=(const unsigned char*)"0.0.0.0";op.host_length=7;op.port=0;op.backlog=8;
    CHECK(send_tunnel(a,&op)==0);
    { FlatTunnelMessage denied; unsigned char storage[512]; int got=0;
      for(i=0;i<1000&&!got;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);if(recv_tunnel(a,&denied,storage,sizeof storage)==0)got=1;else usleep(1000);}
      CHECK(got&&denied.type==FLAT_TUNNEL_TCP_LISTENED&&denied.channel_id==89&&denied.status==1); }
    /* TCP_LISTEN is explicitly authorized, creates a real native listener,
     * and announces a relay-assigned high-bit accepted channel. */
    memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_TCP_LISTEN;op.channel_id=88;
    op.host=(const unsigned char*)"127.0.0.1";op.host_length=9;op.port=0;op.backlog=8;
    CHECK(send_tunnel(a,&op)==0);
    { FlatTunnelMessage listened; unsigned char storage[512]; int got=0;
      for(i=0;i<1000&&!got;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);if(recv_tunnel(a,&listened,storage,sizeof storage)==0)got=1;else usleep(1000);}
      CHECK(got&&listened.type==FLAT_TUNNEL_TCP_LISTENED&&listened.channel_id==88&&listened.status==0&&listened.port!=0);remote_listener_port=listened.port; }
    accepted_client=connect_tcp(remote_listener_port);CHECK(accepted_client>=0);
    { FlatTunnelMessage accepted; unsigned char storage[512]; int got=0;
      for(i=0;i<1000&&!got;i++){CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);if(recv_tunnel(a,&accepted,storage,sizeof storage)==0)got=1;else usleep(1000);}
      CHECK(got&&accepted.type==FLAT_TUNNEL_TCP_ACCEPTED&&accepted.channel_id==88&&
            (accepted.related_channel_id&0x80000000u)!=0&&accepted.port!=0);
    }

    memset(&op,0,sizeof op);op.type=FLAT_TUNNEL_TCP_STOP_LISTENER;op.channel_id=88;
    CHECK(send_tunnel(a,&op)==0);CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);
    flat_tunnel_ws_relay_get_stats(relay,&stats);CHECK(stats.tcp_channels==1);
    c=connect_ws(port);CHECK(c>=0);CHECK(flat_tunnel_ws_relay_poll(relay,0,error,sizeof error)>=0);flat_tunnel_ws_relay_get_stats(relay,&stats);CHECK(stats.active_peers==2&&stats.rejected_connections>=1);
    CHECK(close_ws(a)==0);for(i=0;i<100&&closed_count==0;i++){usleep(1000);(void)flat_tunnel_ws_relay_poll(relay,0,error,sizeof error);}if(closed_count!=1){flat_tunnel_ws_relay_get_stats(relay,&stats);fprintf(stderr,"close debug closed=%d active=%zu err=%d last=%s\n",closed_count,stats.active_peers,error_count,error);return 1;}
    { unsigned char close_echo[4]; CHECK(recv_all(a,close_echo,sizeof close_echo)==0); CHECK(close_echo[0]==0x88&&close_echo[1]==2&&close_echo[2]==0x03&&close_echo[3]==0xe8); }
    flat_tunnel_ws_relay_get_stats(relay,&stats);CHECK(stats.active_peers==1&&stats.queued_bytes==0&&stats.queued_frames==0);
    flat_tunnel_ws_relay_stop(relay);flat_tunnel_ws_relay_get_stats(relay,&stats);CHECK(stats.active_peers==0&&stats.pending_upgrades==0&&closed_count==2);
    flat_tunnel_ws_relay_destroy(relay);relay=NULL;flat_tunnel_tcp_bridge_destroy(bridge);bridge=NULL;flat_tunnel_destination_policy_destroy(policy);policy=NULL;close(target_peer);close(target_listener);if(accepted_client>=0)close(accepted_client);close(a);close(b);close(c);close(slow);
    puts("tunnel-ws-relay-manager-validated");return 0;
#endif
}
