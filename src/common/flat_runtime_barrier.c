#include "flat_runtime_barrier.h"

#include <stdlib.h>
#include <string.h>

#define FLAT_BARRIER_MAX_PARTICIPANTS 4096u

typedef struct FlatRuntimeBarrierParticipant {
    uint64_t task_id;
    uint64_t arrived_generation;
    int has_arrived;
} FlatRuntimeBarrierParticipant;

struct FlatRuntimeBarrier {
    uint64_t id;
    uint64_t generation;
    uint64_t generation_vertex_id;
    size_t participant_count;
    size_t arrived_count;
    FlatRuntimeBarrierState state;
    FlatRuntimeBarrierParticipant *participants;
};

static size_t barrier_find_participant(const FlatRuntimeBarrier *b, uint64_t id) {
    size_t i;
    if (!b || !id) return SIZE_MAX;
    for (i = 0; i < b->participant_count; ++i)
        if (b->participants[i].task_id == id) return i;
    return SIZE_MAX;
}

FlatRuntimeBarrier *flat_runtime_barrier_create(uint64_t id,
                                                 const uint64_t *ids,
                                                 size_t count,
                                                 uint64_t vertex_id) {
    FlatRuntimeBarrier *b;
    size_t i, j;
    if (!id || !ids || !count || count > FLAT_BARRIER_MAX_PARTICIPANTS || !vertex_id ||
        count > SIZE_MAX / sizeof(*b->participants)) return NULL;
    for (i = 0; i < count; ++i) {
        if (!ids[i]) return NULL;
        for (j = 0; j < i; ++j) if (ids[j] == ids[i]) return NULL;
    }
    b = (FlatRuntimeBarrier *)calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->participants = (FlatRuntimeBarrierParticipant *)calloc(count, sizeof(*b->participants));
    if (!b->participants) { free(b); return NULL; }
    b->id = id;
    b->generation = 0;
    b->generation_vertex_id = vertex_id;
    b->participant_count = count;
    for (i = 0; i < count; ++i) b->participants[i].task_id = ids[i];
    return b;
}

void flat_runtime_barrier_destroy(FlatRuntimeBarrier *b) {
    if (!b) return;
    free(b->participants);
    free(b);
}

uint64_t flat_runtime_barrier_id(const FlatRuntimeBarrier *b) { return b ? b->id : 0; }
uint64_t flat_runtime_barrier_generation(const FlatRuntimeBarrier *b) { return b ? b->generation : 0; }
uint64_t flat_runtime_barrier_generation_vertex(const FlatRuntimeBarrier *b) { return b ? b->generation_vertex_id : 0; }
FlatRuntimeBarrierState flat_runtime_barrier_state(const FlatRuntimeBarrier *b) {
    return b ? b->state : FLAT_RUNTIME_BARRIER_BROKEN;
}
int flat_runtime_barrier_is_participant(const FlatRuntimeBarrier *b, uint64_t id) {
    return barrier_find_participant(b, id) != SIZE_MAX;
}
size_t flat_runtime_barrier_participant_count(const FlatRuntimeBarrier *b) {
    return b ? b->participant_count : 0;
}
uint64_t flat_runtime_barrier_participant_id(const FlatRuntimeBarrier *b, size_t index) {
    return b && index < b->participant_count ? b->participants[index].task_id : 0;
}
int flat_runtime_barrier_participant_arrived(const FlatRuntimeBarrier *b, uint64_t id) {
    size_t index = barrier_find_participant(b, id);
    return index != SIZE_MAX && b->participants[index].has_arrived &&
           b->participants[index].arrived_generation == b->generation;
}

int flat_runtime_barrier_arrive(FlatRuntimeBarrier *b, uint64_t task_id,
                                uint64_t next_vertex_id, uint64_t *out_generation) {
    size_t index;
    FlatRuntimeBarrierParticipant *p;
    uint64_t completed_generation;
    if (!b || !task_id || !out_generation) return -1;
    index = barrier_find_participant(b, task_id);
    if (index == SIZE_MAX) return -2;
    p = &b->participants[index];
    /* A generation that completed before the barrier broke remains a
     * successful rendezvous for its parked participants. Consume that
     * completion before applying BROKEN to subsequent generations. */
    if (p->has_arrived && p->arrived_generation < b->generation) {
        *out_generation = p->arrived_generation;
        p->has_arrived = 0;
        return FLAT_RUNTIME_BARRIER_ARRIVED;
    }
    if (b->state == FLAT_RUNTIME_BARRIER_BROKEN) return FLAT_RUNTIME_BARRIER_BROKEN_RESULT;
    if (p->has_arrived) {
        if (p->arrived_generation == b->generation) {
            *out_generation = b->generation;
            return FLAT_RUNTIME_BARRIER_WAITING;
        }
        return -3;
    }
    p->has_arrived = 1;
    p->arrived_generation = b->generation;
    b->arrived_count++;
    *out_generation = b->generation;
    if (b->arrived_count < b->participant_count) return FLAT_RUNTIME_BARRIER_WAITING;
    if (!next_vertex_id || next_vertex_id == b->generation_vertex_id ||
        b->generation == UINT64_MAX) {
        /* Roll back the final arrival so the caller can retry after obtaining
         * a fresh generation identity. */
        p->has_arrived = 0;
        b->arrived_count--;
        return -4;
    }
    completed_generation = b->generation;
    /* The final participant returns directly from this call; it must not
     * consume the just-completed generation again on its next brWait. */
    p->has_arrived = 0;
    b->generation++;
    b->generation_vertex_id = next_vertex_id;
    b->arrived_count = 0;
    *out_generation = completed_generation;
    return FLAT_RUNTIME_BARRIER_ARRIVED;
}

int flat_runtime_barrier_break_for_task(FlatRuntimeBarrier *b, uint64_t task_id) {
    if (!b || !task_id) return -1;
    if (barrier_find_participant(b, task_id) == SIZE_MAX) return -2;
    b->state = FLAT_RUNTIME_BARRIER_BROKEN;
    return 0;
}

void flat_runtime_barrier_break(FlatRuntimeBarrier *b) {
    if (b) b->state = FLAT_RUNTIME_BARRIER_BROKEN;
}
