#define _POSIX_C_SOURCE 200809L
#include "flat_ffi_callback_bridge.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct CallbackRequest {
    unsigned char *payload;
    size_t payload_size;
    unsigned char *result;
    size_t result_size;
    int done;
    int status;
    pthread_cond_t completed;
    struct CallbackRequest *next;
} CallbackRequest;

struct FlatFfiCallbackBridge {
    pthread_mutex_t mutex;
    pthread_cond_t idle;
    size_t active;
    size_t pump_active; /* handlers currently executing outside the mutex */
    CallbackRequest *head;
    CallbackRequest *tail;
    int closed;
};

FlatFfiCallbackBridge *flat_ffi_callback_bridge_create(void) {
    FlatFfiCallbackBridge *b = (FlatFfiCallbackBridge *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    if (pthread_mutex_init(&b->mutex, NULL) != 0) { free(b); return NULL; }
    if (pthread_cond_init(&b->idle, NULL) != 0) { pthread_mutex_destroy(&b->mutex); free(b); return NULL; }
    return b;
}

void flat_ffi_callback_bridge_destroy(FlatFfiCallbackBridge *b) {
    CallbackRequest *r, *next;
    if (!b) return;
    pthread_mutex_lock(&b->mutex);
    b->closed = 1;
    for (r = b->head; r; r = next) {
        next = r->next;
        r->status = -1;
        r->done = 1;
        pthread_cond_signal(&r->completed);
    }
    b->head = b->tail = NULL;
    while (b->active != 0 || b->pump_active != 0)
        pthread_cond_wait(&b->idle, &b->mutex);
    pthread_mutex_unlock(&b->mutex);
    pthread_cond_destroy(&b->idle);
    pthread_mutex_destroy(&b->mutex);
    free(b);
}

int flat_ffi_callback_bridge_invoke(FlatFfiCallbackBridge *b,
                                    const void *payload, size_t payload_size,
                                    void *result, size_t result_size) {
    CallbackRequest r;
    int status;
    if (!b || (payload_size && !payload) || (result_size && !result)) return -1;
    memset(&r, 0, sizeof(r));
    if (payload_size) {
        r.payload = (unsigned char *)malloc(payload_size);
        if (!r.payload) return -1;
        memcpy(r.payload, payload, payload_size);
    }
    if (result_size) {
        r.result = (unsigned char *)calloc(1, result_size);
        if (!r.result) { free(r.payload); return -1; }
    }
    r.payload_size = payload_size;
    r.result_size = result_size;
    if (pthread_cond_init(&r.completed, NULL) != 0) {
        free(r.payload); free(r.result); return -1;
    }
    pthread_mutex_lock(&b->mutex);
    if (b->closed) {
        pthread_mutex_unlock(&b->mutex);
        pthread_cond_destroy(&r.completed); free(r.payload); free(r.result); return -1;
    }
    b->active++;
    if (b->tail) b->tail->next = &r; else b->head = &r;
    b->tail = &r;
    while (!r.done) pthread_cond_wait(&r.completed, &b->mutex);
    status = r.status;
    if (status == 0 && result_size) memcpy(result, r.result, result_size);
    if (b->active) b->active--;
    if (b->active == 0) pthread_cond_broadcast(&b->idle);
    pthread_mutex_unlock(&b->mutex);
    pthread_cond_destroy(&r.completed);
    free(r.payload); free(r.result);
    return status;
}

int flat_ffi_callback_bridge_pump(FlatFfiCallbackBridge *b,
                                  FlatFfiCallbackBridgeHandler handler,
                                  void *user) {
    CallbackRequest *r;
    int status;
    if (!b || !handler) return -1;
    pthread_mutex_lock(&b->mutex);
    r = b->head;
    if (!r) { int closed = b->closed; pthread_mutex_unlock(&b->mutex); return closed ? -1 : 0; }
    b->head = r->next;
    if (!b->head) b->tail = NULL;
    /* Keep the bridge alive while the handler runs without the mutex.
     * destroy() closes admission and waits for this count to reach zero. */
    b->pump_active++;
    pthread_mutex_unlock(&b->mutex);

    status = handler(user, r->payload, r->payload_size, r->result, r->result_size);
    pthread_mutex_lock(&b->mutex);
    r->status = status;
    r->done = 1;
    pthread_cond_signal(&r->completed);
    if (b->pump_active) b->pump_active--;
    if (b->pump_active == 0 && b->active == 0)
        pthread_cond_broadcast(&b->idle);
    pthread_mutex_unlock(&b->mutex);
    return 1;
}
