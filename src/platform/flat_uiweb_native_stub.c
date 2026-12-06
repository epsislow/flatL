#include "flat_uiweb_native.h"

#ifndef FLAT_UIWEB_WINDOWS_BACKEND

int flat_uiweb_native_available(void) { return 0; }
const char *flat_uiweb_native_error(void) {
    return "native UIWeb backend is not enabled in this build";
}
int flat_uiweb_native_configure(const FlatUiWebNativeConfig *config) {
    (void)config;
    return -1;
}
int flat_uiweb_native_create(uint64_t *out_window_id) {
    if (out_window_id) *out_window_id = 0;
    return -1;
}
int flat_uiweb_native_start(void) { return -1; }
int flat_uiweb_native_html(uint64_t window_id, const char *html) {
    (void)window_id; (void)html; return -1;
}
int flat_uiweb_native_title(uint64_t window_id, const char *title) {
    (void)window_id; (void)title; return -1;
}
int flat_uiweb_native_evaljs(uint64_t window_id, const char *javascript) {
    (void)window_id; (void)javascript; return -1;
}
int flat_uiweb_native_close(uint64_t window_id) { (void)window_id; return -1; }
int flat_uiweb_native_stop(void) { return -1; }
int flat_uiweb_native_wait(void) { return -1; }
int flat_uiweb_native_state(int *out_state) {
    if (out_state) *out_state = -1;
    return -1;
}
void flat_uiweb_native_shutdown(void) {}

#endif
