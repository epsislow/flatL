#ifndef FLAT_RUNTIME_BARRIER_H
#define FLAT_RUNTIME_BARRIER_H

#include <stddef.h>
#include <stdint.h>

typedef struct FlatRuntimeBarrier FlatRuntimeBarrier;

typedef enum FlatRuntimeBarrierState {
    FLAT_RUNTIME_BARRIER_ACTIVE = 0,
    FLAT_RUNTIME_BARRIER_BROKEN = 1
} FlatRuntimeBarrierState;

typedef enum FlatRuntimeBarrierArriveResult {
    FLAT_RUNTIME_BARRIER_ARRIVED = 0,
    FLAT_RUNTIME_BARRIER_WAITING = 1,
    FLAT_RUNTIME_BARRIER_BROKEN_RESULT = 2
} FlatRuntimeBarrierArriveResult;

/* The caller owns synchronization around this object. Participant IDs are
 * copied and fixed for the lifetime of the barrier. generation_vertex_id must
 * be globally unique among live wait-graph vertices. */
FlatRuntimeBarrier *flat_runtime_barrier_create(uint64_t id,
                                                 const uint64_t *participant_ids,
                                                 size_t participant_count,
                                                 uint64_t generation_vertex_id);
void flat_runtime_barrier_destroy(FlatRuntimeBarrier *barrier);
uint64_t flat_runtime_barrier_id(const FlatRuntimeBarrier *barrier);
uint64_t flat_runtime_barrier_generation(const FlatRuntimeBarrier *barrier);
uint64_t flat_runtime_barrier_generation_vertex(const FlatRuntimeBarrier *barrier);
FlatRuntimeBarrierState flat_runtime_barrier_state(const FlatRuntimeBarrier *barrier);
int flat_runtime_barrier_is_participant(const FlatRuntimeBarrier *barrier, uint64_t task_id);
size_t flat_runtime_barrier_participant_count(const FlatRuntimeBarrier *barrier);
uint64_t flat_runtime_barrier_participant_id(const FlatRuntimeBarrier *barrier, size_t index);
int flat_runtime_barrier_participant_arrived(const FlatRuntimeBarrier *barrier, uint64_t task_id);
/* Returns ARRIVED for the final participant, WAITING for a participant that
 * has arrived but whose generation is incomplete, and BROKEN_RESULT after a
 * permanent break. A participant retrying after generation advance consumes
 * its prior arrival and receives ARRIVED exactly once. */
int flat_runtime_barrier_arrive(FlatRuntimeBarrier *barrier, uint64_t task_id,
                                uint64_t next_generation_vertex_id,
                                uint64_t *out_generation);
/* A participant becoming terminal before the current generation completes
 * permanently breaks the barrier. Non-participants are rejected. */
int flat_runtime_barrier_break_for_task(FlatRuntimeBarrier *barrier, uint64_t task_id);
void flat_runtime_barrier_break(FlatRuntimeBarrier *barrier);

#endif
