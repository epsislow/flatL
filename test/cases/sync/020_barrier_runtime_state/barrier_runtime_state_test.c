#include "flat_runtime_barrier.h"
#include <stdio.h>

#define CHECK(x,n) do { if (!(x)) { fprintf(stderr, "barrier runtime case %d failed\n", (n)); return 1; } } while (0)

int main(void) {
    uint64_t ids[] = {11, 12, 13}, generation = 99;
    FlatRuntimeBarrier *b;
    /* 1: valid fixed cohort and initial generation identity. */
    b = flat_runtime_barrier_create(7, ids, 3, 100);
    CHECK(b != NULL && flat_runtime_barrier_id(b) == 7, 1);
    CHECK(flat_runtime_barrier_generation(b) == 0 &&
          flat_runtime_barrier_generation_vertex(b) == 100, 1);
    /* 2: cohort membership is explicit. */
    CHECK(flat_runtime_barrier_is_participant(b, 11) &&
          !flat_runtime_barrier_is_participant(b, 99), 2);
    CHECK(flat_runtime_barrier_arrive(b, 99, 101, &generation) == -2, 2);
    /* 3: first two participants wait; duplicate arrival remains waiting. */
    CHECK(flat_runtime_barrier_arrive(b, 11, 0, &generation) == FLAT_RUNTIME_BARRIER_WAITING && generation == 0, 3);
    CHECK(flat_runtime_barrier_arrive(b, 11, 0, &generation) == FLAT_RUNTIME_BARRIER_WAITING, 3);
    CHECK(flat_runtime_barrier_arrive(b, 12, 0, &generation) == FLAT_RUNTIME_BARRIER_WAITING, 3);
    /* 4: final arrival completes and advances to a distinct generation vertex. */
    CHECK(flat_runtime_barrier_arrive(b, 13, 101, &generation) == FLAT_RUNTIME_BARRIER_ARRIVED && generation == 0, 4);
    CHECK(flat_runtime_barrier_generation(b) == 1 &&
          flat_runtime_barrier_generation_vertex(b) == 101, 4);
    /* 5: prior waiters consume the completed generation exactly once. */
    CHECK(flat_runtime_barrier_arrive(b, 11, 0, &generation) == FLAT_RUNTIME_BARRIER_ARRIVED && generation == 0, 5);
    CHECK(flat_runtime_barrier_arrive(b, 12, 0, &generation) == FLAT_RUNTIME_BARRIER_ARRIVED && generation == 0, 5);
    CHECK(flat_runtime_barrier_arrive(b, 13, 102, &generation) == FLAT_RUNTIME_BARRIER_WAITING && generation == 1, 5);
    /* 6: second generation completes; prior final participant can re-enter. */
    CHECK(flat_runtime_barrier_arrive(b, 11, 0, &generation) == FLAT_RUNTIME_BARRIER_WAITING, 6);
    CHECK(flat_runtime_barrier_arrive(b, 12, 102, &generation) == FLAT_RUNTIME_BARRIER_ARRIVED && generation == 1, 6);
    CHECK(flat_runtime_barrier_generation(b) == 2, 6);
    /* 7: an active participant's terminal event permanently breaks the barrier. */
    CHECK(flat_runtime_barrier_break_for_task(b, 13) == 0, 7);
    CHECK(flat_runtime_barrier_state(b) == FLAT_RUNTIME_BARRIER_BROKEN, 7);
    /* 8: already-completed generation results survive a later BROKEN event. */
    CHECK(flat_runtime_barrier_arrive(b, 11, 0, &generation) == FLAT_RUNTIME_BARRIER_ARRIVED && generation == 1, 8);
    CHECK(flat_runtime_barrier_arrive(b, 13, 0, &generation) == FLAT_RUNTIME_BARRIER_ARRIVED && generation == 1, 8);
    CHECK(flat_runtime_barrier_arrive(b, 11, 0, &generation) == FLAT_RUNTIME_BARRIER_BROKEN_RESULT, 8);
    CHECK(flat_runtime_barrier_arrive(b, 12, 0, &generation) == FLAT_RUNTIME_BARRIER_BROKEN_RESULT, 8);
    /* 9: broken is permanent; duplicate cohort and invalid identities rejected. */
    CHECK(flat_runtime_barrier_break_for_task(b, 99) == -2, 9);
    flat_runtime_barrier_break(b);
    CHECK(flat_runtime_barrier_state(b) == FLAT_RUNTIME_BARRIER_BROKEN, 9);
    flat_runtime_barrier_destroy(b);
    { uint64_t duplicate[] = {1, 1};
      CHECK(flat_runtime_barrier_create(8, duplicate, 2, 200) == NULL, 8); }
    CHECK(flat_runtime_barrier_create(8, ids, 3, 0) == NULL, 8);
    puts("barrier-runtime-state-ok cases=9 generations=reusable broken=permanent");
    return 0;
}
