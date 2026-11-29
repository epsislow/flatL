#include "flat_ws_server_registry.h"
#include "flat_sync.h"
#include "flat_ws_server_frames_internal.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdatomic.h>

typedef struct WsOutFrame { unsigned char *data; size_t length, offset; struct WsOutFrame *next; } WsOutFrame;
#define WS_OUT_MAX_BYTES (4u * 1024u * 1024u)
#define WS_OUT_MAX_FRAMES 256u
#define WS_OUT_GLOBAL_MAX_BYTES (16u * 1024u * 1024u)
#define WS_OUT_GLOBAL_MAX_FRAMES 1024u
#define WS_OUT_FLUSH_BUDGET (64u * 1024u)
typedef struct WsListenerRec { uint64_t id; FlatWsServerListener *value; unsigned active; int closing; struct WsListenerRec *next; } WsListenerRec;
typedef struct WsPeerRec { uint64_t id; uint64_t listener_id; intptr_t value; unsigned active; int closing; int upgrade_status; FlatWsServerUpgrade *upgrade; FlatWsServerFrameReader *frame_reader; unsigned char frame_input[16384]; size_t frame_input_used, frame_input_offset; WsOutFrame *send_head, *send_tail; size_t send_queued_bytes, send_queued_frames; int close_after_flush; FlatMutex send_mutex; FlatMutex receive_mutex; struct WsPeerRec *next; } WsPeerRec;
struct FlatWsServerRegistry { FlatMutex mutex; FlatCond cond; uint64_t next_id; int closing; size_t outbound_queued_bytes, outbound_queued_frames; WsListenerRec *listeners; WsPeerRec *peers; };
static void regerr(char *e,unsigned long n,const char *s){if(e&&n)snprintf(e,(size_t)n,"%s",s);}
static void registry_outbound_release(FlatWsServerRegistry *r, size_t bytes, size_t frames);
/* Internal one-shot fault hook. Its declaration is exposed only to
 * FLAT_RUNTIME_TESTING harnesses; production code has no caller. */
