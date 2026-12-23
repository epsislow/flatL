#include "fb_version.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int flat_fb_version_parse(const char *value, int *out_version) {
    if (!out_version) return -1;
    if (!value) {
        *out_version = 7;
        return 0;
    }
    if (strcmp(value, "6") == 0) {
        *out_version = 6;
        return 0;
    }
    if (strcmp(value, "7") == 0) {
        *out_version = 7;
        return 0;
    }
    return -1;
}

int flat_fb_version_from_env(int *out_version, char *err, size_t err_size) {
    const char *value = getenv("FLAT_FB_VERSION");
    if (flat_fb_version_parse(value, out_version) == 0) return 0;
    if (err && err_size) {
        snprintf(err, err_size,
                 "invalid FLAT_FB_VERSION='%s' (expected 6 or 7)",
                 value ? value : "");
    }
    return -1;
}
