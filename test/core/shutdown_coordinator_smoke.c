#include "flat_shutdown_coordinator.h"
#include <assert.h>
typedef struct Probe {
    int drain_requested;
    int cancel_requested;
    int polls;
    int pending;
} Probe;
static int drain(void *p) { ((Probe *)p)->drain_requested++; return 0; }
static int cancel(void *p) { Probe *x = (Probe *)p; x->cancel_requested++; x->pending = 0; return 0; }
static int poll(void *p) {
    Probe *x = (Probe *)p;
    x->polls++;
    if (x->pending) { x->pending--; return 1; }
    return 0;
}
int main(void) {
    FlatShutdownCoordinator *c = flat_shutdown_coordinator_create();
    Probe transport = {0, 0, 0, 2}, consumer = {0, 0, 0, 0};
    FlatShutdownParticipantOps ops = {NULL, poll, drain, cancel};
    assert(c);
    assert(flat_shutdown_coordinator_register(c, "transport", 20, &ops, &transport) == 0);
    assert(flat_shutdown_coordinator_register(c, "consumers", 10, &ops, &consumer) == 0);
    assert(flat_shutdown_coordinator_register(c, "consumers", 10, &ops, &consumer) != 0);

    assert(flat_shutdown_coordinator_begin(c, FLAT_SHUTDOWN_COORDINATOR_DRAIN) == 0);
    assert(flat_shutdown_coordinator_mode(c) == FLAT_SHUTDOWN_COORDINATOR_DRAIN);
    assert(transport.drain_requested == 1 && consumer.drain_requested == 1);
    assert(transport.cancel_requested == 0 && consumer.cancel_requested == 0);
    assert(flat_shutdown_coordinator_register(c, "late", 30, &ops, &consumer) != 0);
    assert(!flat_shutdown_coordinator_complete(c));
    assert(flat_shutdown_coordinator_poll(c) == 1);

    /* Escalation invokes the force hook for every participant: a completed
     * DRAIN hook does not imply that force-close is unnecessary. */
    assert(flat_shutdown_coordinator_begin(c, FLAT_SHUTDOWN_COORDINATOR_CANCEL) == 0);
    assert(flat_shutdown_coordinator_mode(c) == FLAT_SHUTDOWN_COORDINATOR_CANCEL);
    assert(transport.cancel_requested == 1 && consumer.cancel_requested == 1);
    assert(flat_shutdown_coordinator_poll(c) == 0);
    assert(flat_shutdown_coordinator_complete(c));
    assert(flat_shutdown_coordinator_begin(c, FLAT_SHUTDOWN_COORDINATOR_DRAIN) != 0);
    assert(flat_shutdown_coordinator_error_count(c) == 0);
    flat_shutdown_coordinator_destroy(c);
    return 0;
}
