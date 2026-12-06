#include "flat_uiweb_native.h"

#include <stdio.h>
#include <string.h>

int main(void) {
    FlatUiWebNativeConfig config;
    uint64_t window_id = 99;
    int state = 99;
    memset(&config, 0, sizeof config);

    if (flat_uiweb_native_available() != 0) return 1;
    if (!flat_uiweb_native_error() ||
        strstr(flat_uiweb_native_error(), "not enabled") == NULL) return 2;
    if (flat_uiweb_native_configure(&config) == 0) return 3;
    if (flat_uiweb_native_create(&window_id) == 0 || window_id != 0) return 4;
    if (flat_uiweb_native_start() == 0) return 5;
    if (flat_uiweb_native_html(1, "<h1>x</h1>") == 0) return 6;
    if (flat_uiweb_native_title(1, "x") == 0) return 7;
    if (flat_uiweb_native_evaljs(1, "void 0") == 0) return 8;
    if (flat_uiweb_native_close(1) == 0) return 9;
    if (flat_uiweb_native_stop() == 0) return 10;
    if (flat_uiweb_native_wait() == 0) return 11;
    if (flat_uiweb_native_state(&state) == 0 || state != -1) return 12;
    flat_uiweb_native_shutdown();
    puts("uiweb-native-backend-contract-ok disabled=clean");
    return 0;
}