static atomic_int ws_registry_test_fail_alloc_stage = ATOMIC_VAR_INIT(0);
void flat_ws_server_registry_test_fail_next_alloc(int stage) {
    atomic_store(&ws_registry_test_fail_alloc_stage, stage);
}
static int ws_registry_test_take_alloc_failure(int stage) {
    int expected = stage;
    return atomic_compare_exchange_strong(&ws_registry_test_fail_alloc_stage,
                                          &expected, 0);
}
FlatWsServerRegistry *flat_ws_server_registry_create(void){FlatWsServerRegistry*r=(FlatWsServerRegistry*)calloc(1,sizeof *r);if(!r)return NULL;if(flat_mutex_init(&r->mutex)||flat_cond_init(&r->cond)){free(r);return NULL;}r->next_id=1;return r;}
static uint64_t allocid(FlatWsServerRegistry*r){uint64_t id=r->next_id;if(!id||id>=(UINT64_C(1)<<63))return 0;r->next_id++;return id;}
int flat_ws_server_registry_listen(FlatWsServerRegistry*r,const char*h,uint16_t port,int backlog,uint64_t*out,uint16_t*bound,char*e,unsigned long ec){WsListenerRec*x;FlatWsServerListener*l=NULL;uint64_t id;if(out)*out=0;if(!r||!out||!bound)return -1;if(flat_ws_server_listener_open(h,port,backlog,&l,bound,e,ec))return -1;x=(WsListenerRec*)calloc(1,sizeof*x);if(!x){flat_ws_server_listener_close(l);return -1;}flat_mutex_lock(&r->mutex);id=r->closing?0:allocid(r);if(id){x->id=id;x->value=l;x->next=r->listeners;r->listeners=x;*out=id;}flat_mutex_unlock(&r->mutex);if(!id){flat_ws_server_listener_close(l);free(x);regerr(e,ec,"registry is shutting down or ID space exhausted");return -1;}return 0;}
static WsListenerRec *listener_acquire(FlatWsServerRegistry*r,uint64_t id){WsListenerRec*x;for(x=r->listeners;x;x=x->next)if(x->id==id&&!x->closing){x->active++;return x;}return NULL;}
int flat_ws_server_registry_listener_descriptor(FlatWsServerRegistry*r,uint64_t id,intptr_t*out){WsListenerRec*x;if(out)*out=(intptr_t)-1;if(!r||!out)return -1;flat_mutex_lock(&r->mutex);x=listener_acquire(r,id);if(x)*out=flat_ws_server_listener_descriptor(x->value);if(x){if(x->active)x->active--;flat_cond_broadcast(&r->cond);}flat_mutex_unlock(&r->mutex);return x&&*out!=(intptr_t)-1?0:-1;}
static WsPeerRec *peer_acquire(FlatWsServerRegistry*r,uint64_t id){WsPeerRec*x;for(x=r->peers;x;x=x->next)if(x->id==id&&!x->closing){x->active++;return x;}return NULL;}
static void release_op(FlatWsServerRegistry*r,unsigned *active){flat_mutex_lock(&r->mutex);if(*active)(*active)--;flat_cond_broadcast(&r->cond);flat_mutex_unlock(&r->mutex);}
int flat_ws_server_registry_accept(FlatWsServerRegistry*r,uint64_t lid,long ms,uint64_t*out,char*e,unsigned long ec){WsListenerRec*l;intptr_t fd=-1;WsPeerRec*p;uint64_t id;if(out)*out=0;if(!r||!out)return -1;flat_mutex_lock(&r->mutex);l=listener_acquire(r,lid);flat_mutex_unlock(&r->mutex);if(!l){regerr(e,ec,"unknown or closing listener");return -1;}if(flat_ws_server_listener_accept(l->value,ms,&fd,e,ec)){release_op(r,&l->active);return -1;}p=(WsPeerRec*)calloc(1,sizeof*p);if(!p){flat_ws_server_peer_close(fd);release_op(r,&l->active);return -1;}if(flat_mutex_init(&p->send_mutex)!=0){flat_ws_server_peer_close(fd);free(p);release_op(r,&l->active);return -1;}if(flat_mutex_init(&p->receive_mutex)!=0){flat_mutex_destroy(&p->send_mutex);flat_ws_server_peer_close(fd);free(p);release_op(r,&l->active);return -1;}flat_mutex_lock(&r->mutex);id=(!r->closing&&!l->closing)?allocid(r):0;if(id){p->id=id;p->listener_id=lid;p->value=fd;p->next=r->peers;r->peers=p;*out=id;}flat_mutex_unlock(&r->mutex);release_op(r,&l->active);if(!id){flat_ws_server_peer_close(fd);flat_mutex_destroy(&p->receive_mutex);flat_mutex_destroy(&p->send_mutex);free(p);regerr(e,ec,"registry is shutting down");return -1;}return 0;}
int flat_ws_server_registry_peer_descriptor(FlatWsServerRegistry *r, uint64_t id,
                                            intptr_t *out) {
    WsPeerRec *p;
    if (out) *out = (intptr_t)-1;
    if (!r || !out) return -1;
    flat_mutex_lock(&r->mutex);
    p = peer_acquire(r, id);
    if (p) *out = p->value;
    if (p) { p->active--; flat_cond_broadcast(&r->cond); }
    flat_mutex_unlock(&r->mutex);
    return p && *out != (intptr_t)-1 ? 0 : -1;
}
int flat_ws_server_registry_peer_listener(FlatWsServerRegistry *r, uint64_t id,
                                          uint64_t *out_listener_id) {
    WsPeerRec *p;
    if (out_listener_id) *out_listener_id = 0;
    if (!r || !out_listener_id) return -1;
    flat_mutex_lock(&r->mutex);
    p = peer_acquire(r, id);
    if (p) {
        *out_listener_id = p->listener_id;
        p->active--;
        flat_cond_broadcast(&r->cond);
    }
    flat_mutex_unlock(&r->mutex);
    return p ? 0 : -1;
}
int flat_ws_server_registry_upgrade_begin(FlatWsServerRegistry *r, uint64_t id,
                                          intptr_t *out_descriptor,
                                          unsigned *out_events,
                                          char *e, unsigned long ec) {
    WsPeerRec *p;
    FlatWsServerUpgrade *u;
    if (out_descriptor) *out_descriptor = (intptr_t)-1;
    if (out_events) *out_events = 0;
    if (!r || !out_descriptor || !out_events) return -1;
    flat_mutex_lock(&r->mutex);
    p = peer_acquire(r, id);
    flat_mutex_unlock(&r->mutex);
    if (!p) { regerr(e, ec, "unknown or closing peer"); return -1; }
    flat_mutex_lock(&p->receive_mutex);
    if (p->upgrade_status != 0 || p->upgrade) {
        regerr(e, ec, "WebSocket upgrade already started");
        u = NULL;
    } else {
        u = flat_ws_server_upgrade_begin(p->value, e, ec);
        if (u) p->upgrade = u;
    }
    if (u) {
        *out_descriptor = p->value;
        *out_events = flat_ws_server_upgrade_wanted_events(u);
    }
    flat_mutex_unlock(&p->receive_mutex);
    release_op(r, &p->active);
    return u ? 0 : -1;
}
int flat_ws_server_registry_upgrade_step(FlatWsServerRegistry *r, uint64_t id,
                                         unsigned *out_events,
                                         char *e, unsigned long ec) {
    WsPeerRec *p;
    FlatWsServerUpgrade *u;
    int rc;
    if (out_events) *out_events = 0;
    if (!r || !out_events) return -1;
    flat_mutex_lock(&r->mutex);
    p = peer_acquire(r, id);
    flat_mutex_unlock(&r->mutex);
    if (!p) return -1;
    flat_mutex_lock(&p->receive_mutex);
    u = p->upgrade;
    if (!u || p->upgrade_status != 0) {
        rc = p->upgrade_status == 2 ? 1 : -1;
    } else {
        rc = flat_ws_server_upgrade_step(u, e, ec);
        if (rc == 0) *out_events = flat_ws_server_upgrade_wanted_events(u);
        else {
            flat_ws_server_upgrade_destroy(u);
            p->upgrade = NULL;
            p->upgrade_status = rc == 1 ? 2 : -1;
        }
    }
    flat_mutex_unlock(&p->receive_mutex);
    if (rc != 0) {
        flat_mutex_lock(&r->mutex);
        flat_cond_broadcast(&r->cond);
        flat_mutex_unlock(&r->mutex);
    }
    release_op(r, &p->active);
    return rc;
}
int flat_ws_server_registry_frame_start(FlatWsServerRegistry *r, uint64_t id) {
    WsPeerRec *p;
    int rc = -1;
    if (!r) return -1;
    flat_mutex_lock(&r->mutex);
    p = peer_acquire(r, id);
    flat_mutex_unlock(&r->mutex);
    if (!p) return -1;
    flat_mutex_lock(&p->receive_mutex);
    if (p->upgrade_status == 2 && !p->frame_reader &&
        flat_ws_server_peer_set_nonblocking(p->value, 1) == 0) {
        p->frame_reader = flat_ws_server_frame_reader_create(16UL * 1024UL * 1024UL);
        if (p->frame_reader) rc = 0;
        else (void)flat_ws_server_peer_set_nonblocking(p->value, 0);
    } else if (p->frame_reader) rc = 0;
    flat_mutex_unlock(&p->receive_mutex);
    release_op(r, &p->active);
    return rc;
}

