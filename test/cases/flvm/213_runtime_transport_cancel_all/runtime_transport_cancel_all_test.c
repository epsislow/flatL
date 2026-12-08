#include "flat_runtime.h"
#include "flat_runtime_tcp.h"
#include "flat_runtime_udp.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

static int policy_releases;
static void *clone_policy(const void *policy) { void *copy = malloc(1); if (copy && policy) *(char *)copy = *(const char *)policy; return copy; }
static void release_policy(void *policy) { policy_releases++; free(policy); }

int main(void) {
    FlatRuntime *rt = flat_runtime_create(NULL);
    uint64_t listener = 0, policy_listener = 0, udp = 0, source = 0;
    uint16_t port = 0;
    int failed = 0;
    if (!rt) return 1;
    { int rc = flat_runtime_tcp_listen(rt, "127.0.0.1", 0, 8, &listener, &source, &port);
      if (rc != 0 || !listener || !source || !port) { fprintf(stderr, "tcp listen rc=%d id=%llu src=%llu port=%u\\n", rc, (unsigned long long)listener, (unsigned long long)source, port); failed = 1; } }
    { void *policy = malloc(1);
      int rc = policy ? flat_runtime_tcp_listen_with_policy(rt, "127.0.0.1", 0, 8,
                         policy, clone_policy, release_policy, &policy_listener, &source, &port) : -1;
      if (rc != 0 || !policy_listener || !port) {
          fprintf(stderr, "tcp policy listen rc=%d id=%llu port=%u\n", rc,
                  (unsigned long long)policy_listener, port);
          free(policy); failed = 1;
      } }
    { int rc = flat_runtime_udp_bind(rt, "127.0.0.1", 0, &udp, &source, &port);
      if (rc != 0 || !udp || !source || !port) { fprintf(stderr, "udp bind rc=%d id=%llu src=%llu port=%u\\n", rc, (unsigned long long)udp, (unsigned long long)source, port); failed = 1; } }
    if (!failed) { int rc = flat_runtime_tcp_stop(rt, policy_listener);
        if (rc != 0 || policy_releases != 1) {
            fprintf(stderr, "policy stop rc=%d releases=%d\n", rc, policy_releases); failed = 1;
        } }
    if (!failed) { int rc = flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_CANCEL);
        if (rc != 0) { fprintf(stderr, "shutdown rc=%d\\n", rc); failed = 1; } }
    if (!failed) { int state = flat_runtime_tcp_listener_state(rt, listener);
        if (state != 2) { fprintf(stderr, "tcp state=%d\\n", state); failed = 1; } }
    if (!failed) { int state = flat_runtime_udp_state(rt, udp);
        if (state != 0) { fprintf(stderr, "udp state=%d\\n", state); failed = 1; } }
    if (flat_runtime_destroy(rt) != 0) failed = 1;
    if (failed) {
        fprintf(stderr, "runtime-transport-cancel-all-failed\n");
        return 1;
    }
    puts("runtime-transport-cancel-all-ok");
    return 0;
}
