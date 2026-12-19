/*
 * Stage1069 manager lifecycle smoke test.
 * Link this test with the normal DBMAR runtime objects and Connector/C.
 * It deliberately uses invalid IDs, so no MariaDB server is required.
 */
#include "flat_dbmar_manager.h"
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

#define THREADS 8
#define ITERATIONS 2000

typedef struct WorkerArgs {
    FlatDbmarManager *manager;
    unsigned int seed;
} WorkerArgs;

static void *invalid_handle_worker(void *opaque) {
    WorkerArgs *args = (WorkerArgs *)opaque;
    unsigned int i;
    char error[64];
    for (i = 0; i < ITERATIONS; ++i) {
        uint64_t id = ((uint64_t)(args->seed + i + 1u) << 8) | 1u;
        if (flat_dbmar_manager_close(args->manager, id, error, sizeof(error)) == 0) {
            return (void *)(uintptr_t)1;
        }
    }
    return NULL;
}

int main(void) {
    FlatDbmarManager first, second;
    pthread_t threads[THREADS];
    WorkerArgs args[THREADS];
    unsigned int i;
    char error[64];

    assert(flat_dbmar_manager_init(&first) == 0);
    assert(flat_dbmar_manager_init(&second) == 0);

    /* A handle from one manager must not be accepted by another. */
    assert(flat_dbmar_manager_close(&first, UINT64_C(0x101), error, sizeof(error)) != 0);
    assert(flat_dbmar_manager_close(&second, UINT64_C(0x101), error, sizeof(error)) != 0);
    assert(flat_dbmar_manager_exec(&first, UINT64_C(0x101), "SELECT 1", error, sizeof(error)) != 0);
    assert(flat_dbmar_manager_exec(&second, UINT64_C(0x101), "SELECT 1", error, sizeof(error)) != 0);

    for (i = 0; i < THREADS; ++i) {
        args[i].manager = (i & 1u) ? &first : &second;
        args[i].seed = i * ITERATIONS;
        assert(pthread_create(&threads[i], NULL, invalid_handle_worker, &args[i]) == 0);
    }
    for (i = 0; i < THREADS; ++i) {
        void *result = NULL;
        assert(pthread_join(threads[i], &result) == 0);
        assert(result == NULL);
    }

    flat_dbmar_manager_destroy(&first);
    flat_dbmar_manager_destroy(&second);
    puts("dbmar manager lifecycle smoke: OK");
    return 0;
}