/* Returns -2 until the HTTP Upgrade has completed and frame reading is armed,
 * 0 when the socket would block, 1 with one decoded event, and -1 on EOF/error. */
int flat_ws_server_registry_frame_read(FlatWsServerRegistry *r, uint64_t id,
                                       FlatWsServerFrameEvent *out_event,
                                       char *error, unsigned long error_capacity) {
    WsPeerRec *p;
    int rc = -1;
    if (out_event) memset(out_event, 0, sizeof *out_event);
    if (!r || !out_event) return -1;
    flat_mutex_lock(&r->mutex);
    p = peer_acquire(r, id);
    flat_mutex_unlock(&r->mutex);
    if (!p) return -1;
    flat_mutex_lock(&p->receive_mutex);
    if (!p->frame_reader) {
        rc = -2;
    } else {
        for (;;) {
            if (p->frame_input_offset < p->frame_input_used) {
                size_t consumed = 0;
                size_t available = p->frame_input_used - p->frame_input_offset;
                rc = flat_ws_server_frame_reader_feed(p->frame_reader,
                    p->frame_input + p->frame_input_offset, available,
                    &consumed, out_event, error, error_capacity);
                p->frame_input_offset += consumed;
                if (p->frame_input_offset == p->frame_input_used)
                    p->frame_input_offset = p->frame_input_used = 0;
                if (rc != 0) break;
                if (consumed == 0) {
                    rc = -1;
                    if (error && error_capacity)
                        snprintf(error, (size_t)error_capacity,
                                 "WebSocket frame reader made no progress");
                    break;
                }
                continue;
            }
            {
                size_t received = 0;
                int read_rc = flat_ws_server_peer_recv_nonblocking(p->value,
                    p->frame_input, sizeof p->frame_input, &received);
                if (read_rc <= 0) {
                    rc = read_rc;
                    if (read_rc < 0 && error && error_capacity)
                        snprintf(error, (size_t)error_capacity,
                                 "WebSocket peer closed or read failed");
                    break;
                }
                p->frame_input_offset = 0;
                p->frame_input_used = received;
            }
        }
    }
    flat_mutex_unlock(&p->receive_mutex);
    release_op(r, &p->active);
    return rc;
}

