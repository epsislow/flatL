#include "flat_tunnel_runtime_udp_client.h"
#include <stdlib.h>
#include <string.h>

#define UDP_CLIENT_MAX_DATAGRAM FLAT_TUNNEL_UDP_DATAGRAM_MAX
#define UDP_CLIENT_FIRST_CHANNEL UINT32_C(0x20000000)

typedef struct UdpPacket {
    unsigned char *data;
    size_t length;
    char host[FLAT_TUNNEL_HOST_MAX + 1u];
    uint16_t port;
    struct UdpPacket *next;
} UdpPacket;
typedef struct UdpClientChannel {
    uint64_t socket_id;
    uint32_t channel_id;
    int bind_pending;
    int bound;
    int closed;
    UdpPacket *out_head, *out_tail;
    size_t out_count, out_bytes;
    struct UdpClientChannel *next;
} UdpClientChannel;
typedef struct UdpIncoming {
    uint64_t socket_id;
    UdpPacket packet;
    struct UdpIncoming *next;
} UdpIncoming;
struct FlatTunnelRuntimeUdpClient {
    FlatRuntimeVirtualUdp *udp;
    FlatTunnelRuntimeUdpClientConfig config;
    FlatTunnelRuntimeUdpClientCallbacks callbacks;
    void *context;
    UdpClientChannel *channels;
    UdpIncoming *in_head, *in_tail;
    size_t channel_count, pending_count, pending_bytes;
    uint32_t next_channel;
    int transport_failed;
};

static UdpClientChannel *find_socket(FlatTunnelRuntimeUdpClient *c, uint64_t id) {
    UdpClientChannel *ch;
    for (ch = c ? c->channels : NULL; ch; ch = ch->next)
        if (ch->socket_id == id) return ch;
    return NULL;
}
static UdpClientChannel *find_channel(FlatTunnelRuntimeUdpClient *c, uint32_t id) {
    UdpClientChannel *ch;
    for (ch = c ? c->channels : NULL; ch; ch = ch->next)
        if (ch->channel_id == id) return ch;
    return NULL;
}
static void packet_free(UdpPacket *p) { if (p) { free(p->data); free(p); } }
static void packet_list_free(UdpPacket *p) { while (p) { UdpPacket *n=p->next; packet_free(p); p=n; } }
static void incoming_remove_socket(FlatTunnelRuntimeUdpClient *c, uint64_t socket_id) {
    UdpIncoming **link = &c->in_head;
    c->in_tail = NULL;
    while (*link) {
        UdpIncoming *incoming = *link;
        if (incoming->socket_id == socket_id) {
            *link = incoming->next;
            if (c->pending_count) --c->pending_count;
            if (c->pending_bytes >= incoming->packet.length)
                c->pending_bytes -= incoming->packet.length;
            else c->pending_bytes = 0;
            free(incoming->packet.data);
            free(incoming);
            continue;
        }
        c->in_tail = incoming;
        link = &incoming->next;
    }
    if (c->in_tail) c->in_tail->next = NULL;
}
static void channel_remove(FlatTunnelRuntimeUdpClient *c, UdpClientChannel *ch) {
    UdpClientChannel **link;
    for (link=&c->channels; *link; link=&(*link)->next) if (*link==ch) {
        *link=ch->next; c->pending_count-=ch->out_count; c->pending_bytes-=ch->out_bytes;
        incoming_remove_socket(c, ch->socket_id);
        packet_list_free(ch->out_head); free(ch); --c->channel_count; return;
    }
}
static int queue_packet(FlatTunnelRuntimeUdpClient *c, UdpClientChannel *ch,
        const char *host, uint16_t port, const void *data, size_t length) {
    UdpPacket *p;
    if (c->pending_count >= c->config.max_pending_datagrams ||
        length > c->config.max_pending_bytes - (c->pending_bytes > c->config.max_pending_bytes ? c->config.max_pending_bytes : c->pending_bytes)) return 1;
    p=(UdpPacket *)calloc(1,sizeof *p); if(!p) return -1;
    p->data=(unsigned char *)malloc(length ? length : 1u); if(!p->data){free(p);return -1;}
    if (length) memcpy(p->data, data, length);
    p->length = length;
    if(strlen(host)>FLAT_TUNNEL_HOST_MAX){packet_free(p);return -1;}
    strcpy(p->host,host); p->port=port;
    if(ch->out_tail) ch->out_tail->next=p; else ch->out_head=p; ch->out_tail=p;
    ++ch->out_count; ch->out_bytes+=length; ++c->pending_count; c->pending_bytes+=length;
    return 0;
}
static int client_route(void *ctx,const char *host,uint16_t port) {
    FlatTunnelRuntimeUdpClient *c=(FlatTunnelRuntimeUdpClient *)ctx;
    return c->callbacks.route ? c->callbacks.route(c->context,host,port) : 1;
}
static int client_send(void *ctx,uint64_t socket_id,const char *host,uint16_t port,
                       const void *data,size_t length) {
    FlatTunnelRuntimeUdpClient *c=(FlatTunnelRuntimeUdpClient *)ctx;
    UdpClientChannel *ch=find_socket(c,socket_id);
    int rc;
    if(!c||c->transport_failed||!host||!port||(!data&&length)||length>UDP_CLIENT_MAX_DATAGRAM) return -1;
    if(!ch) {
        FlatTunnelMessage m;
        if(c->channel_count>=c->config.max_channels || c->next_channel==0 || c->next_channel==UINT32_MAX) return 1;
        ch=(UdpClientChannel *)calloc(1,sizeof *ch); if(!ch)return -1;
        ch->socket_id=socket_id; ch->channel_id=c->next_channel++;
        ch->bind_pending=1; ch->next=c->channels; c->channels=ch; ++c->channel_count;
        memset(&m,0,sizeof m); m.type=FLAT_TUNNEL_UDP_BIND; m.channel_id=ch->channel_id;
        rc=c->callbacks.send_message(c->context,&m);
        if(rc==0) ch->bind_pending=0;
        else if(rc!=-2){channel_remove(c,ch);return -1;}
    }
    rc=queue_packet(c,ch,host,port,data,length);
    return rc;
}
static int client_close(void *ctx,uint64_t socket_id) {
    FlatTunnelRuntimeUdpClient *c=(FlatTunnelRuntimeUdpClient *)ctx;
    UdpClientChannel *ch=find_socket(c,socket_id);
    int rc=0;
    if(!ch)return 0;
    if(!c->transport_failed) {
        FlatTunnelMessage m; memset(&m,0,sizeof m); m.type=FLAT_TUNNEL_UDP_CLOSE; m.channel_id=ch->channel_id;
        rc=c->callbacks.send_message(c->context,&m);
    }
    channel_remove(c,ch); return rc==0||rc==-2?0:-1;
}
static void client_event_consumed(void *ctx,uint64_t socket_id) {
    FlatTunnelRuntimeUdpClient *c=(FlatTunnelRuntimeUdpClient *)ctx;
    (void)socket_id;
    if(c) (void)flat_tunnel_runtime_udp_client_poll(c, c->config.max_pending_datagrams);
}
static const FlatRuntimeVirtualUdpRemoteOps g_ops={client_route,client_send,client_close,client_event_consumed};
const FlatRuntimeVirtualUdpRemoteOps *flat_tunnel_runtime_udp_client_ops(void){return &g_ops;}

