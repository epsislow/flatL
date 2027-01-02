#include "flat_math_gpu_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

struct FlatMathGpuRuntime {
    VkInstance instance;
    VkPhysicalDevice physical_device;
    VkDevice device;
    VkQueue compute_queue;
    uint32_t queue_family_index;
    uint32_t shader_float64;
    uint32_t shader_int16;
    uint32_t shader_int64;
    VkCommandPool command_pool;
    struct FlatMathGpuBuffer *buffers;
    struct FlatMathGpuPipeline *pipelines;
};

struct FlatMathGpuBuffer {
    FlatMathGpuRuntime *runtime;
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkDeviceSize size;
    VkDeviceSize allocation_size;
    void *mapped;
    VkMemoryPropertyFlags memory_flags;
    struct FlatMathGpuBuffer *next;
};

struct FlatMathGpuPipeline {
    FlatMathGpuRuntime *runtime;
    VkDescriptorSetLayout descriptor_layout;
    VkPipelineLayout pipeline_layout;
    VkShaderModule shader;
    VkPipeline pipeline;
    VkDescriptorPool descriptor_pool;
    VkDescriptorSet descriptor_set;
    VkCommandBuffer command_buffer;
    VkFence fence;
    uint32_t binding_count;
    uint32_t push_constant_size;
    struct FlatMathGpuPipeline *next;
};

static void flat_math_gpu_set_error(char *dst, uint32_t size, const char *what,
                                    VkResult result) {
    if (!dst || size == 0) return;
    (void)snprintf(dst, (size_t)size, "%s (VkResult=%d)", what, (int)result);
    dst[size - 1] = '\0';
}

static void flat_math_gpu_runtime_release(FlatMathGpuRuntime *runtime) {
    if (!runtime) return;
    if (runtime->device != VK_NULL_HANDLE) {
        if (runtime->compute_queue != VK_NULL_HANDLE) {
            (void)vkQueueWaitIdle(runtime->compute_queue);
        }
        /* Buffers may still be referenced by submitted commands. Wait first,
         * then release every runtime-owned buffer before destroying the device. */
        while (runtime->pipelines) flat_math_gpu_pipeline_destroy(runtime->pipelines);
        while (runtime->buffers) flat_math_gpu_buffer_destroy(runtime->buffers);
        if (runtime->command_pool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(runtime->device, runtime->command_pool, NULL);
        }
        vkDestroyDevice(runtime->device, NULL);
    } else {
        while (runtime->pipelines) flat_math_gpu_pipeline_destroy(runtime->pipelines);
        while (runtime->buffers) flat_math_gpu_buffer_destroy(runtime->buffers);
    }
    if (runtime->instance != VK_NULL_HANDLE) {
        vkDestroyInstance(runtime->instance, NULL);
    }
    free(runtime);
}