int flat_ws_server_registry_upgrade(FlatWsServerRegistry*r,uint64_t id,long ms,char*e,unsigned long ec){WsPeerRec*p;int rc;if(!r)return -1;flat_mutex_lock(&r->mutex);p=peer_acquire(r,id);flat_mutex_unlock(&r->mutex);if(!p){regerr(e,ec,"unknown or closing peer");return -1;}flat_mutex_lock(&p->receive_mutex);if(p->upgrade_status==2){rc=0;}else if(p->upgrade_status!=0){rc=-1;regerr(e,ec,"asynchronous WebSocket upgrade has not completed");}else{flat_mutex_lock(&p->send_mutex);rc=flat_ws_server_peer_accept_upgrade(p->value,ms,e,ec);flat_mutex_unlock(&p->send_mutex);}flat_mutex_unlock(&p->receive_mutex);release_op(r,&p->active);return rc;}
int flat_ws_server_registry_send(FlatWsServerRegistry*r,uint64_t id,FlatWsServerOpcode op,const void*d,unsigned long n,char*e,unsigned long ec){WsPeerRec*p;int rc;if(!r)return -1;flat_mutex_lock(&r->mutex);p=peer_acquire(r,id);flat_mutex_unlock(&r->mutex);if(!p){regerr(e,ec,"unknown or closing peer");return -1;}flat_mutex_lock(&p->send_mutex);if(p->close_after_flush){regerr(e,ec,"WebSocket peer is closing after queued frames flush");rc=-1;}else rc=flat_ws_server_peer_send(p->value,op,d,n,e,ec);flat_mutex_unlock(&p->send_mutex);release_op(r,&p->active);return rc;}
static void registry_outbound_release(FlatWsServerRegistry *r,
                                      size_t bytes, size_t frames) {
    if (!r || (!bytes && !frames)) return;
    flat_mutex_lock(&r->mutex);
    if (r->outbound_queued_bytes >= bytes) r->outbound_queued_bytes -= bytes;
    else r->outbound_queued_bytes = 0;
    if (r->outbound_queued_frames >= frames) r->outbound_queued_frames -= frames;
    else r->outbound_queued_frames = 0;
    flat_mutex_unlock(&r->mutex);
}