FlatTunnelRuntimeUdpClient *flat_tunnel_runtime_udp_client_create(FlatRuntimeVirtualUdp *udp,
        const FlatTunnelRuntimeUdpClientConfig *cfg,const FlatTunnelRuntimeUdpClientCallbacks *cb,void *ctx){
    FlatTunnelRuntimeUdpClient *c;
    if(!udp||!cfg||!cb||!cb->send_message||!cfg->max_channels||cfg->max_channels>4096||
       !cfg->max_pending_datagrams||cfg->max_pending_datagrams>65536||
       !cfg->max_pending_bytes||cfg->max_pending_bytes>64u*1024u*1024u)return NULL;
    c=(FlatTunnelRuntimeUdpClient *)calloc(1,sizeof *c); if(!c)return NULL;
    c->udp=udp;c->config=*cfg;c->callbacks=*cb;c->context=ctx;c->next_channel=UDP_CLIENT_FIRST_CHANNEL;
    return c;
}
void flat_tunnel_runtime_udp_client_destroy(FlatTunnelRuntimeUdpClient *c) {
    UdpClientChannel *ch;
    UdpIncoming *in;
    if (!c) return;
    ch = c->channels;
    while (ch) {
        UdpClientChannel *next = ch->next;
        if (!c->transport_failed) {
            FlatTunnelMessage close_message;
            memset(&close_message, 0, sizeof close_message);
            close_message.type = FLAT_TUNNEL_UDP_CLOSE;
            close_message.channel_id = ch->channel_id;
            (void)c->callbacks.send_message(c->context, &close_message);
        }
        packet_list_free(ch->out_head);
        free(ch);
        ch = next;
    }
    in = c->in_head;
    while (in) { UdpIncoming *next = in->next; free(in->packet.data); free(in); in = next; }
    free(c);
}

