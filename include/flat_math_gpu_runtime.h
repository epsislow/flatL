#ifndef FLAT_MATH_GPU_RUNTIME_H
#define FLAT_MATH_GPU_RUNTIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque, per-VM Vulkan compute context. No global Vulkan state is used. */
typedef struct FlatMathGpuRuntime FlatMathGpuRuntime;

typedef enum {
    FLAT_MATH_GPU_OK = 0,
    FLAT_MATH_GPU_ERROR_ARGUMENT = 1,
    FLAT_MATH_GPU_ERROR_VULKAN = 2,
    FLAT_MATH_GPU_ERROR_NO_DEVICE = 3,
    FLAT_MATH_GPU_ERROR_NO_COMPUTE_QUEUE = 4,
    FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY = 5
} FlatMathGpuStatus;

typedef struct {
    uint32_t api_version;
    uint32_t queue_family_index;
    uint32_t queue_flags;
    char device_name[256];
} FlatMathGpuDeviceInfo;

/* Creates an instance, selects a compute-capable physical device, creates its
 * logical device/queue and a command pool. Returns a status and writes NULL to
 * *out on failure. error_text is optional and always NUL-terminated when sized. */
FlatMathGpuStatus flat_math_gpu_runtime_create(
    FlatMathGpuRuntime **out,
    FlatMathGpuDeviceInfo *info,
    char *error_text,
    uint32_t error_text_size);

/* Waits for outstanding queue work, then destroys all owned Vulkan objects. */
void flat_math_gpu_runtime_destroy(FlatMathGpuRuntime *runtime);

#ifdef __cplusplus
}
#endif

#endif