static int registry_send_enqueue_internal(FlatWsServerRegistry *r, uint64_t id,
                                          FlatWsServerOpcode op, const void *d,
                                          unsigned long n, int close_after_flush,
                                          char *e, unsigned long ec) {
    WsPeerRec *p = NULL;
    WsOutFrame *node = NULL;
    unsigned char *encoded = NULL;
    size_t encoded_len, header_len, actual_len = 0;
    int rc = -1, reserved = 0;
    if (!r) return -1;
    if ((!d && n) || !(op == FLAT_WS_SERVER_TEXT || op == FLAT_WS_SERVER_BINARY ||
        op == FLAT_WS_SERVER_CLOSE || op == FLAT_WS_SERVER_PING ||
        op == FLAT_WS_SERVER_PONG) || ((op & 8) && n > 125) ||
        (close_after_flush && op != FLAT_WS_SERVER_CLOSE)) {
        regerr(e, ec, "invalid WebSocket send arguments");
        return -1;
    }
    if (n > WS_OUT_MAX_BYTES - 10u) {
        regerr(e, ec, "WebSocket frame exceeds outbound queue capacity");
        return 1;
    }
    header_len = n < 126 ? 2u : (n <= 65535u ? 4u : 10u);
    encoded_len = header_len + (size_t)n;

    /* Reserve the runtime-wide budget before allocating the encoded frame. The
     * reservation covers both queued buffers and concurrent enqueue operations
     * that are currently constructing their frame. */
    flat_mutex_lock(&r->mutex);
    p = peer_acquire(r, id);
    if (!p) {
        flat_mutex_unlock(&r->mutex);
        regerr(e, ec, "unknown or closing peer");
        return -1;
    }
    if (r->outbound_queued_frames >= WS_OUT_GLOBAL_MAX_FRAMES ||
        encoded_len > WS_OUT_GLOBAL_MAX_BYTES - r->outbound_queued_bytes) {
        flat_mutex_unlock(&r->mutex);
        release_op(r, &p->active);
        regerr(e, ec, "runtime WebSocket outbound memory budget is full (backpressure)");
        return 1;
    }
    r->outbound_queued_bytes += encoded_len;
    r->outbound_queued_frames++;
    reserved = 1;
    flat_mutex_unlock(&r->mutex);

    if (ws_registry_test_take_alloc_failure(1) ||
        flat_ws_server_frame_encode(op, d, n, &encoded, &actual_len, e, ec) != 0 ||
        actual_len != encoded_len) {
        free(encoded);
        registry_outbound_release(r, encoded_len, 1);
        release_op(r, &p->active);
        if (!e || !ec || !e[0]) regerr(e, ec, "injected WebSocket frame allocation failure");
        return -1;
    }
    if (ws_registry_test_take_alloc_failure(2)) {
        free(encoded);
        registry_outbound_release(r, encoded_len, 1);
        release_op(r, &p->active);
        regerr(e, ec, "injected WebSocket outbound queue node allocation failure");
        return -1;
    }
    node = (WsOutFrame *)calloc(1, sizeof *node);
    if (!node) {
        free(encoded);
        registry_outbound_release(r, encoded_len, 1);
        release_op(r, &p->active);
        regerr(e, ec, "out of memory");
        return -1;
    }
    node->data = encoded;
    node->length = encoded_len;

    flat_mutex_lock(&p->send_mutex);
    if (p->close_after_flush) {
        rc = -1;
        regerr(e, ec, "WebSocket peer is closing after queued frames flush");
    } else if (p->send_queued_frames >= WS_OUT_MAX_FRAMES ||
               encoded_len > WS_OUT_MAX_BYTES - p->send_queued_bytes) {
        rc = 1;
        regerr(e, ec, "WebSocket outbound queue is full (backpressure)");
    } else {
        if (p->send_tail) p->send_tail->next = node;
        else p->send_head = node;
        p->send_tail = node;
        p->send_queued_frames++;
        p->send_queued_bytes += encoded_len;
        if (close_after_flush) p->close_after_flush = 1;
        node = NULL;
        reserved = 0;
        rc = 0;
        if (e && ec) e[0] = '\0';
    }
    flat_mutex_unlock(&p->send_mutex);
    if (node) { free(node->data); free(node); }
    if (reserved) registry_outbound_release(r, encoded_len, 1);
    release_op(r, &p->active);
    return rc;
}

int flat_ws_server_registry_send_enqueue(FlatWsServerRegistry *r, uint64_t id,
                                         FlatWsServerOpcode op, const void *d,
                                         unsigned long n, char *e, unsigned long ec) {
    return registry_send_enqueue_internal(r, id, op, d, n,
        op == FLAT_WS_SERVER_CLOSE, e, ec);
}

int flat_ws_server_registry_send_close_enqueue(FlatWsServerRegistry *r, uint64_t id,
                                               const void *d, unsigned long n,
                                               char *e, unsigned long ec) {
    return registry_send_enqueue_internal(r, id, FLAT_WS_SERVER_CLOSE, d, n, 1, e, ec);
}

