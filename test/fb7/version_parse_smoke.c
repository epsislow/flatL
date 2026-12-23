#include "fb_version.h"

#include <assert.h>

int main(void) {
    int version = 0;
    assert(flat_fb_version_parse(NULL, &version) == 0 && version == 7);
    assert(flat_fb_version_parse("6", &version) == 0 && version == 6);
    assert(flat_fb_version_parse("7", &version) == 0 && version == 7);
    assert(flat_fb_version_parse("", &version) == -1);
    assert(flat_fb_version_parse("06", &version) == -1);
    assert(flat_fb_version_parse(" 6", &version) == -1);
    assert(flat_fb_version_parse("8", &version) == -1);
    assert(flat_fb_version_parse("6x", &version) == -1);
    assert(flat_fb_version_parse("6", NULL) == -1);
    return 0;
}
