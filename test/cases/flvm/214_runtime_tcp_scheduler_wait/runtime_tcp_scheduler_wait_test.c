#include "flat_runtime.h"
#include "flat_io_reactor.h"
#include <stdio.h>

int main(void) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    int rc = 1;
    if (!runtime) return 1;
    if (flat_runtime_test_tcp_wait_roundtrip(runtime, 77,
            FLAT_IO_EVENT_READ, FLAT_IO_EVENT_WRITE) == 0 &&
        flat_runtime_test_tcp_wait_roundtrip(runtime, 78,
            FLAT_IO_EVENT_WRITE, FLAT_IO_EVENT_READ) == 0) {
        rc = 0;
        puts("runtime-tcp-scheduler-wait-ok");
    }
    if (flat_runtime_destroy(runtime) != 0) rc = 1;
    return rc;
}
