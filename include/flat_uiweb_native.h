#ifndef FLAT_UIWEB_NATIVE_H
#define FLAT_UIWEB_NATIVE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*FlatUiWebNativeEventFn)(void *user, uint64_t window_id,
                                      const char *event_name,
                                      const char *payload_json);

typedef struct FlatUiWebNativeConfig {
    FlatUiWebNativeEventFn on_event;
    void *event_user;
} FlatUiWebNativeConfig;

/* Native backend contract. The disabled backend returns -1 from every
 * operation and never creates threads or GUI resources. */
int flat_uiweb_native_available(void);
const char *flat_uiweb_native_error(void);
int flat_uiweb_native_configure(const FlatUiWebNativeConfig *config);
int flat_uiweb_native_create(uint64_t *out_window_id);
int flat_uiweb_native_start(void);
int flat_uiweb_native_html(uint64_t window_id, const char *html);
int flat_uiweb_native_title(uint64_t window_id, const char *title);
int flat_uiweb_native_evaljs(uint64_t window_id, const char *javascript);
int flat_uiweb_native_close(uint64_t window_id);
int flat_uiweb_native_stop(void);
int flat_uiweb_native_wait(void);
int flat_uiweb_native_state(int *out_state);
void flat_uiweb_native_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