int flat_ws_server_registry_send_flush(FlatWsServerRegistry *r, uint64_t id,
                                       int *out_pending, int *out_close_after_flush,
                                       char *e, unsigned long ec) {
    WsPeerRec *p;
    size_t budget = WS_OUT_FLUSH_BUDGET;
    int rc = 0;
    if (out_pending) *out_pending = 0;
    if (out_close_after_flush) *out_close_after_flush = 0;
    if (!r || !out_pending || !out_close_after_flush) return -1;
    flat_mutex_lock(&r->mutex);
    p = peer_acquire(r, id);
    flat_mutex_unlock(&r->mutex);
    if (!p) { regerr(e, ec, "unknown or closing peer"); return -1; }
    flat_mutex_lock(&p->send_mutex);
    while (p->send_head && budget) {
        WsOutFrame *node = p->send_head;
        size_t sent = 0;
        size_t remain = node->length - node->offset;
        if (remain > budget) remain = budget;
        rc = flat_ws_server_peer_send_bytes_nonblocking(p->value,
            node->data + node->offset, remain, &sent);
        if (rc == 1) { rc = 0; *out_pending = 1; break; }
        if (rc < 0) { regerr(e, ec, "WebSocket nonblocking write failed"); break; }
        node->offset += sent;
        budget -= sent;
        if (node->offset == node->length) {
            p->send_head = node->next;
            if (!p->send_head) p->send_tail = NULL;
            if (p->send_queued_frames) p->send_queued_frames--;
            if (p->send_queued_bytes >= node->length)
                p->send_queued_bytes -= node->length;
            else p->send_queued_bytes = 0;
            {
                size_t released_length = node->length;
                free(node->data);
                free(node);
                registry_outbound_release(r, released_length, 1);
            }
        }
    }
    if (rc == 0 && p->send_head) *out_pending = 1;
    if (rc == 0 && !p->send_head && p->close_after_flush)
        *out_close_after_flush = 1;
    flat_mutex_unlock(&p->send_mutex);
    release_op(r, &p->active);
    return rc < 0 ? -1 : (*out_pending ? 1 : 0);
}

int flat_ws_server_registry_receive(FlatWsServerRegistry*r,uint64_t id,long ms,unsigned long max,FlatWsServerMessage*out,char*e,unsigned long ec){WsPeerRec*p;int rc;if(!r)return -1;flat_mutex_lock(&r->mutex);p=peer_acquire(r,id);flat_mutex_unlock(&r->mutex);if(!p){regerr(e,ec,"unknown or closing peer");return -1;}flat_mutex_lock(&p->receive_mutex);rc=flat_ws_server_peer_receive_internal(p->value,ms,max,out,e,ec,&p->send_mutex);flat_mutex_unlock(&p->receive_mutex);release_op(r,&p->active);return rc;}
static void peer_send_queue_clear(FlatWsServerRegistry *r, WsPeerRec *p) {
    WsOutFrame *node;
    size_t released_bytes = 0, released_frames = 0;
    if (!p) return;
    while ((node = p->send_head) != NULL) {
        released_bytes += node->length;
        released_frames++;
        p->send_head = node->next;
        free(node->data);
        free(node);
    }
    p->send_tail = NULL;
    p->send_queued_bytes = 0;
    p->send_queued_frames = 0;
    registry_outbound_release(r, released_bytes, released_frames);
}

/* A closed peer record remains linked until registry_destroy(). Do not destroy
 * its send/receive mutexes here: final registry teardown owns that one-time
 * destruction for every record, including peers closed earlier by the caller. */
int flat_ws_server_registry_close_peer(FlatWsServerRegistry*r,uint64_t id){WsPeerRec*p;if(!r)return -1;flat_mutex_lock(&r->mutex);for(p=r->peers;p&&p->id!=id;p=p->next){}if(!p||p->closing){flat_mutex_unlock(&r->mutex);return -1;}p->closing=1;if(p->value!=(intptr_t)-1)flat_ws_server_peer_shutdown(p->value);while(p->active)flat_cond_wait(&r->cond,&r->mutex);{intptr_t fd=p->value;FlatWsServerUpgrade *upgrade=p->upgrade;FlatWsServerFrameReader *reader=p->frame_reader;p->upgrade=NULL;p->frame_reader=NULL;p->value=(intptr_t)-1;flat_mutex_unlock(&r->mutex);flat_mutex_lock(&p->send_mutex);peer_send_queue_clear(r, p);flat_mutex_unlock(&p->send_mutex);if(upgrade)flat_ws_server_upgrade_destroy(upgrade);if(reader)flat_ws_server_frame_reader_destroy(reader);flat_ws_server_peer_close(fd);/* Keep per-peer mutexes alive until registry_destroy(). Closed peer records remain in the registry, whose final teardown owns their one-time mutex destruction. */}return 0;}
int flat_ws_server_registry_close_listener(FlatWsServerRegistry*r,uint64_t id){WsListenerRec*p;if(!r)return -1;flat_mutex_lock(&r->mutex);for(p=r->listeners;p&&p->id!=id;p=p->next){}if(!p||p->closing){flat_mutex_unlock(&r->mutex);return -1;}p->closing=1;flat_ws_server_listener_shutdown(p->value);while(p->active)flat_cond_wait(&r->cond,&r->mutex);{FlatWsServerListener*value=p->value;p->value=NULL;flat_ws_server_listener_close(value);flat_mutex_unlock(&r->mutex);}return 0;}
int flat_ws_server_registry_listener_state(FlatWsServerRegistry *r, uint64_t id) {
    WsListenerRec *l;
    int state = 0;
    if (!r || !id) return 0;
    flat_mutex_lock(&r->mutex);
    for (l = r->listeners; l; l = l->next) {
        if (l->id == id) { state = !l->value ? 3 : (l->closing ? 2 : 1); break; }
    }
    flat_mutex_unlock(&r->mutex);
    return state;
}

