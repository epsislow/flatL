#ifndef FLAT_FB_VERSION_H
#define FLAT_FB_VERSION_H

#include <stddef.h>

/* Parse FLAT_FB_VERSION. Unset selects FB7; use 6 for legacy FB6 emission. */
int flat_fb_version_parse(const char *value, int *out_version);
int flat_fb_version_from_env(int *out_version, char *err, size_t err_size);

#endif
