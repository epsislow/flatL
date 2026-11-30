#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_udp.h"
#include "flat_udp_transport.h"
#include "flat_value.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>

static void pause_ms(long ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L; nanosleep(&ts, NULL);
#endif
}
static int wait_pending(FlatRuntime *rt, uint64_t sub, int wanted) {
    int i; for (i = 0; i < 400; ++i) { if (flat_runtime_event_pending(rt, sub) >= wanted) return 0; pause_ms(5); } return -1;
}
int main(void) {
    FlatRuntime *rt = NULL; FlatUdpDescriptor sender = FLAT_UDP_INVALID_DESCRIPTOR;
    FlatTcpAddress bind_address, sender_address, destination;
    uint64_t socket_id = 0, source_id = 0, sub = 0, checked_source = 0; uint16_t port = 0, checked_port = 0;
    FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL;
    FlatValue event, value, filler; const unsigned char payload[] = {'u', 0, 'd', 'p', 0xff};
    size_t length = 0; const uint8_t *bytes; int rc = 1;
    memset(&event, 0, sizeof event); memset(&value, 0, sizeof value); memset(&filler, 0, sizeof filler);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "runtime udp pending alloc faults failed line %d: %s\n", __LINE__, #x); goto done; } } while (0)
    rt = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(rt && coll && pool);
    CHECK(flat_runtime_udp_bind(rt, "127.0.0.1", 0, &socket_id, &source_id, &port) == 0 && socket_id && source_id && port);
    CHECK(flat_runtime_udp_source(rt, socket_id, &checked_source) == 0 && checked_source == source_id);
    CHECK(flat_runtime_udp_bound_port(rt, socket_id, &checked_port) == 0 && checked_port == port);
    CHECK(flat_runtime_event_subscribe(rt, source_id, "socket", "receive", &sub) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", 0, &bind_address) == 0);
    CHECK(flat_udp_socket_bind(&bind_address, &sender, &sender_address) == 0);
    CHECK(flat_tcp_address_parse("127.0.0.1", port, &destination) == 0);
    CHECK(flat_udp_socket_send_to(sender, &destination, payload, sizeof payload) == (long)sizeof payload);
    CHECK(wait_pending(rt, sub, 1) == 0);
    CHECK(flat_runtime_event_next(rt, sub, coll, pool, NULL, &event) == 1 && event.tag == VAL_OBJECT);
    CHECK(flat_obj_get(coll, event.u.coll_id, "transport", &value) == 0 && flat_value_str_equal_cstr(&value, pool, "udp", 3));
    CHECK(flat_obj_get(coll, event.u.coll_id, "remotePort", &value) == 0 && value.tag == VAL_NUMBER && (uint16_t)flat_number_as_f64(&value) == sender_address.port);
    CHECK(flat_obj_get(coll, event.u.coll_id, "localPort", &value) == 0 && value.tag == VAL_NUMBER && (uint16_t)flat_number_as_f64(&value) == port);
    CHECK(flat_obj_get(coll, event.u.coll_id, "remoteAddress", &value) == 0 && flat_value_str_equal_cstr(&value, pool, "127.0.0.1", 9));
    CHECK(flat_obj_get(coll, event.u.coll_id, "localAddress", &value) == 0 && flat_value_str_equal_cstr(&value, pool, "127.0.0.1", 9));
    CHECK(flat_obj_get(coll, event.u.coll_id, "data", &value) == 0 && value.tag == VAL_STR_REF);
    bytes = flat_pool_read(pool, value.u.ref_id, &length);
    CHECK(bytes && length == sizeof payload && memcmp(bytes, payload, length) == 0);
    flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);

    /* A WAIT-policy full queue exercises pending-buffer allocation failure.
     * The first datagram is already consumed by recvfrom when retention fails;
     * a subsequent datagram must still be retained and delivered after drain. */
    CHECK(flat_value_set_str_inline(&filler, "filler", 6) == 0);
    { unsigned i; for (i = 0; i < FLAT_RUNTIME_EVENT_QUEUE_MAX; ++i)
        CHECK(flat_runtime_event_publish(rt, source_id, "socket", "receive", &filler, coll, pool, NULL) == 1); }
    {
      const unsigned char retry_payload[] = {0x31, 0x00, 0xf2, 0x7a};
      flat_runtime_udp_test_fail_alloc(rt, 4);
      CHECK(flat_udp_socket_send_to(sender, &destination, payload, sizeof payload) == (long)sizeof payload);
      pause_ms(100); /* The pending-buffer allocation fails once. */
      CHECK(flat_udp_socket_send_to(sender, &destination, retry_payload, sizeof retry_payload) == (long)sizeof retry_payload);
      pause_ms(100); /* The next datagram is retained while the event queue is full. */
      { unsigned i; for (i = 0; i < FLAT_RUNTIME_EVENT_QUEUE_MAX; ++i) {
          CHECK(flat_runtime_event_next(rt, sub, coll, pool, NULL, &event) == 1);
          flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
      }}
      CHECK(wait_pending(rt, sub, 1) == 0);
      CHECK(flat_runtime_event_next(rt, sub, coll, pool, NULL, &event) == 1 && event.tag == VAL_OBJECT);
      CHECK(flat_obj_get(coll, event.u.coll_id, "data", &value) == 0 && value.tag == VAL_STR_REF);
      bytes = flat_pool_read(pool, value.u.ref_id, &length);
      CHECK(bytes && length == sizeof retry_payload && memcmp(bytes, retry_payload, length) == 0);
      flat_value_release(coll, pool, &event); memset(&event, 0, sizeof event);
    }
    /* Force native WOULD_BLOCK to exercise bounded FIFO outbound queuing. */
    flat_runtime_udp_test_force_would_block(rt, 1);
    { unsigned i; unsigned char out = 0;
      for (i = 0; i < 128; ++i) { out = (unsigned char)i;
        CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1", sender_address.port, &out, 1) == 0);
      }
      out = 0xee;
      CHECK(flat_runtime_udp_send_to(rt, socket_id, "127.0.0.1", sender_address.port, &out, 1) == 1);
    }
    flat_runtime_udp_test_force_would_block(rt, 0);
    { unsigned i; unsigned char received[8]; FlatTcpAddress remote; long n;
      for (i = 0; i < 128; ++i) {
        int tries; n = FLAT_UDP_IO_WOULD_BLOCK;
        for (tries = 0; tries < 400 && n == FLAT_UDP_IO_WOULD_BLOCK; ++tries) {
          n = flat_udp_socket_receive_from(sender, received, sizeof received, &remote);
          if (n == FLAT_UDP_IO_WOULD_BLOCK) pause_ms(2);
        }
        CHECK(n == 1 && received[0] == (unsigned char)i);
      }
    }
    /* Hostnames resolve off the VM and I/O threads. */
    { const unsigned char dns_payload[] = {0xd1, 0x00, 0xfe};
      unsigned char received[8]; FlatTcpAddress remote; long n = FLAT_UDP_IO_WOULD_BLOCK; int tries;
      CHECK(flat_runtime_udp_send_to(rt, socket_id, "localhost", sender_address.port,
                                     dns_payload, sizeof dns_payload) == 0);
      for (tries = 0; tries < 600 && n == FLAT_UDP_IO_WOULD_BLOCK; ++tries) {
        n = flat_udp_socket_receive_from(sender, received, sizeof received, &remote);
        if (n == FLAT_UDP_IO_WOULD_BLOCK) pause_ms(5);
      }
      CHECK(n == (long)sizeof dns_payload && memcmp(received, dns_payload, sizeof dns_payload) == 0);
    }
    CHECK(flat_runtime_udp_state(rt, socket_id) == 1);
    CHECK(flat_runtime_udp_close(rt, socket_id) == 0);
    CHECK(flat_runtime_udp_state(rt, socket_id) == 0);
    CHECK(flat_runtime_event_unsubscribe(rt, sub) == 0);
    sub = 0;
    rc = 0;
done:
    if (event.tag) flat_value_release(coll, pool, &event);
    if (sender != FLAT_UDP_INVALID_DESCRIPTOR) flat_udp_socket_close(sender);
    if (rt) { if (sub) (void)flat_runtime_event_unsubscribe(rt, sub); if (flat_runtime_destroy(rt) != 0) { fprintf(stderr, "runtime destroy failed\n"); rc = 1; } }
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    if (rc == 0) puts("runtime-udp-pending-alloc-faults-ok");
    return rc;
}
