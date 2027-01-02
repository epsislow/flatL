#ifndef FLAT_MATH_GPU_RUNTIME_H
#define FLAT_MATH_GPU_RUNTIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque, per-VM Vulkan compute context. No global Vulkan state is used. */
typedef struct FlatMathGpuRuntime FlatMathGpuRuntime;
typedef struct FlatMathGpuBuffer FlatMathGpuBuffer;
typedef struct FlatMathGpuPipeline FlatMathGpuPipeline;

typedef enum {
    FLAT_MATH_GPU_OK = 0,
    FLAT_MATH_GPU_ERROR_ARGUMENT = 1,
    FLAT_MATH_GPU_ERROR_VULKAN = 2,
    FLAT_MATH_GPU_ERROR_NO_DEVICE = 3,
    FLAT_MATH_GPU_ERROR_NO_COMPUTE_QUEUE = 4,
    FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY = 5,
    FLAT_MATH_GPU_ERROR_UNSUPPORTED_MEMORY = 6,
    FLAT_MATH_GPU_ERROR_RANGE = 7
} FlatMathGpuStatus;

typedef struct {
    uint32_t api_version;
    uint32_t queue_family_index;
    uint32_t queue_flags;
    uint32_t shader_float64;
    uint32_t shader_int16;
    uint32_t shader_int64;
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

/* Buffer usage is deliberately backend-neutral at the public API boundary. */
enum {
    FLAT_MATH_GPU_BUFFER_STORAGE = 1u << 0,
    FLAT_MATH_GPU_BUFFER_TRANSFER_SRC = 1u << 1,
    FLAT_MATH_GPU_BUFFER_TRANSFER_DST = 1u << 2
};

/* Creates a host-visible buffer. Coherent memory is preferred; non-coherent
 * memory is supported with explicit flush/invalidate handling. size must be >0. */
FlatMathGpuStatus flat_math_gpu_buffer_create(
    FlatMathGpuRuntime *runtime,
    uint64_t size,
    uint32_t usage,
    FlatMathGpuBuffer **out,
    char *error_text,
    uint32_t error_text_size);

/* Copies bytes to/from the mapped buffer. Bounds are checked; no Vulkan queue
 * submission or temporary file is involved. */
FlatMathGpuStatus flat_math_gpu_buffer_write(
    FlatMathGpuBuffer *buffer, uint64_t offset, const void *data, uint64_t size,
    char *error_text, uint32_t error_text_size);
FlatMathGpuStatus flat_math_gpu_buffer_read(
    FlatMathGpuBuffer *buffer, uint64_t offset, void *data, uint64_t size,
    char *error_text, uint32_t error_text_size);
void flat_math_gpu_buffer_destroy(FlatMathGpuBuffer *buffer);

/* Creates a compute pipeline from in-memory SPIR-V words. The shader must use
 * one storage-buffer descriptor at each binding 0..binding_count-1. */
FlatMathGpuStatus flat_math_gpu_pipeline_create(
    FlatMathGpuRuntime *runtime, const uint32_t *spirv, uint64_t spirv_size,
    uint32_t binding_count, uint32_t push_constant_size,
    FlatMathGpuPipeline **out, char *error_text, uint32_t error_text_size);

typedef enum {
    FLAT_MATH_GPU_REDUCE_F32_SUM = 0,
    FLAT_MATH_GPU_REDUCE_F32_MIN = 1,
    FLAT_MATH_GPU_REDUCE_F32_MAX = 2
} FlatMathGpuReduceF32Op;

typedef enum {
    FLAT_MATH_GPU_REDUCE_F64_SUM = 0,
    FLAT_MATH_GPU_REDUCE_F64_MIN = 1,
    FLAT_MATH_GPU_REDUCE_F64_MAX = 2
} FlatMathGpuReduceF64Op;

typedef enum {
    FLAT_MATH_GPU_REDUCE_I32_SUM = 0,
    FLAT_MATH_GPU_REDUCE_I32_MIN = 1,
    FLAT_MATH_GPU_REDUCE_I32_MAX = 2
} FlatMathGpuReduceI32Op;

typedef struct {
    uint32_t mode;
    uint32_t is_unsigned;
} FlatMathGpuReduceI32Params;
void flat_math_gpu_pipeline_destroy(FlatMathGpuPipeline *pipeline);

/* Binds one buffer per descriptor and submits a compute dispatch. This call
 * waits on a fence before returning, so buffer_read() is safe afterwards. */
FlatMathGpuStatus flat_math_gpu_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *const *buffers,
    uint32_t buffer_count, uint32_t groups_x, uint32_t groups_y, uint32_t groups_z,
    const void *push_constants, uint32_t push_constant_size,
    char *error_text, uint32_t error_text_size);

/* Runs the hierarchical F32 SUM shader until one scalar remains. input_buffer
 * must contain [uint32 count][count float bit patterns], and status_buffer
 * must be a zero-initialized uint32 storage buffer. The helper allocates two
 * GPU-visible scratch buffers and reads back only the final float.
 * The supplied pipeline must have the reduce_f32 shader's 3 bindings. */
FlatMathGpuStatus flat_math_gpu_reduce_f32_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count,
    FlatMathGpuReduceF32Op reduce_op, float *result, uint32_t *gpu_status,
    char *error_text, uint32_t error_text_size);

FlatMathGpuStatus flat_math_gpu_reduce_f32_sum_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count, float *result,
    uint32_t *gpu_status, char *error_text, uint32_t error_text_size);

FlatMathGpuStatus flat_math_gpu_reduce_f64_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count,
    FlatMathGpuReduceF64Op reduce_op, double *result, uint32_t *gpu_status,
    char *error_text, uint32_t error_text_size);

FlatMathGpuStatus flat_math_gpu_reduce_i32_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count,
    FlatMathGpuReduceI32Op reduce_op, int is_unsigned, int32_t *result,
    uint32_t *gpu_status, char *error_text, uint32_t error_text_size);

FlatMathGpuStatus flat_math_gpu_reduce_i64_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count,
    FlatMathGpuReduceI32Op reduce_op, int is_unsigned, int64_t *result,
    uint32_t *gpu_status, char *error_text, uint32_t error_text_size);

/* Waits for outstanding queue work, then destroys all owned Vulkan objects. */
void flat_math_gpu_runtime_destroy(FlatMathGpuRuntime *runtime);

/* True when the selected physical device supports shaderFloat64 and the
 * feature was enabled on the logical device. */
int flat_math_gpu_runtime_supports_float64(const FlatMathGpuRuntime *runtime);
int flat_math_gpu_runtime_supports_int16(const FlatMathGpuRuntime *runtime);
int flat_math_gpu_runtime_supports_int64(const FlatMathGpuRuntime *runtime);

#ifdef __cplusplus
}
#endif

#endif
