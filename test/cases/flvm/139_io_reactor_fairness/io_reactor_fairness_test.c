#include "flat_io_reactor.h"
#include <stdio.h>
#include <stdint.h>
#ifdef _WIN32
int main(void) { puts("io-reactor-fairness-ok (Windows scenario deferred)"); return 0; }
#else
#include <sys/socket.h>
#include <unistd.h>
#include <string.h>

#define SOCKET_COUNT 130
#define BATCH_CAPACITY 64

int main(void) {
    FlatIoReactor *reactor = flat_io_reactor_create();
    int pairs[SOCKET_COUNT][2];
    unsigned char seen[SOCKET_COUNT];
    FlatIoEvent events[BATCH_CAPACITY];
    char byte = 'x';
    int i, batch, total = 0;

    memset(seen, 0, sizeof seen);
    if (!reactor) return 2;
    for (i = 0; i < SOCKET_COUNT; ++i) {
        pairs[i][0] = pairs[i][1] = -1;
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, pairs[i]) != 0) return 3;
        if (flat_io_reactor_add(reactor, pairs[i][0], FLAT_IO_EVENT_READ,
                                (uint64_t)(i + 1)) != 0) return 4;
        if (write(pairs[i][1], &byte, 1) != 1) return 5;
    }

    /* Every descriptor remains readable. Three bounded waits must cover all
     * 130 registrations rather than repeatedly returning the first 64. */
    for (batch = 0; batch < 3; ++batch) {
        int count = flat_io_reactor_wait(reactor, events, BATCH_CAPACITY, 1000);
        if (count != BATCH_CAPACITY) return 10 + batch;
        for (i = 0; i < count; ++i) {
            uint64_t token = events[i].token;
            if (token == 0 || token > SOCKET_COUNT) return 20;
            if (!(events[i].events & FLAT_IO_EVENT_READ)) return 21;
            if (!seen[token - 1]) {
                seen[token - 1] = 1;
                total++;
            }
        }
    }
    if (total != SOCKET_COUNT) {
        fprintf(stderr, "only %d/%d descriptors observed in three batches\n",
                total, SOCKET_COUNT);
        return 22;
    }

    for (i = 0; i < SOCKET_COUNT; ++i) {
        if (read(pairs[i][0], &byte, 1) != 1) return 30;
        if (flat_io_reactor_remove(reactor, pairs[i][0]) != 0) return 31;
        close(pairs[i][0]);
        close(pairs[i][1]);
    }
    if (flat_io_reactor_destroy(reactor) != 0) return 32;
    puts("io-reactor-fairness-ok");
    return 0;
}
#endif
