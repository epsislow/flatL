#include "flat_math_gpu_runtime.h"

#include <stdio.h>
#include <string.h>

int main(void) {
    unsigned int cycle;
    FlatMathGpuDeviceInfo info;
    char error[256];
    for (cycle = 0; cycle < 8; ++cycle) {
        FlatMathGpuRuntime *runtime = NULL;
        FlatMathGpuStatus status = flat_math_gpu_runtime_create(&runtime, &info,
                                                                 error, (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_OK || runtime == NULL) {
            fprintf(stderr, "runtime create failed: status=%d error=%s\n", (int)status, error);
            return 1;
        }
        if (info.device_name[0] == '\0' || (info.queue_flags & 0x2u) == 0u) {
            fprintf(stderr, "runtime returned invalid compute device information\n");
            flat_math_gpu_runtime_destroy(runtime);
            return 2;
        }
        if (info.shader_float64 > 1u || info.shader_int16 > 1u ||
            info.shader_int64 > 1u ||
            flat_math_gpu_runtime_supports_float64(runtime) != (int)info.shader_float64 ||
            flat_math_gpu_runtime_supports_int16(runtime) != (int)info.shader_int16 ||
            flat_math_gpu_runtime_supports_int64(runtime) != (int)info.shader_int64) {
            fprintf(stderr, "runtime returned inconsistent shader capability information\n");
            flat_math_gpu_runtime_destroy(runtime);
            return 3;
        }
        flat_math_gpu_runtime_destroy(runtime);
    }
    printf("runtime_cycles: %u\n", cycle);
    printf("result: MATH_GPU_RUNTIME_CONTEXT_PASS\n");
    return 0;
}
