#define _POSIX_C_SOURCE 200809L
#include "flat_ffi_callback_bridge.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

struct FlatFfiCallbackRequest {
    unsigned char *payload;
    size_t payload_size;
    unsigned char *result;
    size_t result_size;
    int done;
    int claimed;
    int status;
    pthread_cond_t completed;
    struct FlatFfiCallbackRequest *next;
};
typedef FlatFfiCallbackRequest CallbackRequest;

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

int flat_ffi_callback_bridge_take(FlatFfiCallbackBridge *b,
                                  FlatFfiCallbackRequest **out_request) {
    CallbackRequest *r;
    if (out_request) *out_request = NULL;
    if (!b || !out_request) return -1;
    pthread_mutex_lock(&b->mutex);
    r = b->head;
    if (!r) {
        int closed = b->closed;
        pthread_mutex_unlock(&b->mutex);
        return closed ? -1 : 0;
    }
    b->head = r->next;
    if (!b->head) b->tail = NULL;
    r->next = NULL;
    r->claimed = 1;
    b->pump_active++;
    *out_request = r;
    pthread_mutex_unlock(&b->mutex);
    return 1;
}

const void *flat_ffi_callback_request_payload(const FlatFfiCallbackRequest *r,
                                               size_t *out_size) {
    if (out_size) *out_size = r ? r->payload_size : 0;
    return r ? r->payload : NULL;
}

size_t flat_ffi_callback_request_result_size(const FlatFfiCallbackRequest *r) {
    return r ? r->result_size : 0;
}

int flat_ffi_callback_bridge_complete(FlatFfiCallbackBridge *b,
                                      FlatFfiCallbackRequest *r,
                                      int status, const void *result,
                                      size_t result_size) {
    if (!b || !r || result_size != r->result_size ||
        (result_size && !result)) return -1;
    pthread_mutex_lock(&b->mutex);
    if (!r->claimed || r->done || b->pump_active == 0) {
        pthread_mutex_unlock(&b->mutex);
        return -1;
    }
    if (status == 0 && result_size) memcpy(r->result, result, result_size);
    r->status = status;
    r->done = 1;
    pthread_cond_signal(&r->completed);
    b->pump_active--;
    if (b->pump_active == 0 && b->active == 0)
        pthread_cond_broadcast(&b->idle);
    pthread_mutex_unlock(&b->mutex);
    return 0;
}

int flat_ffi_callback_bridge_pump(FlatFfiCallbackBridge *b,
                                  FlatFfiCallbackBridgeHandler handler,
                                  void *user) {
    FlatFfiCallbackRequest *r = NULL;
    size_t payload_size, result_size;
    const void *payload;
    void *result;
    int status, rc;
    if (!b || !handler) return -1;
    rc = flat_ffi_callback_bridge_take(b, &r);
    if (rc <= 0) return rc;
    payload = flat_ffi_callback_request_payload(r, &payload_size);
    result_size = flat_ffi_callback_request_result_size(r);
    /* The request's result storage is intentionally opaque. Use a temporary
     * result buffer, then complete it through the public split-phase API. */
    result = result_size ? calloc(1, result_size) : NULL;
    if (result_size && !result) status = -1;
    else status = handler(user, payload, payload_size, result, result_size);
    rc = flat_ffi_callback_bridge_complete(b, r, status, result, result_size);
    free(result);
    return rc == 0 ? 1 : -1;
}
