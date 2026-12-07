#define _POSIX_C_SOURCE 200809L
#include "flat_http_transport.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int cancel_on_second_poll(void *user) {
    unsigned *polls = (unsigned *)user;
    ++*polls;
    return *polls >= 2;
}

int main(int argc, char **argv) {
    FlatHttpRequest req = {0};
    FlatHttpResponse resp;
    unsigned polls = 0;
    int rc;
    if (argc != 2) return 2;
    req.method = "GET";
    req.url = argv[1];
    req.timeout_ms = 4000;
    req.max_body_bytes = 1024 * 1024;
    req.is_cancelled = cancel_on_second_poll;
    req.cancel_user = &polls;
    rc = flat_http_perform(&req, &resp);
    assert(rc != 0);
    assert(resp.error_code == 42); /* CURLE_ABORTED_BY_CALLBACK */
    assert(strstr(resp.error, "cancelled") != NULL);
    assert(polls >= 2);
    flat_http_response_free(&resp);
    puts("http transport cancellation ok");
    return 0;
}
