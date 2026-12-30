#include "flat_math_gpu_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    unsigned int cycle;
    char error[256];
    FlatMathGpuDeviceInfo info;

    for (cycle = 0; cycle < 4; ++cycle) {
        FlatMathGpuRuntime *runtime = NULL;
        FlatMathGpuBuffer *buffer = NULL;
        uint32_t input[32];
        uint32_t output[32];
        uint32_t i;
        FlatMathGpuStatus status;

        status = flat_math_gpu_runtime_create(&runtime, &info, error, (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_OK || !runtime) {
            fprintf(stderr, "runtime create failed: status=%d error=%s\n", (int)status, error);
            return 1;
        }

        status = flat_math_gpu_buffer_create(runtime, 0, FLAT_MATH_GPU_BUFFER_STORAGE,
                                             &buffer, error, (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_ERROR_ARGUMENT || buffer != NULL) {
            fprintf(stderr, "zero-sized buffer was not rejected: status=%d\n", (int)status);
            flat_math_gpu_runtime_destroy(runtime);
            return 2;
        }

        status = flat_math_gpu_buffer_create(runtime, sizeof(input),
            FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
            FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &buffer, error, (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_OK || !buffer) {
            fprintf(stderr, "buffer create failed: status=%d error=%s\n", (int)status, error);
            flat_math_gpu_runtime_destroy(runtime);
            return 3;
        }
        for (i = 0; i < 32; ++i) input[i] = 0x13570000u + (cycle * 32u) + i;
        memset(output, 0, sizeof(output));

        status = flat_math_gpu_buffer_write(buffer, 0, input, sizeof(input), error, (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_OK) {
            fprintf(stderr, "buffer write failed: status=%d error=%s\n", (int)status, error);
            flat_math_gpu_buffer_destroy(buffer);
            flat_math_gpu_runtime_destroy(runtime);
            return 4;
        }
        status = flat_math_gpu_buffer_read(buffer, 0, output, sizeof(output), error, (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_OK || memcmp(input, output, sizeof(input)) != 0) {
            fprintf(stderr, "buffer read/roundtrip failed: status=%d error=%s\n", (int)status, error);
            flat_math_gpu_buffer_destroy(buffer);
            flat_math_gpu_runtime_destroy(runtime);
            return 5;
        }
        status = flat_math_gpu_buffer_read(buffer, sizeof(input) - 1u, output, sizeof(uint32_t),
                                           error, (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_ERROR_ARGUMENT) {
            fprintf(stderr, "out-of-range buffer read was not rejected: status=%d\n", (int)status);
            flat_math_gpu_buffer_destroy(buffer);
            flat_math_gpu_runtime_destroy(runtime);
            return 6;
        }
        status = flat_math_gpu_buffer_write(buffer, sizeof(input), NULL, 0,
                                            error, (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_OK) {
            fprintf(stderr, "zero-byte write failed: status=%d error=%s\n", (int)status, error);
            flat_math_gpu_buffer_destroy(buffer);
            flat_math_gpu_runtime_destroy(runtime);
            return 7;
        }
        flat_math_gpu_buffer_destroy(buffer);
        flat_math_gpu_runtime_destroy(runtime);
    }

    /* Runtime teardown also owns and releases any buffers not explicitly freed. */
    {
        FlatMathGpuRuntime *runtime = NULL;
        FlatMathGpuBuffer *buffer = NULL;
        FlatMathGpuStatus status = flat_math_gpu_runtime_create(&runtime, &info, error,
                                                                 (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_OK || !runtime) return 8;
        status = flat_math_gpu_buffer_create(runtime, 64, FLAT_MATH_GPU_BUFFER_STORAGE,
                                             &buffer, error, (uint32_t)sizeof(error));
        if (status != FLAT_MATH_GPU_OK || !buffer) {
            fprintf(stderr, "cleanup buffer create failed: status=%d error=%s\n", (int)status, error);
            flat_math_gpu_runtime_destroy(runtime);
            return 9;
        }
        flat_math_gpu_runtime_destroy(runtime);
    }

    printf("buffer_roundtrips: %u\n", cycle);
    printf("result: MATH_GPU_BUFFER_MEMORY_PASS\n");
    return 0;
}
