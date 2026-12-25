#include "flat_runtime.h"
#include "flat_task.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>

struct Probe { FlatRuntime *runtime; atomic_int done; int rc; };
static void *schedule_main(void *opaque) {
    struct Probe *p = (struct Probe *)opaque;
    p->rc = flat_runtime_schedule(p->runtime, 100, 0, NULL);
    atomic_store(&p->done, 1);
    return NULL;
}
static void pause_ms(long ms) {
    struct timespec ts; ts.tv_sec = ms / 1000; ts.tv_nsec = (ms % 1000) * 1000000L;
    (void)nanosleep(&ts, NULL);
}
int main(void) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    struct Probe p; pthread_t thread; uint64_t lease = 0;
    if (!runtime || flat_runtime_activity_acquire(runtime, &lease) != 0 ||
        lease == 0 || flat_runtime_activity_pending(runtime) != 1) return 1;
    p.runtime = runtime; p.rc = -99; atomic_init(&p.done, 0);
    if (pthread_create(&thread, NULL, schedule_main, &p) != 0) return 2;
    pause_ms(40);
    if (atomic_load(&p.done)) return 3;
    if (flat_runtime_activity_release(runtime, lease) != 0 ||
        flat_runtime_activity_pending(runtime) != 0 ||
        flat_runtime_activity_release(runtime, lease) == 0) return 4;
    if (pthread_join(thread, NULL) != 0 || p.rc != 0 || !atomic_load(&p.done)) return 5;
    if (flat_runtime_destroy(runtime) != 0) return 6;
    puts("runtime-activity-lease-ok idle-wait=woken release=once scheduler=returned");
    return 0;
}
