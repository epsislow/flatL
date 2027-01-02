#include "flat_math_gpu_runtime.h"
#include "flat_math_gpu_add_s32_spv.h"

#include <stdint.h>
#include <stdio.h>

#define VALUE_COUNT 257u

typedef struct {
    uint32_t count;
    uint32_t operation;
    uint32_t width;
    uint32_t is_unsigned;
    uint32_t is_float;
} FlatMathGpuAddS32Params;

int main(void) {
    FlatMathGpuRuntime *runtime = NULL;
    FlatMathGpuPipeline *pipeline = NULL;
    FlatMathGpuBuffer *input_a = NULL;
    FlatMathGpuBuffer *input_b = NULL;
    FlatMathGpuBuffer *output = NULL;
    FlatMathGpuBuffer *params_buffer = NULL;
    FlatMathGpuBuffer *bindings[4];
    FlatMathGpuDeviceInfo device;
    FlatMathGpuStatus status;
    int32_t a[VALUE_COUNT], b[VALUE_COUNT], result[VALUE_COUNT];
    FlatMathGpuAddS32Params params;
    char error[256] = {0};
    uint32_t i;
    int rc = 1;

    status = flat_math_gpu_runtime_create(&runtime, &device, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_buffer_create(runtime, sizeof(a), FLAT_MATH_GPU_BUFFER_STORAGE,
                                         &input_a, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_buffer_create(runtime, sizeof(b), FLAT_MATH_GPU_BUFFER_STORAGE,
                                         &input_b, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_buffer_create(runtime, sizeof(result), FLAT_MATH_GPU_BUFFER_STORAGE,
                                         &output, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_buffer_create(runtime, sizeof(params), FLAT_MATH_GPU_BUFFER_STORAGE,
                                         &params_buffer, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_pipeline_create(runtime, flat_math_gpu_add_s32_spv,
                                           flat_math_gpu_add_s32_spv_size, 4u, 0u,
                                           &pipeline, error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;

    params.count = VALUE_COUNT;
    params.operation = 0;
    params.width = 32;
    params.is_unsigned = 0;
    params.is_float = 0;
    bindings[0] = input_a;
    bindings[1] = input_b;
    bindings[2] = output;
    bindings[3] = params_buffer;

    for (i = 0; i < VALUE_COUNT; ++i) {
        a[i] = (int32_t)(i * 3u) - 200;
        b[i] = 900 - (int32_t)(i * 2u);
    }
    status = flat_math_gpu_buffer_write(input_a, 0, a, sizeof(a), error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_buffer_write(input_b, 0, b, sizeof(b), error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_buffer_write(params_buffer, 0, &params, sizeof(params), error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;

    status = flat_math_gpu_dispatch(pipeline, bindings, 4u, 5u, 1u, 1u, NULL, 0u,
        error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;
    status = flat_math_gpu_buffer_read(output, 0, result, sizeof(result), error, sizeof(error));
    if (status != FLAT_MATH_GPU_OK) goto failed;

    for (i = 0; i < VALUE_COUNT; ++i) {
        if (result[i] != a[i] + b[i]) {
            fprintf(stderr, "embedded add mismatch at %u: got %d expected %d\n",
                    i, result[i], a[i] + b[i]);
            goto done;
        }
    }
    printf("embedded_dispatch_values: %u\n", VALUE_COUNT);
    printf("embedded_dispatch_device: %s\n", device.device_name);
    printf("result: MATH_GPU_EMBEDDED_ADD_S32_PASS\n");
    rc = 0;
    goto done;

failed:
    fprintf(stderr, "embedded Vulkan dispatch failed: status=%d error=%s\n",
            (int)status, error);
done:
    flat_math_gpu_pipeline_destroy(pipeline);
    flat_math_gpu_buffer_destroy(params_buffer);
    flat_math_gpu_buffer_destroy(output);
    flat_math_gpu_buffer_destroy(input_b);
    flat_math_gpu_buffer_destroy(input_a);
    flat_math_gpu_runtime_destroy(runtime);
    return rc;
}
