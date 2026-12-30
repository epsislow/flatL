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
    VkCommandPool command_pool;
    struct FlatMathGpuBuffer *buffers;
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
        while (runtime->buffers) flat_math_gpu_buffer_destroy(runtime->buffers);
        if (runtime->command_pool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(runtime->device, runtime->command_pool, NULL);
        }
        vkDestroyDevice(runtime->device, NULL);
    } else {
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
        VkDeviceQueueCreateInfo queue_info;
        VkDeviceCreateInfo device_info;
        memset(&queue_info, 0, sizeof(queue_info));
        queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_info.queueFamilyIndex = selected_family;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &priority;
        memset(&device_info, 0, sizeof(device_info));
        device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        device_info.queueCreateInfoCount = 1;
        device_info.pQueueCreateInfos = &queue_info;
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
