#include "dblm_get_runtime_callback_common.h"
int get_runtime_callback_noop(const void *, size_t, void *);
int get_runtime_callback_init(const void *, size_t, void *);
int get_runtime_callback_view(const void *, size_t, void *);
int get_runtime_callback_decode(const void *, size_t, void *);
int get_runtime_callback_full(const void *, size_t, void *);
int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s noop|init|view|decode|full\n", argv[0]); return 2; }
    if (strcmp(argv[1], "noop") == 0) return get_runtime_run("NOOP", get_runtime_callback_noop);
    if (strcmp(argv[1], "init") == 0) return get_runtime_run("INIT", get_runtime_callback_init);
    if (strcmp(argv[1], "view") == 0) return get_runtime_run("VIEW", get_runtime_callback_view);
    if (strcmp(argv[1], "decode") == 0) return get_runtime_run("DECODE", get_runtime_callback_decode);
    if (strcmp(argv[1], "full") == 0) return get_runtime_run("FULL", get_runtime_callback_full);
    fprintf(stderr, "unknown callback strategy: %s\n", argv[1]); return 2;
}
