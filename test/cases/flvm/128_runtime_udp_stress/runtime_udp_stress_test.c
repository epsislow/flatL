#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_udp.h"
#include <stdio.h>
#include <string.h>

#define SOCKETS 8
#define CHURN 96

static void pause_ms(unsigned ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp stress failed line %d: %s\n", __LINE__, #x); goto fail; } } while (0)

int main(void) {
    FlatRuntime *rt = NULL;
    uint64_t ids[SOCKETS] = {0}, sources[SOCKETS] = {0};
    uint64_t closes[SOCKETS] = {0}, errors[SOCKETS] = {0};
    uint64_t last_id = 0, last_source = 0;
    uint16_t ports[SOCKETS] = {0}, churn_port = 0;
    unsigned char payload[32];
    int i, rc = 1;

    memset(payload, 0, sizeof payload);
    for (i = 0; i < (int)sizeof payload; ++i) payload[i] = (unsigned char)(i * 17);
    rt = flat_runtime_create(NULL);
    CHECK(rt != NULL);

    /* Repeatedly allocate and close sockets. Handles and event sources must
       remain unique and every close must release the descriptor cleanly. */
    for (i = 0; i < CHURN; ++i) {
        uint64_t id = 0, source = 0;
        CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &id, &source, &churn_port) == 0);
        CHECK(id != 0 && source != 0 && churn_port != 0);
        CHECK(id > last_id && source > last_source);
        CHECK(flat_runtime_udp_state(rt, id) == 1);
        CHECK(flat_runtime_udp_close(rt, id) == 0);
        CHECK(flat_runtime_udp_state(rt, id) == 0);
        last_id = id;
        last_source = source;
    }

    /* Eight sockets queue hostname sends while both resolver workers are
       deliberately held. Close half of them while jobs are active/queued. */
    for (i = 0; i < SOCKETS; ++i) {
        CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &ids[i], &sources[i], &ports[i]) == 0);
        CHECK(flat_runtime_event_subscribe(rt, sources[i], "socket", "close", &closes[i]) == 0);
        CHECK(flat_runtime_event_subscribe(rt, sources[i], "socket", "error", &errors[i]) == 0);
    }
    flat_runtime_udp_test_resolver_hold(rt, 1);
    for (i = 0; i < SOCKETS; ++i)
        CHECK(flat_runtime_udp_send_to(rt, ids[i], "localhost", (uint16_t)(19000 + i), payload, sizeof payload) == 0);
    CHECK(flat_runtime_udp_test_resolver_wait_active(rt, 2, 3000) == 0);
    for (i = 0; i < SOCKETS / 2; ++i) {
        CHECK(flat_runtime_udp_close(rt, ids[i]) == 0);
        ids[i] = 0;
    }
    flat_runtime_udp_test_resolver_hold(rt, 0);
    for (i = 0; i < 5000 &&
         (flat_runtime_udp_test_resolver_queued(rt) != 0 ||
          flat_runtime_udp_test_resolver_wait_active(rt, 0, 1) != 0); ++i)
        pause_ms(1);
    CHECK(flat_runtime_udp_test_resolver_queued(rt) == 0);
    CHECK(flat_runtime_udp_test_resolver_wait_active(rt, 0, 3000) == 0);

    /* Closed sockets receive exactly one close and no late resolver error. */
    for (i = 0; i < SOCKETS / 2; ++i) {
        CHECK(flat_runtime_event_pending(rt, closes[i]) == 1);
        CHECK(flat_runtime_event_pending(rt, errors[i]) == 0);
    }
    pause_ms(100);
    for (i = 0; i < SOCKETS / 2; ++i) {
        CHECK(flat_runtime_event_pending(rt, closes[i]) == 1);
        CHECK(flat_runtime_event_pending(rt, errors[i]) == 0);
    }

    /* Remaining sockets are still independently usable and closable. */
    for (i = SOCKETS / 2; i < SOCKETS; ++i) {
        CHECK(flat_runtime_udp_state(rt, ids[i]) == 1);
        CHECK(flat_runtime_udp_close(rt, ids[i]) == 0);
        ids[i] = 0;
        CHECK(flat_runtime_event_pending(rt, closes[i]) == 1);
    }

    for (i = 0; i < SOCKETS; ++i) {
        if (closes[i]) CHECK(flat_runtime_event_unsubscribe(rt, closes[i]) == 0);
        if (errors[i]) CHECK(flat_runtime_event_unsubscribe(rt, errors[i]) == 0);
    }
    CHECK(flat_runtime_destroy(rt) == 0);
    rt = NULL;
    puts("runtime-udp-stress-ok");
    return 0;

fail:
    if (rt) {
        flat_runtime_udp_test_resolver_hold(rt, 0);
        for (i = 0; i < SOCKETS; ++i) {
            if (ids[i]) (void)flat_runtime_udp_close(rt, ids[i]);
            if (closes[i]) (void)flat_runtime_event_unsubscribe(rt, closes[i]);
            if (errors[i]) (void)flat_runtime_event_unsubscribe(rt, errors[i]);
        }
        (void)flat_runtime_destroy(rt);
    }
    return rc;
}