FlatMathGpuStatus flat_math_gpu_runtime_create(
    FlatMathGpuRuntime **out,
    FlatMathGpuDeviceInfo *info,
    char *error_text,
    uint32_t error_text_size) {
    FlatMathGpuRuntime *runtime;
    VkApplicationInfo app_info;
    VkInstanceCreateInfo instance_info;
    VkResult result;
    uint32_t physical_count = 0;
    VkPhysicalDevice *physical_devices = NULL;
    uint32_t selected_family = UINT32_MAX;
    uint32_t selected_flags = 0;
    uint32_t i;

    if (out) *out = NULL;
    if (error_text && error_text_size) error_text[0] = '\0';
    if (!out) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "runtime output pointer is required", VK_ERROR_INITIALIZATION_FAILED);
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    }

    runtime = (FlatMathGpuRuntime *)calloc(1, sizeof(*runtime));
    if (!runtime) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "cannot allocate Vulkan runtime", VK_ERROR_OUT_OF_HOST_MEMORY);
        return FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY;
    }

    memset(&app_info, 0, sizeof(app_info));
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = "FlatL math_gpu";
    app_info.applicationVersion = 1;
    app_info.pEngineName = "FlatL";
    app_info.engineVersion = 1;
    app_info.apiVersion = VK_API_VERSION_1_0;

    memset(&instance_info, 0, sizeof(instance_info));
    instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.pApplicationInfo = &app_info;
    result = vkCreateInstance(&instance_info, NULL, &runtime->instance);
    if (result != VK_SUCCESS) {
        flat_math_gpu_set_error(error_text, error_text_size, "vkCreateInstance failed", result);
        flat_math_gpu_runtime_release(runtime);
        return FLAT_MATH_GPU_ERROR_VULKAN;
    }

    result = vkEnumeratePhysicalDevices(runtime->instance, &physical_count, NULL);
    if (result != VK_SUCCESS) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "vkEnumeratePhysicalDevices failed", result);
        flat_math_gpu_runtime_release(runtime);
        return FLAT_MATH_GPU_ERROR_VULKAN;
    }
    if (physical_count == 0) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "no Vulkan physical device is available", VK_SUCCESS);
        flat_math_gpu_runtime_release(runtime);
        return FLAT_MATH_GPU_ERROR_NO_DEVICE;
    }

    physical_devices = (VkPhysicalDevice *)calloc(physical_count, sizeof(*physical_devices));
    if (!physical_devices) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "cannot allocate physical-device list", VK_ERROR_OUT_OF_HOST_MEMORY);
        flat_math_gpu_runtime_release(runtime);
        return FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY;
    }
    result = vkEnumeratePhysicalDevices(runtime->instance, &physical_count, physical_devices);
    if (result != VK_SUCCESS) {
        free(physical_devices);
        flat_math_gpu_set_error(error_text, error_text_size,
                                "cannot read Vulkan physical-device list", result);
        flat_math_gpu_runtime_release(runtime);
        return FLAT_MATH_GPU_ERROR_VULKAN;
    }

    /* Prefer a compute-only queue family, but accept any compute-capable queue. */
    for (i = 0; i < physical_count; ++i) {
        uint32_t family_count = 0;
        VkQueueFamilyProperties *families;
        uint32_t j;
        vkGetPhysicalDeviceQueueFamilyProperties(physical_devices[i], &family_count, NULL);
        if (family_count == 0) continue;
        families = (VkQueueFamilyProperties *)calloc(family_count, sizeof(*families));
        if (!families) {
            free(physical_devices);
            flat_math_gpu_set_error(error_text, error_text_size,
                                    "cannot allocate queue-family list", VK_ERROR_OUT_OF_HOST_MEMORY);
            flat_math_gpu_runtime_release(runtime);
            return FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY;
        }
        vkGetPhysicalDeviceQueueFamilyProperties(physical_devices[i], &family_count, families);
        for (j = 0; j < family_count; ++j) {
            VkQueueFlags flags = families[j].queueFlags;
            if (families[j].queueCount == 0 || (flags & VK_QUEUE_COMPUTE_BIT) == 0) continue;
            if (runtime->physical_device == VK_NULL_HANDLE ||
                ((flags & VK_QUEUE_GRAPHICS_BIT) == 0 &&
                 (selected_flags & VK_QUEUE_GRAPHICS_BIT) != 0)) {
                runtime->physical_device = physical_devices[i];
                selected_family = j;
                selected_flags = flags;
            }
            if ((flags & VK_QUEUE_GRAPHICS_BIT) == 0) break;
        }
        free(families);
        if (runtime->physical_device == physical_devices[i] &&
            (selected_flags & VK_QUEUE_GRAPHICS_BIT) == 0) break;
    }
    free(physical_devices);

    if (runtime->physical_device == VK_NULL_HANDLE || selected_family == UINT32_MAX) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "no compute-capable Vulkan queue is available", VK_SUCCESS);
        flat_math_gpu_runtime_release(runtime);
        return FLAT_MATH_GPU_ERROR_NO_COMPUTE_QUEUE;
    }

    {
        float priority = 1.0f;
        VkPhysicalDeviceFeatures supported_features;
        VkPhysicalDeviceFeatures enabled_features;
        VkDeviceQueueCreateInfo queue_info;
        VkDeviceCreateInfo device_info;
        memset(&supported_features, 0, sizeof(supported_features));
        vkGetPhysicalDeviceFeatures(runtime->physical_device, &supported_features);
        memset(&enabled_features, 0, sizeof(enabled_features));
        runtime->shader_float64 = supported_features.shaderFloat64 ? 1u : 0u;
        runtime->shader_int16 = supported_features.shaderInt16 ? 1u : 0u;
        runtime->shader_int64 = supported_features.shaderInt64 ? 1u : 0u;
        enabled_features.shaderFloat64 = supported_features.shaderFloat64;
        enabled_features.shaderInt16 = supported_features.shaderInt16;
        enabled_features.shaderInt64 = supported_features.shaderInt64;
        memset(&queue_info, 0, sizeof(queue_info));
        queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_info.queueFamilyIndex = selected_family;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &priority;
        memset(&device_info, 0, sizeof(device_info));
        device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        device_info.queueCreateInfoCount = 1;
        device_info.pQueueCreateInfos = &queue_info;
        device_info.pEnabledFeatures = &enabled_features;
        result = vkCreateDevice(runtime->physical_device, &device_info, NULL, &runtime->device);
    }
    if (result != VK_SUCCESS) {
        flat_math_gpu_set_error(error_text, error_text_size, "vkCreateDevice failed", result);
        flat_math_gpu_runtime_release(runtime);
        return FLAT_MATH_GPU_ERROR_VULKAN;
    }
    runtime->queue_family_index = selected_family;
    vkGetDeviceQueue(runtime->device, selected_family, 0, &runtime->compute_queue);

    {
        VkCommandPoolCreateInfo pool_info;
        memset(&pool_info, 0, sizeof(pool_info));
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_info.queueFamilyIndex = selected_family;
        result = vkCreateCommandPool(runtime->device, &pool_info, NULL, &runtime->command_pool);
    }
    if (result != VK_SUCCESS) {
        flat_math_gpu_set_error(error_text, error_text_size, "vkCreateCommandPool failed", result);
        flat_math_gpu_runtime_release(runtime);
        return FLAT_MATH_GPU_ERROR_VULKAN;
    }

    if (info) {
        VkPhysicalDeviceProperties properties;
        memset(info, 0, sizeof(*info));
        vkGetPhysicalDeviceProperties(runtime->physical_device, &properties);
        info->api_version = properties.apiVersion;
        info->shader_float64 = runtime->shader_float64;
        info->shader_int16 = runtime->shader_int16;
        info->shader_int64 = runtime->shader_int64;
        info->queue_family_index = selected_family;
        info->queue_flags = selected_flags;
        (void)snprintf(info->device_name, sizeof(info->device_name), "%s", properties.deviceName);
    }
    *out = runtime;
    return FLAT_MATH_GPU_OK;
}

void flat_math_gpu_runtime_destroy(FlatMathGpuRuntime *runtime) {
    flat_math_gpu_runtime_release(runtime);
}