int flat_ws_server_registry_listener_peers(FlatWsServerRegistry *r, uint64_t listener_id,
                                            uint64_t *ids, size_t capacity, size_t *out_count) {
    WsListenerRec *l; WsPeerRec *p; size_t count = 0;
    if (out_count) *out_count = 0;
    if (!r || !listener_id || !out_count || (capacity && !ids)) return -1;
    flat_mutex_lock(&r->mutex);
    for (l = r->listeners; l && l->id != listener_id; l = l->next) {}
    if (!l) { flat_mutex_unlock(&r->mutex); return -1; }
    for (p = r->peers; p; p = p->next) {
        if (p->listener_id != listener_id || p->closing || p->value == (intptr_t)-1) continue;
        if (count < capacity) ids[count] = p->id;
        count++;
    }
    *out_count = count;
    flat_mutex_unlock(&r->mutex);
    return count > capacity ? -2 : 0;
}

int flat_ws_server_registry_peer_state(FlatWsServerRegistry *r, uint64_t id) {
    WsPeerRec *p;
    int state = 0, closing = 0, closed = 0, upgrade_status = 0, close_after_flush = 0;
    if (!r || !id) return 0;
    flat_mutex_lock(&r->mutex);
    for (p = r->peers; p; p = p->next) if (p->id == id) break;
    if (p) { p->active++; closing = p->closing; closed = p->value == (intptr_t)-1; }
    flat_mutex_unlock(&r->mutex);
    if (!p) return 0;
    if (closed) state = 4;
    else if (closing) state = 3;
    else {
        flat_mutex_lock(&p->receive_mutex);
        upgrade_status = p->upgrade_status;
        flat_mutex_unlock(&p->receive_mutex);
        flat_mutex_lock(&p->send_mutex);
        close_after_flush = p->close_after_flush;
        flat_mutex_unlock(&p->send_mutex);
        if (close_after_flush) state = 3;
        else if (upgrade_status == 2) state = 2;
        else if (upgrade_status < 0) state = 5;
        else state = 1;
    }
    release_op(r, &p->active);
    return state;
}

int flat_ws_server_registry_destroy(FlatWsServerRegistry*r){WsListenerRec*l;WsPeerRec*p;if(!r)return -1;flat_mutex_lock(&r->mutex);r->closing=1;for(l=r->listeners;l;l=l->next){l->closing=1;if(l->value)flat_ws_server_listener_shutdown(l->value);}for(p=r->peers;p;p=p->next){p->closing=1;if(p->value!=(intptr_t)-1)flat_ws_server_peer_shutdown(p->value);}for(;;){unsigned busy=0;for(l=r->listeners;l;l=l->next)busy+=l->active;for(p=r->peers;p;p=p->next)busy+=p->active;if(!busy)break;flat_cond_wait(&r->cond,&r->mutex);}flat_mutex_unlock(&r->mutex);while((l=r->listeners)!=NULL){r->listeners=l->next;if(l->value)flat_ws_server_listener_close(l->value);free(l);}while((p=r->peers)!=NULL){r->peers=p->next;if(p->upgrade)flat_ws_server_upgrade_destroy(p->upgrade);if(p->frame_reader)flat_ws_server_frame_reader_destroy(p->frame_reader);if(p->value!=(intptr_t)-1)flat_ws_server_peer_close(p->value);peer_send_queue_clear(r, p);flat_mutex_destroy(&p->receive_mutex);flat_mutex_destroy(&p->send_mutex);free(p);}flat_cond_destroy(&r->cond);flat_mutex_destroy(&r->mutex);free(r);return 0;}
