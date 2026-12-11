#ifndef FLAT_HTTP_TRANSPORT_H
#define FLAT_HTTP_TRANSPORT_H
#include <stddef.h>
#include <stdint.h>

#define FLAT_HTTP_STATUS_CHAIN_MAX 64u
#define FLAT_HTTP_DEFAULT_MAX_REDIRECTS 10L

typedef int (*FlatHttpCancelCheck)(void *user);

typedef struct {
    const char *method;
    const char *url;
    const char *body;
    size_t body_len;
    const char *const *headers; /* "Name: value" lines */
    size_t header_count;
    long timeout_ms;
    size_t max_body_bytes;
    /* -1 = unlimited, 0 = do not follow, >=1 = max hops. Default at create: 10. */
    long max_redirects;
    /* Optional cooperative cancellation check, polled by the transport. */
    FlatHttpCancelCheck is_cancelled;
    void *cancel_user;
} FlatHttpRequest;

typedef struct {
    long status;
    char *body;
    size_t body_len;
    char **headers; /* received header lines, repeated headers preserved */
    size_t header_count;
    int error_code;
    char error[256];
    long status_chain[FLAT_HTTP_STATUS_CHAIN_MAX];
    size_t status_chain_count;
    int redirect_limit_hit; /* 1 when stopped because max_redirects was exceeded */
    int external_error; /* provider-level transport failure eligible for panicExt* */
} FlatHttpResponse;

/* Initialize process-wide transport state before starting worker threads.
 * Native libcurl builds perform curl_global_init here; WASM builds return success. */
int flat_http_prepare(void);

/* Transport errors do not turn HTTP 4xx/5xx into failures.
 * redirect_limit_hit may be set with a partial status_chain; caller may panic. */
int flat_http_perform(const FlatHttpRequest *req, FlatHttpResponse *out);
void flat_http_response_free(FlatHttpResponse *out);

#ifdef __EMSCRIPTEN__
typedef struct {
    uint64_t requests, succeeded, failed, active;
    uint64_t status_2xx, status_3xx, status_4xx, status_5xx;
    uint64_t request_bytes, response_bytes;
    int64_t last_status;
    int last_error_code;
} FlatHttpWasmStats;
void flat_http_wasm_get_stats(FlatHttpWasmStats *out_stats);
void flat_http_wasm_stats_set_enabled(int enabled);
/* Abort all browser Fetch requests owned by the active FLEditor runtime. */
void flat_http_wasm_cancel_all(void);
#endif
#endif