int flat_tunnel_runtime_udp_client_message(FlatTunnelRuntimeUdpClient *c,const FlatTunnelMessage *m){
    UdpClientChannel *ch;
    if(!c||!m)return -1;
    ch=find_channel(c,m->channel_id);if(!ch)return 0;
    if(m->type==FLAT_TUNNEL_UDP_BOUND){
        if(m->status){channel_remove(c,ch);return -1;}ch->bound=1;return 0;
    }
    if(m->type==FLAT_TUNNEL_UDP_DATAGRAM){
        UdpIncoming *in;char host[FLAT_TUNNEL_HOST_MAX+1u];int rc;
        if(!m->host||!m->host_length||m->host_length>FLAT_TUNNEL_HOST_MAX||m->data_length>UDP_CLIENT_MAX_DATAGRAM)return -1;
        memcpy(host,m->host,m->host_length);host[m->host_length]='\0';
        rc=flat_runtime_virtual_udp_remote_receive(c->udp,ch->socket_id,m->data,m->data_length,host,m->port);
        /* Runtime event publication returns a positive count on success. */
        if (rc >= 0) return 0;
        if (rc != -2) return -1;
        if(c->pending_count>=c->config.max_pending_datagrams||m->data_length>c->config.max_pending_bytes-c->pending_bytes)return -2;
        in=(UdpIncoming *)calloc(1,sizeof *in);if(!in)return -1;
        in->packet.data=(unsigned char *)malloc(m->data_length?m->data_length:1u);if(!in->packet.data){free(in);return -1;}
        if (m->data_length) memcpy(in->packet.data, m->data, m->data_length);
        in->packet.length = m->data_length;
        strcpy(in->packet.host,host);in->packet.port=m->port;in->socket_id=ch->socket_id;
        if(c->in_tail)c->in_tail->next=in;else c->in_head=in;c->in_tail=in;
        ++c->pending_count;c->pending_bytes+=m->data_length;return 0;
    }
    return 1;
}
size_t flat_tunnel_runtime_udp_client_poll(FlatTunnelRuntimeUdpClient *c, size_t max) {
    UdpClientChannel *ch;
    size_t work = 0;
    if (!c || c->transport_failed || !max) return 0;
    for (ch = c->channels; ch && work < max; ) {
        UdpClientChannel *next = ch->next;
        if (ch->bind_pending) {
            FlatTunnelMessage bind_message;
            int rc;
            memset(&bind_message, 0, sizeof bind_message);
            bind_message.type = FLAT_TUNNEL_UDP_BIND;
            bind_message.channel_id = ch->channel_id;
            rc = c->callbacks.send_message(c->context, &bind_message);
            ++work;
            if (rc == 0) ch->bind_pending = 0;
            else if (rc != -2) {
                channel_remove(c, ch);
                ch = NULL;
            }
        }
        while (ch && ch->bound && ch->out_head && work < max) {
            UdpPacket *packet = ch->out_head;
            FlatTunnelMessage message;
            int rc;
            memset(&message, 0, sizeof message);
            message.type = FLAT_TUNNEL_UDP_DATAGRAM;
            message.channel_id = ch->channel_id;
            message.host = (const unsigned char *)packet->host;
            message.host_length = (uint16_t)strlen(packet->host);
            message.port = packet->port;
            message.data = packet->data;
            message.data_length = (uint32_t)packet->length;
            rc = c->callbacks.send_message(c->context, &message);
            ++work;
            if (rc == -2) break;
            if (rc != 0) {
                channel_remove(c, ch);
                ch = NULL;
                break;
            }
            ch->out_head = packet->next;
            if (!ch->out_head) ch->out_tail = NULL;
            --ch->out_count;
            ch->out_bytes -= packet->length;
            --c->pending_count;
            c->pending_bytes -= packet->length;
            packet_free(packet);
        }
        ch = next;
    }
    while (c->in_head && work < max) {
        UdpIncoming *incoming = c->in_head;
        int rc = flat_runtime_virtual_udp_remote_receive(c->udp,
            incoming->socket_id, incoming->packet.data, incoming->packet.length,
            incoming->packet.host, incoming->packet.port);
        ++work;
        if (rc == -2) break;
        c->in_head = incoming->next;
        if (!c->in_head) c->in_tail = NULL;
        --c->pending_count;
        c->pending_bytes -= incoming->packet.length;
        free(incoming->packet.data);
        free(incoming);
    }
    return work;
}
void flat_tunnel_runtime_udp_client_transport_failed(FlatTunnelRuntimeUdpClient *c) {
    UdpClientChannel *ch;
    UdpIncoming *incoming;
    if (!c) return;
    c->transport_failed = 1;
    ch = c->channels;
    while (ch) {
        UdpClientChannel *next = ch->next;
        packet_list_free(ch->out_head);
        free(ch);
        ch = next;
    }
    c->channels = NULL;
    c->channel_count = 0;
    incoming = c->in_head;
    while (incoming) {
        UdpIncoming *next = incoming->next;
        free(incoming->packet.data);
        free(incoming);
        incoming = next;
    }
    c->in_head = c->in_tail = NULL;
    c->pending_count = 0;
    c->pending_bytes = 0;
}
int flat_tunnel_runtime_udp_client_restart(FlatTunnelRuntimeUdpClient *c) {
    if (!c) return -1;
    if (!c->transport_failed) return 0;
    /* A failed transport invalidates every FLT1 channel. Never resurrect old
       channel IDs or queued datagrams; surviving virtual UDP sockets bind new
       channels lazily on their next send after authentication. */
    if (c->channels || c->channel_count || c->in_head || c->pending_count ||
        c->pending_bytes) return -1;
    c->in_tail = NULL;
    c->transport_failed = 0;
    return 0;
}
size_t flat_tunnel_runtime_udp_client_channels(const FlatTunnelRuntimeUdpClient*c){return c?c->channel_count:0;}
size_t flat_tunnel_runtime_udp_client_pending_bytes(const FlatTunnelRuntimeUdpClient*c){return c?c->pending_bytes:0;}
