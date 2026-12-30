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
        if (runtime->command_pool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(runtime->device, runtime->command_pool, NULL);
        }
        vkDestroyDevice(runtime->device, NULL);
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
