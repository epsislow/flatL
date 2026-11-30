#include "flat_tunnel_ws_browser.h"
#include "flat_tunnel_protocol.h"
#include "flat_tunnel_messages.h"
#include "flat_value.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FlatRuntime { int unused; };
struct FlatCollectionPool { int unused; };
struct FlatStringPool { int unused; };
struct FlatWsEventClient { int unused; };

typedef struct FakeEvent { int ready; FlatValue value; } FakeEvent;
static FakeEvent events[4];
static unsigned char incoming[4096];
static size_t incoming_length;
static unsigned char sent[8][4096];
static size_t sent_lengths[8];
static int sent_count, stopped, ready_count, closed_count, error_count, pong_count;
static uint64_t pong_nonce;
static FlatRuntime runtime_instance;
static FlatCollectionPool coll_instance;
static FlatStringPool pool_instance;

FlatCollectionPool *flat_coll_create(void) { return &coll_instance; }
void flat_coll_destroy(FlatCollectionPool *p) { (void)p; }
FlatStringPool *flat_pool_create(void) { return &pool_instance; }
void flat_pool_destroy(FlatStringPool *p) { (void)p; }
void flat_value_release(FlatCollectionPool *c, FlatStringPool *p, const FlatValue *v) { (void)c; (void)p; (void)v; }
const uint8_t *flat_pool_read(const FlatStringPool *p, uint32_t id, size_t *n) {
    (void)p; if (id != 1) return NULL; if (n) *n = incoming_length; return incoming;
}
int flat_obj_get(const FlatCollectionPool *p, uint32_t id, const char *key, FlatValue *out) {
    (void)p; if (id != 1 || !key || !out) return -1;
    memset(out, 0, sizeof *out);
    if (strcmp(key, "opcode") == 0) { out->tag = VAL_NUMBER; out->u.number.payload.f64 = FLAT_WS_BINARY; return 0; }
    if (strcmp(key, "data") == 0) { out->tag = VAL_STR_REF; out->u.ref_id = 1; return 0; }
    return -1;
}
int flat_value_get_cstr(const FlatValue *v, const FlatStringPool *p, char *buf, size_t cap) {
    (void)p; if (!v || !buf || cap < 2 || v->tag != VAL_STR_REF) return -1;
    snprintf(buf, cap, "%s", "simulated browser transport error"); return 0;
}
int flat_runtime_event_subscribe(FlatRuntime *rt, uint64_t source, const char *kind,
                                 const char *name, FlatEventSubscriptionId *out) {
    int i; (void)rt; (void)source; (void)kind;
    if (!name || !out) return -1;
    if (strcmp(name,"open")==0)i=0; else if(strcmp(name,"receive")==0)i=1;
    else if(strcmp(name,"close")==0)i=2; else if(strcmp(name,"error")==0)i=3; else return -1;
    *out=(FlatEventSubscriptionId)(i+1); return 0;
}
int flat_runtime_event_unsubscribe(FlatRuntime *rt, FlatEventSubscriptionId id) {
    (void)rt; if (id<1 || id>4) return -1; return 0;
}
int flat_runtime_event_next(FlatRuntime *rt, FlatEventSubscriptionId id,
                            FlatCollectionPool *c, FlatStringPool *p,
                            struct FlatFileTable *f, FlatValue *out) {
    int i=(int)id-1; (void)rt; (void)c; (void)p; (void)f;
    if (i<0 || i>=4 || !out) return -1;
    if (!events[i].ready) return 0;
    *out=events[i].value; events[i].ready=0; return 1;
}
int flat_ws_event_client_start(FlatRuntime *rt, uint64_t id, const char *url,
                               long timeout, size_t max_frame,
                               FlatWsEventClient **out, char *error, size_t cap) {
    (void)rt; (void)id; (void)url; (void)timeout; (void)max_frame; (void)error; (void)cap;
    *out=(FlatWsEventClient*)calloc(1,sizeof(FlatWsEventClient)); return *out?0:-1;
}
int flat_ws_event_client_send(FlatWsEventClient *c, FlatWsOpcode opcode,
                              const void *data, size_t length, long timeout,
                              char *error, size_t cap) {
    (void)c; (void)timeout; (void)error; (void)cap;
    if (opcode!=FLAT_WS_BINARY || sent_count>=8 || length>sizeof sent[0]) return -1;
    memcpy(sent[sent_count],data,length); sent_lengths[sent_count++]=length; return 0;
}
void flat_ws_event_client_stop(FlatWsEventClient *c) { if(c){stopped++;free(c);} }

