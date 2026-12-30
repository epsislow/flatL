#include <vulkan/vulkan.h>

#include <cstdint>
#include <iostream>
#include <vector>

int main() {
    constexpr uint32_t cycles = 16;
    for (uint32_t cycle = 0; cycle < cycles; ++cycle) {
        VkInstance instance = VK_NULL_HANDLE;
        VkDevice device = VK_NULL_HANDLE;
        VkCommandPool command_pool = VK_NULL_HANDLE;

        VkApplicationInfo app{};
        app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        app.pApplicationName = "FlatL math_gpu lifecycle test";
        app.apiVersion = VK_API_VERSION_1_0;
        VkInstanceCreateInfo instance_info{};
        instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        instance_info.pApplicationInfo = &app;

        VkResult result = vkCreateInstance(&instance_info, nullptr, &instance);
        if (result != VK_SUCCESS) {
            std::cerr << "vkCreateInstance failed: " << static_cast<int>(result) << '\n';
            return 1;
        }

        uint32_t physical_count = 0;
        result = vkEnumeratePhysicalDevices(instance, &physical_count, nullptr);
        if (result != VK_SUCCESS || physical_count == 0) {
            std::cerr << "physical device enumeration failed: " << static_cast<int>(result)
                      << " count=" << physical_count << '\n';
            vkDestroyInstance(instance, nullptr);
            return 2;
        }
        std::vector<VkPhysicalDevice> physical_devices(physical_count);
        result = vkEnumeratePhysicalDevices(instance, &physical_count, physical_devices.data());
        if (result != VK_SUCCESS) {
            std::cerr << "physical device list failed: " << static_cast<int>(result) << '\n';
            vkDestroyInstance(instance, nullptr);
            return 3;
        }

        VkPhysicalDevice physical = VK_NULL_HANDLE;
        uint32_t compute_family = UINT32_MAX;
        for (VkPhysicalDevice candidate : physical_devices) {
            uint32_t family_count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count, nullptr);
            std::vector<VkQueueFamilyProperties> families(family_count);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count, families.data());
            for (uint32_t i = 0; i < family_count; ++i) {
                if (families[i].queueCount && (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
                    physical = candidate;
                    compute_family = i;
                    break;
                }
            }
            if (physical != VK_NULL_HANDLE) break;
        }
        if (physical == VK_NULL_HANDLE) {
            std::cerr << "no compute queue found\n";
            vkDestroyInstance(instance, nullptr);
            return 4;
        }

        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queue_info{};
        queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_info.queueFamilyIndex = compute_family;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &priority;
        VkDeviceCreateInfo device_info{};
        device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        device_info.queueCreateInfoCount = 1;
        device_info.pQueueCreateInfos = &queue_info;
        result = vkCreateDevice(physical, &device_info, nullptr, &device);
        if (result != VK_SUCCESS) {
            std::cerr << "vkCreateDevice failed: " << static_cast<int>(result) << '\n';
            vkDestroyInstance(instance, nullptr);
            return 5;
        }

        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.queueFamilyIndex = compute_family;
        result = vkCreateCommandPool(device, &pool_info, nullptr, &command_pool);
        if (result != VK_SUCCESS) {
            std::cerr << "vkCreateCommandPool failed: " << static_cast<int>(result) << '\n';
            vkDestroyDevice(device, nullptr);
            vkDestroyInstance(instance, nullptr);
            return 6;
        }

        vkDestroyCommandPool(device, command_pool, nullptr);
        vkDestroyDevice(device, nullptr);
        vkDestroyInstance(instance, nullptr);
    }

    std::cout << "lifecycle_cycles: " << cycles << '\n';
    std::cout << "result: VULKAN_LIFECYCLE_PASS\n";
    return 0;
}
