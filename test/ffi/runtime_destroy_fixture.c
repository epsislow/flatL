#define _POSIX_C_SOURCE 200809L
#include <time.h>

typedef int (*FlatFfiTestCallback)(int, int);

void flat_ffi_fixture_invoke_callback_later(void *callback_pointer) {
    struct timespec delay;
    FlatFfiTestCallback callback = (FlatFfiTestCallback)callback_pointer;
    delay.tv_sec = 0;
    delay.tv_nsec = 150L * 1000L * 1000L;
    while (nanosleep(&delay, &delay) != 0) { }
    (void)callback(19, 23);
}