static void queue_simple(int index) {
    memset(&events[index],0,sizeof events[index]); events[index].ready=1;
    events[index].value.tag=VAL_NULL;
}
static int queue_message(const FlatTunnelMessage *message) {
    size_t n=0;
    if(flat_tunnel_message_encode(message,incoming,sizeof incoming,&n)!=0)return -1;
    incoming_length=n;
    memset(&events[1],0,sizeof events[1]); events[1].ready=1;
    events[1].value.tag=VAL_OBJECT; events[1].value.u.coll_id=1; return 0;
}
static int decode_sent(int index, FlatTunnelMessage *message) {
    FlatTunnelFrame frame;
    if(index>=sent_count || flat_tunnel_frame_decode(sent[index],sent_lengths[index],&frame)!=0 ||
       flat_tunnel_message_decode(&frame,message)!=0)return -1;
    return 0;
}
static void on_ready(void *ctx){(void)ctx;ready_count++;}
static void on_closed(void *ctx){(void)ctx;closed_count++;}
static void on_error(void *ctx,int code,const char *msg){(void)ctx;(void)code;(void)msg;error_count++;}
static void on_pong(void *ctx,uint64_t nonce){(void)ctx;pong_count++;pong_nonce=nonce;}

int main(void) {
    FlatTunnelWsAdapterCallbacks callbacks;
    FlatTunnelWsBrowserClient *client=NULL;
    FlatTunnelMessage message, decoded;
    char error[128]={0};
    const unsigned char token[]="browser-secret";
    memset(&callbacks,0,sizeof callbacks);
    callbacks.on_ready=on_ready; callbacks.on_closed=on_closed;
    callbacks.on_error=on_error; callbacks.on_pong=on_pong;
    if(flat_tunnel_ws_browser_client_connect(&runtime_instance,55,"wss://example.invalid/tunnel",
       token,sizeof token-1,5000,65536,&callbacks,NULL,&client,error,sizeof error)!=0 || !client) return 1;
    if(flat_tunnel_ws_browser_client_poll(client,8)!=0) return 9;
    queue_simple(0);
    if(flat_tunnel_ws_browser_client_poll(client,8)!=1 || sent_count!=1 ||
       decode_sent(0,&decoded)!=0 || decoded.type!=FLAT_TUNNEL_HELLO) return 2;
    memset(&message,0,sizeof message); message.type=FLAT_TUNNEL_HELLO_ACK;
    message.selected_version=FLAT_TUNNEL_PROTOCOL_VERSION;
    if(queue_message(&message)!=0 || flat_tunnel_ws_browser_client_poll(client,8)!=1 ||
       sent_count!=2 || decode_sent(1,&decoded)!=0 || decoded.type!=FLAT_TUNNEL_AUTH ||
       decoded.data_length!=sizeof token-1 || memcmp(decoded.data,token,sizeof token-1)!=0) return 3;
    memset(&message,0,sizeof message); message.type=FLAT_TUNNEL_AUTH_OK;
    if(queue_message(&message)!=0 || flat_tunnel_ws_browser_client_poll(client,8)!=1 ||
       ready_count!=1 || flat_tunnel_ws_browser_client_state(client)!=FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED) return 4;
    memset(&message,0,sizeof message); message.type=FLAT_TUNNEL_TCP_OPEN;
    message.channel_id=9; message.host=(const unsigned char *)"example.com";
    message.host_length=11; message.port=443;
    if(flat_tunnel_ws_browser_client_send(client,&message)!=0 || sent_count!=3 ||
       decode_sent(2,&decoded)!=0 || decoded.type!=FLAT_TUNNEL_TCP_OPEN ||
       decoded.channel_id!=9 || decoded.port!=443 || decoded.host_length!=11) return 10;
    if(flat_tunnel_ws_browser_client_ping(client,0x1020304050607080ULL)!=0 || sent_count!=4 ||
       decode_sent(3,&decoded)!=0 || decoded.type!=FLAT_TUNNEL_PING) return 5;
    memset(&message,0,sizeof message); message.type=FLAT_TUNNEL_PONG;
    message.nonce=0x1020304050607080ULL;
    if(queue_message(&message)!=0 || flat_tunnel_ws_browser_client_poll(client,8)!=1 ||
       pong_count!=1 || pong_nonce!=message.nonce) return 6;
    queue_simple(2);
    if(flat_tunnel_ws_browser_client_poll(client,8)!=1 || closed_count!=1 ||
       flat_tunnel_ws_browser_client_state(client)!=FLAT_TUNNEL_WS_ADAPTER_CLOSED) return 7;
    flat_tunnel_ws_browser_client_destroy(client);
    if(stopped!=1 || error_count!=0) return 8;
    puts("tunnel-ws-browser-binding-validated");
    return 0;
}
