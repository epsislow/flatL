#include "flat_math_gpu_runtime.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    FlatMathGpuRuntime *runtime = NULL;
    FlatMathGpuPipeline *pipeline = NULL;
    FlatMathGpuBuffer *input = NULL, *output = NULL;
    FlatMathGpuBuffer *bindings[2];
    FlatMathGpuDeviceInfo device;
    FlatMathGpuStatus status;
    uint32_t in[257], out[257], i, round;
    uint32_t *spirv = NULL;
    FILE *file = NULL;
    long length;
    char error[256] = {0};
    int rc = 1;
    if (argc != 2) return 2;
    file = fopen(argv[1], "rb");
    if (!file || fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) < 20 ||
        (length & 3) != 0 || fseek(file, 0, SEEK_SET) != 0) goto done;
    spirv = (uint32_t *)malloc((size_t)length);
    if (!spirv || fread(spirv, 1, (size_t)length, file) != (size_t)length) goto done;
    fclose(file); file = NULL;
    status = flat_math_gpu_runtime_create(&runtime, &device, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_buffer_create(runtime, sizeof(in), FLAT_MATH_GPU_BUFFER_STORAGE, &input, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_buffer_create(runtime, sizeof(out), FLAT_MATH_GPU_BUFFER_STORAGE, &output, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_pipeline_create(runtime, spirv, (uint64_t)length, 2u, 0u,
        &pipeline, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    bindings[0] = input; bindings[1] = output;
    for (round = 0; round < 8; ++round) {
        for (i = 0; i < 257; ++i) in[i] = i * 3u + 7u + round * 11u;
        status = flat_math_gpu_buffer_write(input, 0, in, sizeof(in), error, sizeof(error));
        if (status != FLAT_MATH_GPU_OK) goto failed;
        status = flat_math_gpu_dispatch(pipeline, bindings, 2u, 5u, 1u, 1u, NULL, 0u,
            error, sizeof(error));
        if (status != FLAT_MATH_GPU_OK) goto failed;
        status = flat_math_gpu_buffer_read(output, 0, out, sizeof(out), error, sizeof(error));
        if (status != FLAT_MATH_GPU_OK) goto failed;
        for (i = 0; i < 257; ++i) if (out[i] != in[i] * 2u + 1u) {
            fprintf(stderr, "round %u mismatch at %u: %u\n", round, i, out[i]); goto done;
        }
    }
    printf("dispatch_values: %u\n", i);
    printf("dispatch_rounds: %u\n", round);
    printf("result: MATH_GPU_RUNTIME_DISPATCH_REUSE_PASS\n");
    rc = 0; goto done;
failed:
    fprintf(stderr, "math_gpu runtime dispatch failed: status=%d error=%s\n", (int)status, error);
done:
    if (file) fclose(file);
    flat_math_gpu_pipeline_destroy(pipeline);
    flat_math_gpu_buffer_destroy(output);
    flat_math_gpu_buffer_destroy(input);
    flat_math_gpu_runtime_destroy(runtime);
    free(spirv);
    return rc;
}
