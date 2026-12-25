#ifndef FLAT_SHUTDOWN_COORDINATOR_H
#define FLAT_SHUTDOWN_COORDINATOR_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct FlatShutdownCoordinator FlatShutdownCoordinator;
typedef enum FlatShutdownCoordinatorMode {
    FLAT_SHUTDOWN_COORDINATOR_DRAIN = 1,
    FLAT_SHUTDOWN_COORDINATOR_CANCEL = 2
} FlatShutdownCoordinatorMode;
typedef struct FlatShutdownParticipantOps {
    /* Legacy forced-stop fallback used only for CANCEL. */
    int (*request_stop)(void *context);
    int (*poll)(void *context); /* 0 complete, 1 pending, negative error */
    /* DRAIN stops admission and lets accepted work finish. */
    int (*request_drain)(void *context);
    /* CANCEL escalates an earlier DRAIN and must unblock pending work. */
    int (*request_cancel)(void *context);
} FlatShutdownParticipantOps;
FlatShutdownCoordinator *flat_shutdown_coordinator_create(void);
void flat_shutdown_coordinator_destroy(FlatShutdownCoordinator *coordinator);
int flat_shutdown_coordinator_register(FlatShutdownCoordinator *, const char *, unsigned,
        const FlatShutdownParticipantOps *, void *);
/* Remove a participant before shutdown begins, or after it is confirmed complete.
 * The context remains caller-owned; unregister never frees it. */
int flat_shutdown_coordinator_unregister(FlatShutdownCoordinator *, const char *, void *);
int flat_shutdown_coordinator_begin(FlatShutdownCoordinator *, FlatShutdownCoordinatorMode);
int flat_shutdown_coordinator_poll(FlatShutdownCoordinator *);
int flat_shutdown_coordinator_complete(const FlatShutdownCoordinator *);
FlatShutdownCoordinatorMode flat_shutdown_coordinator_mode(const FlatShutdownCoordinator *);
size_t flat_shutdown_coordinator_error_count(const FlatShutdownCoordinator *);
#ifdef __cplusplus
}
#endif
#endif
