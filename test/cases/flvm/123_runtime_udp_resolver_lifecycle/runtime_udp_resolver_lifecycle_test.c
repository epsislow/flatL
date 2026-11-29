#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_udp.h"
#include <stdio.h>
static void pause_ms(unsigned ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (long)(ms % 1000) * 1000000L; nanosleep(&ts, NULL);
#endif
}
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp resolver failed line %d: %s\n", __LINE__, #x); goto fail; } } while (0)
int main(void) {
    FlatRuntime *rt = NULL; uint64_t id = 0, source = 0; uint16_t port = 0;
    unsigned char payload = 0x5a; int i;
    rt = flat_runtime_create(NULL); CHECK(rt != NULL);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &id, &source, &port) == 0);
    flat_runtime_udp_test_resolver_hold(rt, 1);
    for (i = 0; i < 2; ++i) CHECK(flat_runtime_udp_send_to(rt, id, "localhost", 9, &payload, 1) == 0);
    CHECK(flat_runtime_udp_test_resolver_wait_active(rt, 2, 3000) == 0);
    for (i = 0; i < 32; ++i) CHECK(flat_runtime_udp_send_to(rt, id, "localhost", 9, &payload, 1) == 0);
    CHECK(flat_runtime_udp_test_resolver_queued(rt) == 32);
    CHECK(flat_runtime_udp_send_to(rt, id, "localhost", 9, &payload, 1) == 1);
    CHECK(flat_runtime_udp_close(rt, id) == 0);
    flat_runtime_udp_test_resolver_hold(rt, 0);
    for (i = 0; i < 3000 && flat_runtime_udp_test_resolver_queued(rt) != 0; ++i) pause_ms(1);
    CHECK(flat_runtime_udp_test_resolver_queued(rt) == 0);
    CHECK(flat_runtime_udp_test_resolver_wait_active(rt, 0, 3000) == 0);
    CHECK(flat_runtime_destroy(rt) == 0); rt = NULL;
    /* Teardown must wake held workers and discard their queued jobs. */
    rt = flat_runtime_create(NULL); CHECK(rt != NULL);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &id, &source, &port) == 0);
    flat_runtime_udp_test_resolver_hold(rt, 1);
    for (i = 0; i < 2; ++i) CHECK(flat_runtime_udp_send_to(rt, id, "localhost", 9, &payload, 1) == 0);
    CHECK(flat_runtime_udp_test_resolver_wait_active(rt, 2, 3000) == 0);
    CHECK(flat_runtime_destroy(rt) == 0); rt = NULL;
    puts("runtime-udp-resolver-lifecycle-ok"); return 0;
fail:
    if (rt) (void)flat_runtime_destroy(rt);
    return 1;
}
