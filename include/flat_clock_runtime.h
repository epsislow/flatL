#ifndef FLAT_CLOCK_RUNTIME_H
#define FLAT_CLOCK_RUNTIME_H

#include <stdint.h>

#define FLAT_CLOCK_INITIAL_STOPWATCH_CAPACITY 16u
#define FLAT_CLOCK_INITIAL_LAP_CAPACITY 16u

typedef struct {
    int live;
    int running;
    double accumulated_ms;
    double started_ms;
    double last_lap_ms;
    uint32_t lap_count;
    uint32_t lap_capacity;
    double *laps; /* cumulative elapsed time at each lap */
} FlatClockStopwatch;

typedef struct FlatClockRuntime {
    FlatClockStopwatch *sw; /* slot zero is reserved; IDs are slot indexes */
    uint32_t sw_capacity;
} FlatClockRuntime;

void flat_clock_runtime_destroy(FlatClockRuntime *rt);
int flat_clock_stopwatch_live(const FlatClockRuntime *rt, uint32_t id);

#endif
