#include <vulkan/vulkan.h>

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

static const char *result_name(VkResult result) {
    switch (result) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    default: return "VkResult(unknown)";
    }
}

static bool check(VkResult result, const char *operation) {
    if (result == VK_SUCCESS) return true;
    std::cerr << operation << " failed: " << result_name(result)
              << " (" << static_cast<int>(result) << ")\n";
    return false;
}

static const char *device_type_name(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_OTHER: return "other";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrated GPU";
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discrete GPU";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual GPU";
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return "CPU";
    default: return "unknown";
    }
}

static void print_version(uint32_t version) {
    std::cout << VK_VERSION_MAJOR(version) << '.'
              << VK_VERSION_MINOR(version) << '.'
              << VK_VERSION_PATCH(version);
}

int main() {
    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = "FlatL Vulkan probe";
    app_info.applicationVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
    app_info.pEngineName = "FlatL";
    app_info.engineVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
    app_info.apiVersion = VK_API_VERSION_1_0;

    VkInstanceCreateInfo instance_info{};
    instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.pApplicationInfo = &app_info;

    VkInstance instance = VK_NULL_HANDLE;
    if (!check(vkCreateInstance(&instance_info, nullptr, &instance),
               "vkCreateInstance")) {
        return 2;
    }

    uint32_t device_count = 0;
    VkResult result = vkEnumeratePhysicalDevices(instance, &device_count, nullptr);
    if (!check(result, "vkEnumeratePhysicalDevices(count)")) {
        vkDestroyInstance(instance, nullptr);
        return 3;
    }

    std::cout << "physical_devices: " << device_count << '\n';
    if (device_count == 0) {
        std::cout << "result: VULKAN_LOADER_OK_BUT_NO_PHYSICAL_DEVICE\n";
        vkDestroyInstance(instance, nullptr);
        return 4;
    }

    std::vector<VkPhysicalDevice> devices(device_count);
    if (!check(vkEnumeratePhysicalDevices(instance, &device_count, devices.data()),
               "vkEnumeratePhysicalDevices(list)")) {
        vkDestroyInstance(instance, nullptr);
        return 5;
    }

    bool any_compute = false;
    for (uint32_t d = 0; d < device_count; ++d) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(devices[d], &properties);

        std::cout << "\n[device " << d << "]\n";
        std::cout << "name: " << properties.deviceName << '\n';
        std::cout << "type: " << device_type_name(properties.deviceType) << '\n';
        std::cout << "vendor_id: 0x" << std::hex << properties.vendorID << '\n';
        std::cout << "device_id: 0x" << properties.deviceID << std::dec << '\n';
        std::cout << "api_version: ";
        print_version(properties.apiVersion);
        std::cout << '\n';
        std::cout << "driver_version: " << properties.driverVersion << '\n';

        uint32_t family_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &family_count, nullptr);
        std::vector<VkQueueFamilyProperties> families(family_count);
        vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &family_count,
                                                  families.data());

        bool device_compute = false;
        for (uint32_t q = 0; q < family_count; ++q) {
            const VkQueueFlags flags = families[q].queueFlags;
            const bool compute = (flags & VK_QUEUE_COMPUTE_BIT) != 0;
            const bool graphics = (flags & VK_QUEUE_GRAPHICS_BIT) != 0;
            const bool transfer = (flags & VK_QUEUE_TRANSFER_BIT) != 0;
            std::cout << "queue_family[" << q << "]: count="
                      << families[q].queueCount
                      << " graphics=" << (graphics ? "yes" : "no")
                      << " compute=" << (compute ? "yes" : "no")
                      << " transfer=" << (transfer ? "yes" : "no") << '\n';
            device_compute = device_compute || (compute && families[q].queueCount > 0);
        }
        std::cout << "compute_queue: " << (device_compute ? "yes" : "no") << '\n';
        any_compute = any_compute || device_compute;

        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(devices[d], &memory);
        std::cout << "memory_heaps: " << memory.memoryHeapCount << '\n';
        for (uint32_t h = 0; h < memory.memoryHeapCount; ++h) {
            std::cout << "heap[" << h << "]: "
                      << (memory.memoryHeaps[h].size / (1024 * 1024)) << " MiB"
                      << ((memory.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                              ? " device-local" : "") << '\n';
        }
    }

    std::cout << "\nresult: "
              << (any_compute ? "COMPUTE_QUEUE_AVAILABLE"
                              : "NO_COMPUTE_QUEUE_FOUND") << '\n';
    vkDestroyInstance(instance, nullptr);
    return any_compute ? 0 : 6;
}
