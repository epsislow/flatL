#include "flat_shutdown_coordinator.h"
#include <stdlib.h>
#include <string.h>

typedef struct Participant {
    char *name;
    unsigned phase;
    FlatShutdownParticipantOps ops;
    void *ctx;
    int state; /* 0 not requested, 1 pending, 2 complete, 3 failed */
    struct Participant *next;
} Participant;

struct FlatShutdownCoordinator {
    Participant *head;
    FlatShutdownCoordinatorMode mode;
    int begun;
    size_t errors;
};

FlatShutdownCoordinator *flat_shutdown_coordinator_create(void) {
    return (FlatShutdownCoordinator *)calloc(1, sizeof(FlatShutdownCoordinator));
}

void flat_shutdown_coordinator_destroy(FlatShutdownCoordinator *c) {
    Participant *p, *n;
    if (!c) return;
    for (p = c->head; p; p = n) {
        n = p->next;
        free(p->name);
        free(p);
    }
    free(c);
}

int flat_shutdown_coordinator_register(FlatShutdownCoordinator *c, const char *name,
        unsigned phase, const FlatShutdownParticipantOps *ops, void *ctx) {
    Participant *p, **tail;
    if (!c || !name || !*name || !ops || !ops->poll ||
        (!ops->request_stop && !ops->request_drain && !ops->request_cancel) || c->begun)
        return -1;
    for (p = c->head; p; p = p->next) if (!strcmp(p->name, name)) return -1;
    p = (Participant *)calloc(1, sizeof(*p));
    if (!p) return -1;
    p->name = (char *)malloc(strlen(name) + 1);
    if (!p->name) { free(p); return -1; }
    strcpy(p->name, name);
    p->phase = phase;
    p->ops = *ops;
    p->ctx = ctx;
    tail = &c->head;
    while (*tail) tail = &(*tail)->next;
    *tail = p;
    return 0;
}

int flat_shutdown_coordinator_unregister(FlatShutdownCoordinator *c, const char *name, void *ctx) {
    Participant **link, *p;
    if (!c || !name || !*name) return -1;
    for (link = &c->head; (p = *link) != NULL; link = &p->next) {
        if (strcmp(p->name, name) != 0) continue;
        if (p->ctx != ctx) return -1;
        /* Once shutdown starts, a pending or failed participant is still a
         * live shutdown obligation. Its owner must not disappear before the
         * coordinator has observed successful quiescence. */
        if (c->begun && p->state != 2) return -1;
        *link = p->next;
        free(p->name);
        free(p);
        return 0;
    }
    return -1;
}

static int participant_request(Participant *p, FlatShutdownCoordinatorMode mode) {
    int (*fn)(void *) = NULL;
    if (mode == FLAT_SHUTDOWN_COORDINATOR_DRAIN) {
        /* A legacy force-stop callback must never run during graceful drain. */
        fn = p->ops.request_drain;
    } else if (mode == FLAT_SHUTDOWN_COORDINATOR_CANCEL) {
        fn = p->ops.request_cancel;
        if (!fn) fn = p->ops.request_stop;
    }
    if (!fn) return 0;
    return fn(p->ctx);
}

static void coordinator_request_phase(FlatShutdownCoordinator *c,
        FlatShutdownCoordinatorMode mode, unsigned phase, int escalation) {
    Participant *p;
    for (p = c->head; p; p = p->next) {
        if (p->phase != phase) continue;
        if (escalation) {
            /* CANCEL is a new force-stop request for every participant.
             * A graceful callback may have reported its drain hook complete
             * while resources still exist that the forced hook must close. */
        } else if (p->state != 0) continue;
        if (participant_request(p, mode) == 0) p->state = 1;
        else { p->state = 3; c->errors++; }
    }
}

int flat_shutdown_coordinator_begin(FlatShutdownCoordinator *c,
        FlatShutdownCoordinatorMode mode) {
    Participant *p;
    unsigned phase, max = 0;
    int escalation;
    if (!c || (mode != FLAT_SHUTDOWN_COORDINATOR_DRAIN &&
               mode != FLAT_SHUTDOWN_COORDINATOR_CANCEL)) return -1;
    if (c->begun && c->mode == mode) return 0;
    if (c->begun && c->mode == FLAT_SHUTDOWN_COORDINATOR_CANCEL) return -1;
    escalation = c->begun && c->mode == FLAT_SHUTDOWN_COORDINATOR_DRAIN &&
                 mode == FLAT_SHUTDOWN_COORDINATOR_CANCEL;
    if (c->begun && !escalation) return -1;
    c->begun = 1;
    c->mode = mode;
    for (p = c->head; p; p = p->next) if (p->phase > max) max = p->phase;
    for (phase = 0; phase <= max; ++phase)
        coordinator_request_phase(c, mode, phase, escalation);
    return 0;
}

int flat_shutdown_coordinator_poll(FlatShutdownCoordinator *c) {
    Participant *p;
    int pending = 0, failed = 0;
    if (!c) return -1;
    if (!c->begun) return 1;
    for (p = c->head; p; p = p->next) {
        if (p->state == 3) { failed = 1; continue; }
        if (p->state != 1) continue;
        {
            int rc = p->ops.poll(p->ctx);
            if (rc == 0) p->state = 2;
            else if (rc < 0) { p->state = 3; c->errors++; failed = 1; }
            else pending = 1;
        }
    }
    /* A failed participant is not quiescent. Keep the runtime from publishing
     * STOPPED or destroying resources whose shutdown could not be confirmed. */
    return failed ? -1 : pending;
}

int flat_shutdown_coordinator_complete(const FlatShutdownCoordinator *c) {
    const Participant *p;
    if (!c || !c->begun) return 0;
    for (p = c->head; p; p = p->next) if (p->state != 2) return 0;
    return 1;
}

FlatShutdownCoordinatorMode flat_shutdown_coordinator_mode(const FlatShutdownCoordinator *c) {
    return c ? c->mode : (FlatShutdownCoordinatorMode)0;
}

size_t flat_shutdown_coordinator_error_count(const FlatShutdownCoordinator *c) {
    return c ? c->errors : 0;
}