static int flat_math_gpu_find_host_memory_type(
    FlatMathGpuRuntime *runtime,
    uint32_t type_bits,
    uint32_t *type_index,
    VkMemoryPropertyFlags *selected_flags) {
    VkPhysicalDeviceMemoryProperties properties;
    uint32_t i;
    int best_score = -1;
    uint32_t best_index = 0;
    VkMemoryPropertyFlags best_flags = 0;

    vkGetPhysicalDeviceMemoryProperties(runtime->physical_device, &properties);
    for (i = 0; i < properties.memoryTypeCount; ++i) {
        VkMemoryPropertyFlags flags;
        int score = 0;
        if ((type_bits & (1u << i)) == 0) continue;
        flags = properties.memoryTypes[i].propertyFlags;
        if ((flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0) continue;
        if (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) score += 4;
        if (flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) score += 2;
        if (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) score += 1;
        if (score > best_score) {
            best_score = score;
            best_index = i;
            best_flags = flags;
        }
    }
    if (best_score < 0) return 0;
    *type_index = best_index;
    *selected_flags = best_flags;
    return 1;
}

static int flat_math_gpu_buffer_range_valid(
    const FlatMathGpuBuffer *buffer, uint64_t offset, uint64_t size) {
    if (!buffer || offset > (uint64_t)buffer->size) return 0;
    return size <= (uint64_t)buffer->size - offset;
}

FlatMathGpuStatus flat_math_gpu_buffer_create(
    FlatMathGpuRuntime *runtime,
    uint64_t size,
    uint32_t usage,
    FlatMathGpuBuffer **out,
    char *error_text,
    uint32_t error_text_size) {
    FlatMathGpuBuffer *buffer;
    VkBufferCreateInfo buffer_info;
    VkMemoryRequirements requirements;
    VkMemoryAllocateInfo allocation_info;
    VkBufferUsageFlags vk_usage = 0;
    uint32_t memory_type_index;
    VkResult result;

    if (out) *out = NULL;
    if (error_text && error_text_size) error_text[0] = '\0';
    if (!runtime || !out || size == 0 || size > (uint64_t)(VkDeviceSize)-1 ||
        (usage & ~(FLAT_MATH_GPU_BUFFER_STORAGE |
                   FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
                   FLAT_MATH_GPU_BUFFER_TRANSFER_DST)) != 0 || usage == 0) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "invalid Vulkan buffer arguments", VK_ERROR_INITIALIZATION_FAILED);
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    }
    if (size > (uint64_t)SIZE_MAX) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "Vulkan buffer is larger than addressable host memory", VK_ERROR_OUT_OF_HOST_MEMORY);
        return FLAT_MATH_GPU_ERROR_RANGE;
    }

    if (usage & FLAT_MATH_GPU_BUFFER_STORAGE) vk_usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (usage & FLAT_MATH_GPU_BUFFER_TRANSFER_SRC) vk_usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (usage & FLAT_MATH_GPU_BUFFER_TRANSFER_DST) vk_usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    buffer = (FlatMathGpuBuffer *)calloc(1, sizeof(*buffer));
    if (!buffer) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "cannot allocate Vulkan buffer descriptor", VK_ERROR_OUT_OF_HOST_MEMORY);
        return FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY;
    }
    buffer->runtime = runtime;
    buffer->size = (VkDeviceSize)size;

    memset(&buffer_info, 0, sizeof(buffer_info));
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = (VkDeviceSize)size;
    buffer_info.usage = vk_usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    result = vkCreateBuffer(runtime->device, &buffer_info, NULL, &buffer->buffer);
    if (result != VK_SUCCESS) {
        flat_math_gpu_set_error(error_text, error_text_size, "vkCreateBuffer failed", result);
        flat_math_gpu_buffer_destroy(buffer);
        return result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY
            ? FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY : FLAT_MATH_GPU_ERROR_VULKAN;
    }

    vkGetBufferMemoryRequirements(runtime->device, buffer->buffer, &requirements);
    buffer->allocation_size = requirements.size;
    if (!flat_math_gpu_find_host_memory_type(runtime, requirements.memoryTypeBits,
                                             &memory_type_index, &buffer->memory_flags)) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "no host-visible Vulkan memory type supports this buffer", VK_SUCCESS);
        flat_math_gpu_buffer_destroy(buffer);
        return FLAT_MATH_GPU_ERROR_UNSUPPORTED_MEMORY;
    }

    memset(&allocation_info, 0, sizeof(allocation_info));
    allocation_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation_info.allocationSize = requirements.size;
    allocation_info.memoryTypeIndex = memory_type_index;
    result = vkAllocateMemory(runtime->device, &allocation_info, NULL, &buffer->memory);
    if (result != VK_SUCCESS) {
        flat_math_gpu_set_error(error_text, error_text_size, "vkAllocateMemory failed", result);
        flat_math_gpu_buffer_destroy(buffer);
        return result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY
            ? FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY : FLAT_MATH_GPU_ERROR_VULKAN;
    }
    result = vkBindBufferMemory(runtime->device, buffer->buffer, buffer->memory, 0);
    if (result != VK_SUCCESS) {
        flat_math_gpu_set_error(error_text, error_text_size, "vkBindBufferMemory failed", result);
        flat_math_gpu_buffer_destroy(buffer);
        return FLAT_MATH_GPU_ERROR_VULKAN;
    }
    result = vkMapMemory(runtime->device, buffer->memory, 0, VK_WHOLE_SIZE, 0, &buffer->mapped);
    if (result != VK_SUCCESS) {
        flat_math_gpu_set_error(error_text, error_text_size, "vkMapMemory failed", result);
        flat_math_gpu_buffer_destroy(buffer);
        return result == VK_ERROR_MEMORY_MAP_FAILED ? FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY
                                                     : FLAT_MATH_GPU_ERROR_VULKAN;
    }

    buffer->next = runtime->buffers;
    runtime->buffers = buffer;
    *out = buffer;
    return FLAT_MATH_GPU_OK;
}

FlatMathGpuStatus flat_math_gpu_buffer_write(
    FlatMathGpuBuffer *buffer, uint64_t offset, const void *data, uint64_t size,
    char *error_text, uint32_t error_text_size) {
    VkMappedMemoryRange range;
    VkResult result;
    if (error_text && error_text_size) error_text[0] = '\0';
    if (!buffer || (!data && size != 0) || !flat_math_gpu_buffer_range_valid(buffer, offset, size)) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "invalid Vulkan buffer write range", VK_ERROR_MEMORY_MAP_FAILED);
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    }
    if (size == 0) return FLAT_MATH_GPU_OK;
    memcpy((unsigned char *)buffer->mapped + (size_t)offset, data, (size_t)size);
    if (buffer->memory_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) return FLAT_MATH_GPU_OK;
    memset(&range, 0, sizeof(range));
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = buffer->memory;
    range.offset = 0;
    range.size = VK_WHOLE_SIZE;
    result = vkFlushMappedMemoryRanges(buffer->runtime->device, 1, &range);
    if (result != VK_SUCCESS) {
        flat_math_gpu_set_error(error_text, error_text_size, "vkFlushMappedMemoryRanges failed", result);
        return FLAT_MATH_GPU_ERROR_VULKAN;
    }
    return FLAT_MATH_GPU_OK;
}

