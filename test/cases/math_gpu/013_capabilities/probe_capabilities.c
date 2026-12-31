#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *yesno(VkBool32 value) { return value ? "yes" : "no"; }

static int has_extension(VkPhysicalDevice device, const char *wanted) {
    uint32_t count = 0;
    VkResult result = vkEnumerateDeviceExtensionProperties(device, NULL, &count, NULL);
    if (result != VK_SUCCESS) return -1;
    if (count == 0) return 0;
    VkExtensionProperties *items = (VkExtensionProperties *)calloc(count, sizeof(*items));
    if (!items) return -1;
    result = vkEnumerateDeviceExtensionProperties(device, NULL, &count, items);
    if (result != VK_SUCCESS) { free(items); return -1; }
    int found = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (strcmp(items[i].extensionName, wanted) == 0) { found = 1; break; }
    }
    free(items);
    return found;
}

static void print_extension(VkPhysicalDevice device, const char *name) {
    int found = has_extension(device, name);
    printf("extension.%s: %s\n", name,
           found < 0 ? "query-error" : (found ? "yes" : "no"));
}

int main(void) {
    VkApplicationInfo app;
    VkInstanceCreateInfo create_info;
    VkInstance instance = VK_NULL_HANDLE;
    uint32_t device_count = 0;
    VkResult result;

    memset(&app, 0, sizeof(app));
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "FlatL Vulkan capability probe";
    app.applicationVersion = 1;
    app.pEngineName = "FlatL";
    app.engineVersion = 1;
    app.apiVersion = VK_API_VERSION_1_0;

    memset(&create_info, 0, sizeof(create_info));
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &app;

    result = vkCreateInstance(&create_info, NULL, &instance);
    if (result != VK_SUCCESS) {
        fprintf(stderr, "vkCreateInstance failed: %d\n", (int)result);
        return 2;
    }

    result = vkEnumeratePhysicalDevices(instance, &device_count, NULL);
    if (result != VK_SUCCESS) {
        fprintf(stderr, "vkEnumeratePhysicalDevices(count) failed: %d\n", (int)result);
        vkDestroyInstance(instance, NULL);
        return 3;
    }
    printf("physical_devices: %u\n", device_count);
    if (device_count == 0) {
        puts("result: NO_PHYSICAL_DEVICE");
        vkDestroyInstance(instance, NULL);
        return 4;
    }

    VkPhysicalDevice *devices = (VkPhysicalDevice *)calloc(device_count, sizeof(*devices));
    if (!devices) { vkDestroyInstance(instance, NULL); return 5; }
    result = vkEnumeratePhysicalDevices(instance, &device_count, devices);
    if (result != VK_SUCCESS) {
        fprintf(stderr, "vkEnumeratePhysicalDevices(list) failed: %d\n", (int)result);
        free(devices);
        vkDestroyInstance(instance, NULL);
        return 6;
    }

    int any_compute = 0;
    for (uint32_t d = 0; d < device_count; ++d) {
        VkPhysicalDeviceProperties properties;
        VkPhysicalDeviceFeatures features;
        uint32_t family_count = 0;
        int compute = 0;
        memset(&properties, 0, sizeof(properties));
        memset(&features, 0, sizeof(features));
        vkGetPhysicalDeviceProperties(devices[d], &properties);
        vkGetPhysicalDeviceFeatures(devices[d], &features);

        printf("\n[device %u]\n", d);
        printf("name: %s\n", properties.deviceName);
        printf("vendor_id: 0x%04x\n", properties.vendorID);
        printf("device_id: 0x%04x\n", properties.deviceID);
        printf("api_version: %u.%u.%u\n", VK_VERSION_MAJOR(properties.apiVersion),
               VK_VERSION_MINOR(properties.apiVersion), VK_VERSION_PATCH(properties.apiVersion));
        printf("driver_version: %u\n", properties.driverVersion);
        printf("feature.shaderFloat64: %s\n", yesno(features.shaderFloat64));
        printf("feature.shaderInt64: %s\n", yesno(features.shaderInt64));
        printf("feature.shaderInt16: %s\n", yesno(features.shaderInt16));
        printf("limit.maxComputeWorkGroupInvocations: %u\n", properties.limits.maxComputeWorkGroupInvocations);
        printf("limit.maxComputeWorkGroupSize: %u,%u,%u\n",
               properties.limits.maxComputeWorkGroupSize[0], properties.limits.maxComputeWorkGroupSize[1],
               properties.limits.maxComputeWorkGroupSize[2]);
        printf("limit.maxComputeWorkGroupCount: %u,%u,%u\n",
               properties.limits.maxComputeWorkGroupCount[0], properties.limits.maxComputeWorkGroupCount[1],
               properties.limits.maxComputeWorkGroupCount[2]);
        printf("limit.maxStorageBufferRange: %u\n", properties.limits.maxStorageBufferRange);

        vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &family_count, NULL);
        if (family_count) {
            VkQueueFamilyProperties *families = (VkQueueFamilyProperties *)calloc(family_count, sizeof(*families));
            if (families) {
                vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &family_count, families);
                for (uint32_t q = 0; q < family_count; ++q) {
                    if (families[q].queueCount && (families[q].queueFlags & VK_QUEUE_COMPUTE_BIT)) compute = 1;
                }
                free(families);
            }
        }
        printf("compute_queue: %s\n", yesno(compute ? VK_TRUE : VK_FALSE));
        print_extension(devices[d], VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME);
        print_extension(devices[d], VK_KHR_16BIT_STORAGE_EXTENSION_NAME);
        print_extension(devices[d], VK_KHR_8BIT_STORAGE_EXTENSION_NAME);
        any_compute |= compute;
    }

    puts(any_compute ? "\nresult: VULKAN_COMPUTE_AVAILABLE" : "\nresult: NO_COMPUTE_QUEUE");
    free(devices);
    vkDestroyInstance(instance, NULL);
    return any_compute ? 0 : 7;
}
