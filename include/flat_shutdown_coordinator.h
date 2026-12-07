#ifndef FLAT_SHUTDOWN_COORDINATOR_H
#define FLAT_SHUTDOWN_COORDINATOR_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct FlatShutdownCoordinator FlatShutdownCoordinator;
typedef struct FlatShutdownParticipantOps {
    int (*request_stop)(void *context); /* 0 accepted, nonzero error */
    int (*poll)(void *context);         /* 0 complete, 1 pending, negative error */
} FlatShutdownParticipantOps;
FlatShutdownCoordinator *flat_shutdown_coordinator_create(void);
void flat_shutdown_coordinator_destroy(FlatShutdownCoordinator *coordinator);
int flat_shutdown_coordinator_register(FlatShutdownCoordinator *, const char *, unsigned,
        const FlatShutdownParticipantOps *, void *);
int flat_shutdown_coordinator_begin(FlatShutdownCoordinator *);
int flat_shutdown_coordinator_poll(FlatShutdownCoordinator *);
int flat_shutdown_coordinator_complete(const FlatShutdownCoordinator *);
size_t flat_shutdown_coordinator_error_count(const FlatShutdownCoordinator *);
#ifdef __cplusplus
}
#endif
#endif