FlatMathGpuStatus flat_math_gpu_buffer_read(
    FlatMathGpuBuffer *buffer, uint64_t offset, void *data, uint64_t size,
    char *error_text, uint32_t error_text_size) {
    VkMappedMemoryRange range;
    VkResult result;
    if (error_text && error_text_size) error_text[0] = '\0';
    if (!buffer || (!data && size != 0) || !flat_math_gpu_buffer_range_valid(buffer, offset, size)) {
        flat_math_gpu_set_error(error_text, error_text_size,
                                "invalid Vulkan buffer read range", VK_ERROR_MEMORY_MAP_FAILED);
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    }
    if (size == 0) return FLAT_MATH_GPU_OK;
    if ((buffer->memory_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == 0) {
        memset(&range, 0, sizeof(range));
        range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
        range.memory = buffer->memory;
        range.offset = 0;
        range.size = VK_WHOLE_SIZE;
        result = vkInvalidateMappedMemoryRanges(buffer->runtime->device, 1, &range);
        if (result != VK_SUCCESS) {
            flat_math_gpu_set_error(error_text, error_text_size,
                                    "vkInvalidateMappedMemoryRanges failed", result);
            return FLAT_MATH_GPU_ERROR_VULKAN;
        }
    }
    memcpy(data, (const unsigned char *)buffer->mapped + (size_t)offset, (size_t)size);
    return FLAT_MATH_GPU_OK;
}

void flat_math_gpu_buffer_destroy(FlatMathGpuBuffer *buffer) {
    FlatMathGpuBuffer **link;
    if (!buffer) return;
    if (buffer->runtime) {
        link = &buffer->runtime->buffers;
        while (*link && *link != buffer) link = &(*link)->next;
        if (*link == buffer) *link = buffer->next;
    }
    if (buffer->runtime && buffer->runtime->device != VK_NULL_HANDLE) {
        if (buffer->mapped && buffer->memory != VK_NULL_HANDLE)
            vkUnmapMemory(buffer->runtime->device, buffer->memory);
        if (buffer->buffer != VK_NULL_HANDLE)
            vkDestroyBuffer(buffer->runtime->device, buffer->buffer, NULL);
        if (buffer->memory != VK_NULL_HANDLE)
            vkFreeMemory(buffer->runtime->device, buffer->memory, NULL);
    }
    free(buffer);
}


FlatMathGpuStatus flat_math_gpu_pipeline_create(
    FlatMathGpuRuntime *runtime, const uint32_t *spirv, uint64_t spirv_size,
    uint32_t binding_count, uint32_t push_constant_size, FlatMathGpuPipeline **out,
    char *error_text, uint32_t error_text_size) {
    FlatMathGpuPipeline *p = NULL;
    VkShaderModuleCreateInfo shader_info;
    VkDescriptorSetLayoutBinding *bindings = NULL;
    VkDescriptorSetLayoutCreateInfo descriptor_info;
    VkPipelineLayoutCreateInfo layout_info;
    VkPushConstantRange push_range;
    VkPipelineShaderStageCreateInfo stage_info;
    VkComputePipelineCreateInfo pipeline_info;
    VkResult vr;
    uint32_t i;
    if (out) *out = NULL;
    if (error_text && error_text_size) error_text[0] = '\0';
    if (!runtime || !out || !spirv || spirv_size < 20 || (spirv_size & 3u) ||
        spirv_size > (uint64_t)SIZE_MAX || binding_count == 0 || binding_count > 32) {
        flat_math_gpu_set_error(error_text, error_text_size, "invalid compute pipeline arguments", VK_ERROR_INITIALIZATION_FAILED);
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    }
    if (spirv[0] != 0x07230203u) {
        flat_math_gpu_set_error(error_text, error_text_size, "invalid SPIR-V magic", VK_ERROR_INVALID_SHADER_NV);
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    }
    if (push_constant_size > 128u)
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    p = (FlatMathGpuPipeline *)calloc(1, sizeof(*p));
    bindings = (VkDescriptorSetLayoutBinding *)calloc(binding_count, sizeof(*bindings));
    if (!p || !bindings) { free(p); free(bindings); return FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY; }
    p->runtime = runtime;
    p->binding_count = binding_count;
    p->push_constant_size = push_constant_size;
    memset(&shader_info, 0, sizeof(shader_info));
    shader_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    shader_info.codeSize = (size_t)spirv_size; shader_info.pCode = spirv;
    vr = vkCreateShaderModule(runtime->device, &shader_info, NULL, &p->shader);
    if (vr != VK_SUCCESS) goto fail;
    for (i = 0; i < binding_count; ++i) {
        bindings[i].binding = i; bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1; bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    memset(&descriptor_info, 0, sizeof(descriptor_info));
    descriptor_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    descriptor_info.bindingCount = binding_count; descriptor_info.pBindings = bindings;
    vr = vkCreateDescriptorSetLayout(runtime->device, &descriptor_info, NULL, &p->descriptor_layout);
    if (vr != VK_SUCCESS) goto fail;
    memset(&layout_info, 0, sizeof(layout_info));
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &p->descriptor_layout;
    if (push_constant_size > 0u) {
        memset(&push_range, 0, sizeof(push_range));
        push_range.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        push_range.offset = 0u;
        push_range.size = push_constant_size;
        layout_info.pushConstantRangeCount = 1u;
        layout_info.pPushConstantRanges = &push_range;
    }
    vr = vkCreatePipelineLayout(runtime->device, &layout_info, NULL, &p->pipeline_layout);
    if (vr != VK_SUCCESS) goto fail;
    memset(&stage_info, 0, sizeof(stage_info));
    stage_info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage_info.stage = VK_SHADER_STAGE_COMPUTE_BIT; stage_info.module = p->shader; stage_info.pName = "main";
    memset(&pipeline_info, 0, sizeof(pipeline_info));
    pipeline_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeline_info.stage = stage_info; pipeline_info.layout = p->pipeline_layout;
    vr = vkCreateComputePipelines(runtime->device, VK_NULL_HANDLE, 1, &pipeline_info, NULL, &p->pipeline);
    if (vr != VK_SUCCESS) goto fail;

    /* Allocate execution objects once. Dispatches are synchronous, so this
     * descriptor set, command buffer and fence can safely be reused. */
    {
        VkDescriptorPoolSize pool_size;
        VkDescriptorPoolCreateInfo pool_info;
        VkDescriptorSetAllocateInfo set_info;
        VkCommandBufferAllocateInfo command_info;
        VkFenceCreateInfo fence_info;
        memset(&pool_size, 0, sizeof(pool_size));
        pool_size.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        pool_size.descriptorCount = binding_count;
        memset(&pool_info, 0, sizeof(pool_info));
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.maxSets = 1;
        pool_info.poolSizeCount = 1;
        pool_info.pPoolSizes = &pool_size;
        vr = vkCreateDescriptorPool(runtime->device, &pool_info, NULL, &p->descriptor_pool);
        if (vr != VK_SUCCESS) goto fail;
        memset(&set_info, 0, sizeof(set_info));
        set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        set_info.descriptorPool = p->descriptor_pool;
        set_info.descriptorSetCount = 1;
        set_info.pSetLayouts = &p->descriptor_layout;
        vr = vkAllocateDescriptorSets(runtime->device, &set_info, &p->descriptor_set);
        if (vr != VK_SUCCESS) goto fail;
        memset(&command_info, 0, sizeof(command_info));
        command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        command_info.commandPool = runtime->command_pool;
        command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        command_info.commandBufferCount = 1;
        vr = vkAllocateCommandBuffers(runtime->device, &command_info, &p->command_buffer);
        if (vr != VK_SUCCESS) goto fail;
        memset(&fence_info, 0, sizeof(fence_info));
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        vr = vkCreateFence(runtime->device, &fence_info, NULL, &p->fence);
        if (vr != VK_SUCCESS) goto fail;
    }
    free(bindings);
    p->next = runtime->pipelines; runtime->pipelines = p; *out = p;
    return FLAT_MATH_GPU_OK;
fail:
    free(bindings);
    flat_math_gpu_set_error(error_text, error_text_size, "Vulkan compute pipeline creation failed", vr);
    flat_math_gpu_pipeline_destroy(p);
    return (vr == VK_ERROR_OUT_OF_HOST_MEMORY || vr == VK_ERROR_OUT_OF_DEVICE_MEMORY)
        ? FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY : FLAT_MATH_GPU_ERROR_VULKAN;
}

void flat_math_gpu_pipeline_destroy(FlatMathGpuPipeline *p) {
    FlatMathGpuPipeline **link;
    if (!p) return;
    if (p->runtime) {
        link = &p->runtime->pipelines;
        while (*link && *link != p) link = &(*link)->next;
        if (*link == p) *link = p->next;
        if (p->runtime->device) {
            if (p->fence) vkDestroyFence(p->runtime->device, p->fence, NULL);
            if (p->command_buffer && p->runtime->command_pool)
                vkFreeCommandBuffers(p->runtime->device, p->runtime->command_pool, 1, &p->command_buffer);
            if (p->descriptor_pool) vkDestroyDescriptorPool(p->runtime->device, p->descriptor_pool, NULL);
            if (p->pipeline) vkDestroyPipeline(p->runtime->device, p->pipeline, NULL);
            if (p->pipeline_layout) vkDestroyPipelineLayout(p->runtime->device, p->pipeline_layout, NULL);
            if (p->descriptor_layout) vkDestroyDescriptorSetLayout(p->runtime->device, p->descriptor_layout, NULL);
            if (p->shader) vkDestroyShaderModule(p->runtime->device, p->shader, NULL);
        }
    }
    free(p);
}

FlatMathGpuStatus flat_math_gpu_dispatch(
    FlatMathGpuPipeline *p, FlatMathGpuBuffer *const *buffers, uint32_t buffer_count,
    uint32_t gx, uint32_t gy, uint32_t gz, const void *push_constants,
    uint32_t push_constant_size, char *error_text, uint32_t error_text_size) {
    FlatMathGpuRuntime *r;
    VkDescriptorBufferInfo *buffer_info = NULL;
    VkWriteDescriptorSet *writes = NULL;
    VkCommandBufferBeginInfo begin_info;
    VkSubmitInfo submit_info;
    VkResult vr;
    uint32_t i;
    FlatMathGpuStatus status = FLAT_MATH_GPU_ERROR_VULKAN;

    if (error_text && error_text_size) error_text[0] = '\0';
    if (!p || !buffers || buffer_count != p->binding_count || !gx || !gy || !gz)
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    if (push_constant_size != p->push_constant_size ||
        (push_constant_size > 0u && !push_constants))
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    r = p->runtime;
    for (i = 0; i < buffer_count; ++i) {
        if (!buffers[i] || buffers[i]->runtime != r ||
            !(buffers[i]->memory_flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))
            return FLAT_MATH_GPU_ERROR_ARGUMENT;
    }
    buffer_info = (VkDescriptorBufferInfo *)calloc(buffer_count, sizeof(*buffer_info));
    writes = (VkWriteDescriptorSet *)calloc(buffer_count, sizeof(*writes));
    if (!buffer_info || !writes) {
        free(writes); free(buffer_info);
        return FLAT_MATH_GPU_ERROR_OUT_OF_MEMORY;
    }
    for (i = 0; i < buffer_count; ++i) {
        buffer_info[i].buffer = buffers[i]->buffer;
        buffer_info[i].offset = 0;
        buffer_info[i].range = buffers[i]->size;
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = p->descriptor_set;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &buffer_info[i];
    }
    vkUpdateDescriptorSets(r->device, buffer_count, writes, 0, NULL);

    /* Previous dispatch has completed before return; reset and reuse the same
     * command buffer and fence rather than allocating them on every call. */
    vr = vkResetCommandBuffer(p->command_buffer, 0);
    if (vr != VK_SUCCESS) goto fail;
    vr = vkResetFences(r->device, 1, &p->fence);
    if (vr != VK_SUCCESS) goto fail;
    memset(&begin_info, 0, sizeof(begin_info));
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vr = vkBeginCommandBuffer(p->command_buffer, &begin_info);
    if (vr != VK_SUCCESS) goto fail;
    vkCmdBindPipeline(p->command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE, p->pipeline);
    vkCmdBindDescriptorSets(p->command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE,
                            p->pipeline_layout, 0, 1, &p->descriptor_set, 0, NULL);
    if (push_constant_size > 0u) {
        vkCmdPushConstants(p->command_buffer, p->pipeline_layout,
            VK_SHADER_STAGE_COMPUTE_BIT, 0, push_constant_size, push_constants);
    }
    vkCmdDispatch(p->command_buffer, gx, gy, gz);
    /*
     * Make storage-buffer writes from this dispatch visible to subsequent
     * compute dispatches on the same queue. Reduction pipelines use separate
     * submissions for each hierarchy level and consume the previous level's
     * output without a CPU readback.
     */
    {
        VkMemoryBarrier compute_barrier;
        memset(&compute_barrier, 0, sizeof(compute_barrier));
        compute_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        compute_barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        compute_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
                                        VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(p->command_buffer,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 1, &compute_barrier, 0, NULL, 0, NULL);
    }
    vr = vkEndCommandBuffer(p->command_buffer);
    if (vr != VK_SUCCESS) goto fail;
    memset(&submit_info, 0, sizeof(submit_info));
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &p->command_buffer;
    vr = vkQueueSubmit(r->compute_queue, 1, &submit_info, p->fence);
    if (vr != VK_SUCCESS) goto fail;
    vr = vkWaitForFences(r->device, 1, &p->fence, VK_TRUE, UINT64_MAX);
    if (vr != VK_SUCCESS) goto fail;
    status = FLAT_MATH_GPU_OK;
    goto done;
fail:
    flat_math_gpu_set_error(error_text, error_text_size,
                            "Vulkan compute dispatch failed", vr);
done:
    free(writes);
    free(buffer_info);
    return status;
}

/* Executes all levels of the F32 reduction on the compute queue. Each
 * dispatch consumes the previous level's [count, values...] buffer and writes
 * a smaller buffer. Only the final scalar is copied to the host. */
FlatMathGpuStatus flat_math_gpu_reduce_f32_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count,
    FlatMathGpuReduceF32Op reduce_op, float *result, uint32_t *gpu_status,
    char *error_text, uint32_t error_text_size) {
    uint32_t push_mode;
    FlatMathGpuBuffer *scratch_a = NULL;
    FlatMathGpuBuffer *scratch_b = NULL;
    FlatMathGpuBuffer *current;
    FlatMathGpuBuffer *next;
    FlatMathGpuBuffer *bindings[3];
    FlatMathGpuRuntime *runtime;
    uint64_t scratch_words;
    uint64_t scratch_bytes;
    uint32_t current_count;
    FlatMathGpuStatus status;

    if (error_text && error_text_size) error_text[0] = '\0';
    if (!pipeline || !input_buffer || !status_buffer || !result || !gpu_status ||
        pipeline->binding_count != 3u || pipeline->push_constant_size != sizeof(uint32_t) ||
        reduce_op > FLAT_MATH_GPU_REDUCE_F32_MAX ||
        input_buffer->runtime != pipeline->runtime ||
        status_buffer->runtime != pipeline->runtime ||
        status_buffer->size < sizeof(uint32_t) ||
        input_buffer->size < ((uint64_t)element_count + 1u) * sizeof(uint32_t))
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    push_mode = (uint32_t)reduce_op;
    *gpu_status = 0u;
    if (element_count == 0u) {
        if (reduce_op == FLAT_MATH_GPU_REDUCE_F32_SUM) {
            *result = 0.0f;
            return flat_math_gpu_buffer_read(status_buffer, 0u, gpu_status,
                                             sizeof(*gpu_status), error_text,
                                             error_text_size);
        }
        return FLAT_MATH_GPU_ERROR_RANGE;
    }
    runtime = pipeline->runtime;
    scratch_words = ((uint64_t)element_count + 255u) / 256u + 1u;
    if (scratch_words > UINT64_MAX / sizeof(uint32_t))
        return FLAT_MATH_GPU_ERROR_RANGE;
    scratch_bytes = scratch_words * sizeof(uint32_t);
    status = flat_math_gpu_buffer_create(runtime, scratch_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &scratch_a, error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done;
    status = flat_math_gpu_buffer_create(runtime, scratch_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &scratch_b, error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done;

    current = input_buffer;
    next = scratch_a;
    current_count = element_count;
    do {
        uint32_t groups = (uint32_t)(((uint64_t)current_count + 255u) / 256u);
        bindings[0] = current;
        bindings[1] = next;
        bindings[2] = status_buffer;
        status = flat_math_gpu_dispatch(pipeline, bindings, 3u, groups, 1u, 1u,
                                        &push_mode, sizeof(push_mode),
                                        error_text, error_text_size);
        if (status != FLAT_MATH_GPU_OK) goto done;
        current_count = groups;
        current = next;
        next = (next == scratch_a) ? scratch_b : scratch_a;
    } while (current_count > 1u);

    status = flat_math_gpu_buffer_read(current, sizeof(uint32_t), result,
                                       sizeof(*result), error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done;
    status = flat_math_gpu_buffer_read(status_buffer, 0u, gpu_status,
                                       sizeof(*gpu_status), error_text, error_text_size);
done:
    flat_math_gpu_buffer_destroy(scratch_b);
    flat_math_gpu_buffer_destroy(scratch_a);
    return status;
}

FlatMathGpuStatus flat_math_gpu_reduce_f32_sum_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count, float *result,
    uint32_t *gpu_status, char *error_text, uint32_t error_text_size) {
    return flat_math_gpu_reduce_f32_dispatch(
        pipeline, input_buffer, status_buffer, element_count,
        FLAT_MATH_GPU_REDUCE_F32_SUM, result, gpu_status, error_text, error_text_size);
}

FlatMathGpuStatus flat_math_gpu_reduce_f64_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count,
    FlatMathGpuReduceF64Op reduce_op, double *result, uint32_t *gpu_status,
    char *error_text, uint32_t error_text_size) {
    uint32_t push_mode;
    FlatMathGpuBuffer *scratch_a = NULL;
    FlatMathGpuBuffer *scratch_b = NULL;
    FlatMathGpuBuffer *current;
    FlatMathGpuBuffer *next;
    FlatMathGpuBuffer *bindings[3];
    FlatMathGpuRuntime *runtime;
    uint64_t scratch_words;
    uint64_t scratch_bytes;
    uint32_t current_count;
    uint32_t result_pair[2];
    FlatMathGpuStatus status;

    if (error_text && error_text_size) error_text[0] = '\0';
    if (!pipeline || !input_buffer || !status_buffer || !result || !gpu_status ||
        pipeline->binding_count != 3u || pipeline->push_constant_size != sizeof(uint32_t) ||
        reduce_op > FLAT_MATH_GPU_REDUCE_F64_MAX ||
        input_buffer->runtime != pipeline->runtime ||
        status_buffer->runtime != pipeline->runtime ||
        status_buffer->size < sizeof(uint32_t) ||
        input_buffer->size < ((uint64_t)element_count * 2u + 1u) * sizeof(uint32_t))
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    push_mode = (uint32_t)reduce_op;
    *gpu_status = 0u;
    if (element_count == 0u) {
        if (reduce_op == FLAT_MATH_GPU_REDUCE_F64_SUM) {
            *result = 0.0;
            return flat_math_gpu_buffer_read(status_buffer, 0u, gpu_status,
                                             sizeof(*gpu_status), error_text,
                                             error_text_size);
        }
        return FLAT_MATH_GPU_ERROR_RANGE;
    }
    runtime = pipeline->runtime;
    scratch_words = ((uint64_t)element_count + 255u) / 256u;
    scratch_words = scratch_words * 2u + 1u;
    if (scratch_words > UINT64_MAX / sizeof(uint32_t))
        return FLAT_MATH_GPU_ERROR_RANGE;
    scratch_bytes = scratch_words * sizeof(uint32_t);
    status = flat_math_gpu_buffer_create(runtime, scratch_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &scratch_a, error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done_f64;
    status = flat_math_gpu_buffer_create(runtime, scratch_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &scratch_b, error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done_f64;

    current = input_buffer;
    next = scratch_a;
    current_count = element_count;
    do {
        uint32_t groups = (uint32_t)(((uint64_t)current_count + 255u) / 256u);
        bindings[0] = current;
        bindings[1] = next;
        bindings[2] = status_buffer;
        status = flat_math_gpu_dispatch(pipeline, bindings, 3u, groups, 1u, 1u,
                                        &push_mode, sizeof(push_mode),
                                        error_text, error_text_size);
        if (status != FLAT_MATH_GPU_OK) goto done_f64;
        current_count = groups;
        current = next;
        next = (next == scratch_a) ? scratch_b : scratch_a;
    } while (current_count > 1u);

    status = flat_math_gpu_buffer_read(current, sizeof(uint32_t), result_pair,
                                       sizeof(result_pair), error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done_f64;
    memcpy(result, result_pair, sizeof(double));
    status = flat_math_gpu_buffer_read(status_buffer, 0u, gpu_status,
                                       sizeof(*gpu_status), error_text, error_text_size);
done_f64:
    flat_math_gpu_buffer_destroy(scratch_b);
    flat_math_gpu_buffer_destroy(scratch_a);
    return status;
}

FlatMathGpuStatus flat_math_gpu_reduce_i32_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count,
    FlatMathGpuReduceI32Op reduce_op, int is_unsigned, int32_t *result,
    uint32_t *gpu_status, char *error_text, uint32_t error_text_size) {
    FlatMathGpuReduceI32Params push;
    FlatMathGpuBuffer *scratch_a = NULL;
    FlatMathGpuBuffer *scratch_b = NULL;
    FlatMathGpuBuffer *current;
    FlatMathGpuBuffer *next;
    FlatMathGpuBuffer *bindings[3];
    FlatMathGpuRuntime *runtime;
    uint64_t scratch_words;
    uint64_t scratch_bytes;
    uint32_t current_count;
    uint32_t raw;
    FlatMathGpuStatus status;

    if (error_text && error_text_size) error_text[0] = '\0';
    if (!pipeline || !input_buffer || !status_buffer || !result || !gpu_status ||
        pipeline->binding_count != 3u ||
        pipeline->push_constant_size != (uint32_t)sizeof(FlatMathGpuReduceI32Params) ||
        reduce_op > FLAT_MATH_GPU_REDUCE_I32_MAX ||
        input_buffer->runtime != pipeline->runtime ||
        status_buffer->runtime != pipeline->runtime ||
        status_buffer->size < sizeof(uint32_t) ||
        input_buffer->size < ((uint64_t)element_count + 1u) * sizeof(uint32_t))
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    push.mode = (uint32_t)reduce_op;
    push.is_unsigned = is_unsigned ? 1u : 0u;
    *gpu_status = 0u;
    if (element_count == 0u) {
        if (reduce_op == FLAT_MATH_GPU_REDUCE_I32_SUM) {
            *result = 0;
            return flat_math_gpu_buffer_read(status_buffer, 0u, gpu_status,
                                             sizeof(*gpu_status), error_text,
                                             error_text_size);
        }
        return FLAT_MATH_GPU_ERROR_RANGE;
    }
    runtime = pipeline->runtime;
    scratch_words = ((uint64_t)element_count + 255u) / 256u + 1u;
    if (scratch_words > UINT64_MAX / sizeof(uint32_t))
        return FLAT_MATH_GPU_ERROR_RANGE;
    scratch_bytes = scratch_words * sizeof(uint32_t);
    status = flat_math_gpu_buffer_create(runtime, scratch_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &scratch_a, error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done_i32;
    status = flat_math_gpu_buffer_create(runtime, scratch_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &scratch_b, error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done_i32;

    current = input_buffer;
    next = scratch_a;
    current_count = element_count;
    do {
        uint32_t groups = (uint32_t)(((uint64_t)current_count + 255u) / 256u);
        bindings[0] = current;
        bindings[1] = next;
        bindings[2] = status_buffer;
        status = flat_math_gpu_dispatch(pipeline, bindings, 3u, groups, 1u, 1u,
                                        &push, sizeof(push), error_text, error_text_size);
        if (status != FLAT_MATH_GPU_OK) goto done_i32;
        current_count = groups;
        current = next;
        next = (next == scratch_a) ? scratch_b : scratch_a;
    } while (current_count > 1u);

    status = flat_math_gpu_buffer_read(current, sizeof(uint32_t), &raw,
                                       sizeof(raw), error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done_i32;
    if (is_unsigned)
        *result = (int32_t)raw;
    else
        *result = (int32_t)(int32_t)raw;
    status = flat_math_gpu_buffer_read(status_buffer, 0u, gpu_status,
                                       sizeof(*gpu_status), error_text, error_text_size);
done_i32:
    flat_math_gpu_buffer_destroy(scratch_b);
    flat_math_gpu_buffer_destroy(scratch_a);
    return status;
}

FlatMathGpuStatus flat_math_gpu_reduce_i64_dispatch(
    FlatMathGpuPipeline *pipeline, FlatMathGpuBuffer *input_buffer,
    FlatMathGpuBuffer *status_buffer, uint32_t element_count,
    FlatMathGpuReduceI32Op reduce_op, int is_unsigned, int64_t *result,
    uint32_t *gpu_status, char *error_text, uint32_t error_text_size) {
    FlatMathGpuReduceI32Params push;
    FlatMathGpuBuffer *scratch_a = NULL;
    FlatMathGpuBuffer *scratch_b = NULL;
    FlatMathGpuBuffer *current;
    FlatMathGpuBuffer *next;
    FlatMathGpuBuffer *bindings[3];
    FlatMathGpuRuntime *runtime;
    uint64_t scratch_words;
    uint64_t scratch_bytes;
    uint32_t current_count;
    uint32_t result_pair[2];
    FlatMathGpuStatus status;

    if (error_text && error_text_size) error_text[0] = '\0';
    if (!pipeline || !input_buffer || !status_buffer || !result || !gpu_status ||
        pipeline->binding_count != 3u ||
        pipeline->push_constant_size != (uint32_t)sizeof(FlatMathGpuReduceI32Params) ||
        reduce_op > FLAT_MATH_GPU_REDUCE_I32_MAX ||
        input_buffer->runtime != pipeline->runtime ||
        status_buffer->runtime != pipeline->runtime ||
        status_buffer->size < sizeof(uint32_t) ||
        input_buffer->size < ((uint64_t)element_count * 2u + 1u) * sizeof(uint32_t))
        return FLAT_MATH_GPU_ERROR_ARGUMENT;
    push.mode = (uint32_t)reduce_op;
    push.is_unsigned = is_unsigned ? 1u : 0u;
    *gpu_status = 0u;
    if (element_count == 0u) {
        if (reduce_op == FLAT_MATH_GPU_REDUCE_I32_SUM) {
            *result = 0;
            return flat_math_gpu_buffer_read(status_buffer, 0u, gpu_status,
                                             sizeof(*gpu_status), error_text,
                                             error_text_size);
        }
        return FLAT_MATH_GPU_ERROR_RANGE;
    }
    runtime = pipeline->runtime;
    scratch_words = ((uint64_t)element_count + 255u) / 256u;
    scratch_words = scratch_words * 2u + 1u;
    if (scratch_words > UINT64_MAX / sizeof(uint32_t))
        return FLAT_MATH_GPU_ERROR_RANGE;
    scratch_bytes = scratch_words * sizeof(uint32_t);
    status = flat_math_gpu_buffer_create(runtime, scratch_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &scratch_a, error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done_i64;
    status = flat_math_gpu_buffer_create(runtime, scratch_bytes,
        FLAT_MATH_GPU_BUFFER_STORAGE | FLAT_MATH_GPU_BUFFER_TRANSFER_SRC |
        FLAT_MATH_GPU_BUFFER_TRANSFER_DST, &scratch_b, error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done_i64;

    current = input_buffer;
    next = scratch_a;
    current_count = element_count;
    do {
        uint32_t groups = (uint32_t)(((uint64_t)current_count + 255u) / 256u);
        bindings[0] = current;
        bindings[1] = next;
        bindings[2] = status_buffer;
        status = flat_math_gpu_dispatch(pipeline, bindings, 3u, groups, 1u, 1u,
                                        &push, sizeof(push), error_text, error_text_size);
        if (status != FLAT_MATH_GPU_OK) goto done_i64;
        current_count = groups;
        current = next;
        next = (next == scratch_a) ? scratch_b : scratch_a;
    } while (current_count > 1u);

    status = flat_math_gpu_buffer_read(current, sizeof(uint32_t), result_pair,
                                       sizeof(result_pair), error_text, error_text_size);
    if (status != FLAT_MATH_GPU_OK) goto done_i64;
    memcpy(result, result_pair, sizeof(int64_t));
    status = flat_math_gpu_buffer_read(status_buffer, 0u, gpu_status,
                                       sizeof(*gpu_status), error_text, error_text_size);
done_i64:
    flat_math_gpu_buffer_destroy(scratch_b);
    flat_math_gpu_buffer_destroy(scratch_a);
    return status;
}

/* Reports whether the selected device supports shaderFloat64 and the runtime
 * enabled that feature when creating its logical device. */
int flat_math_gpu_runtime_supports_float64(const FlatMathGpuRuntime *runtime) {
    return runtime && runtime->shader_float64 != 0u;
}

int flat_math_gpu_runtime_supports_int16(const FlatMathGpuRuntime *runtime) {
    return runtime && runtime->shader_int16 != 0u;
}

int flat_math_gpu_runtime_supports_int64(const FlatMathGpuRuntime *runtime) {
    return runtime && runtime->shader_int64 != 0u;
}
