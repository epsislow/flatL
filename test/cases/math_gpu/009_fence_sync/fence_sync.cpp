#include <vulkan/vulkan.h>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <vector>

namespace {

const char *vk_result_name(VkResult result) {
    switch (result) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
    case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    default: return "VkResult(unknown)";
    }
}

bool check_vk(VkResult result, const char *operation) {
    if (result == VK_SUCCESS) return true;
    std::cerr << operation << " failed: " << vk_result_name(result)
              << " (" << static_cast<int>(result) << ")\n";
    return false;
}

struct PushConstants {
    float x;
    uint32_t count;
};

} // namespace

int main(int argc, char **argv) {
    const uint32_t count = 10;
    const float add_value = 5.5f;
    const uint32_t dispatch_count = 8;
    const char *shader_path = argc > 1 ? argv[1] : "add.spv";
    const VkDeviceSize buffer_size = sizeof(float) * count;

    VkInstance instance = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkShaderModule shader = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptor_layout = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
    VkCommandPool command_pool = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    VkCommandBuffer command_buffer = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    bool passed = false;

    do {
        VkApplicationInfo app{};
        app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        app.pApplicationName = "FlatL math_gpu fence synchronization probe";
        app.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
        app.pEngineName = "FlatL";
        app.engineVersion = VK_MAKE_VERSION(1, 0, 0);
        app.apiVersion = VK_API_VERSION_1_0;

        VkInstanceCreateInfo instance_info{};
        instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        instance_info.pApplicationInfo = &app;
        if (!check_vk(vkCreateInstance(&instance_info, nullptr, &instance),
                      "vkCreateInstance")) break;

        uint32_t physical_count = 0;
        if (!check_vk(vkEnumeratePhysicalDevices(instance, &physical_count, nullptr),
                      "vkEnumeratePhysicalDevices(count)")) break;
        if (physical_count == 0) {
            std::cerr << "No Vulkan physical device is visible.\n";
            break;
        }
        std::vector<VkPhysicalDevice> physical_devices(physical_count);
        if (!check_vk(vkEnumeratePhysicalDevices(instance, &physical_count,
                                                  physical_devices.data()),
                      "vkEnumeratePhysicalDevices(list)")) break;

        VkPhysicalDevice physical = VK_NULL_HANDLE;
        uint32_t compute_family = std::numeric_limits<uint32_t>::max();
        for (VkPhysicalDevice candidate : physical_devices) {
            uint32_t family_count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count, nullptr);
            std::vector<VkQueueFamilyProperties> families(family_count);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count,
                                                      families.data());
            for (uint32_t i = 0; i < family_count; ++i) {
                if (families[i].queueCount > 0 &&
                    (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
                    physical = candidate;
                    compute_family = i;
                    break;
                }
            }
            if (physical != VK_NULL_HANDLE) break;
        }
        if (physical == VK_NULL_HANDLE) {
            std::cerr << "No compute-capable queue family found.\n";
            break;
        }

        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical, &properties);
        std::cout << "gpu: " << properties.deviceName << '\n';
        std::cout << "api_version: " << VK_VERSION_MAJOR(properties.apiVersion)
                  << '.' << VK_VERSION_MINOR(properties.apiVersion) << '.'
                  << VK_VERSION_PATCH(properties.apiVersion) << '\n';
        std::cout << "compute_queue_family: " << compute_family << '\n';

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
        if (!check_vk(vkCreateDevice(physical, &device_info, nullptr, &device),
                      "vkCreateDevice")) break;
        vkGetDeviceQueue(device, compute_family, 0, &queue);

        VkBufferCreateInfo buffer_info{};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = buffer_size;
        buffer_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (!check_vk(vkCreateBuffer(device, &buffer_info, nullptr, &buffer),
                      "vkCreateBuffer")) break;

        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, buffer, &requirements);
        VkPhysicalDeviceMemoryProperties memory_properties{};
        vkGetPhysicalDeviceMemoryProperties(physical, &memory_properties);
        uint32_t memory_type = std::numeric_limits<uint32_t>::max();
        for (uint32_t i = 0; i < memory_properties.memoryTypeCount; ++i) {
            const VkMemoryPropertyFlags flags =
                memory_properties.memoryTypes[i].propertyFlags;
            if ((requirements.memoryTypeBits & (1u << i)) &&
                (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) &&
                (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
                memory_type = i;
                break;
            }
        }
        if (memory_type == std::numeric_limits<uint32_t>::max()) {
            std::cerr << "No HOST_VISIBLE | HOST_COHERENT memory type for probe buffer.\n";
            break;
        }

        VkMemoryAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memory_type;
        if (!check_vk(vkAllocateMemory(device, &allocation, nullptr, &memory),
                      "vkAllocateMemory")) break;
        if (!check_vk(vkBindBufferMemory(device, buffer, memory, 0),
                      "vkBindBufferMemory")) break;

        void *mapped = nullptr;
        if (!check_vk(vkMapMemory(device, memory, 0, buffer_size, 0, &mapped),
                      "vkMapMemory(input)")) break;
        float *values = static_cast<float *>(mapped);
        for (uint32_t i = 0; i < count; ++i) values[i] = static_cast<float>(i);
        vkUnmapMemory(device, memory);

        std::ifstream shader_file(shader_path, std::ios::binary | std::ios::ate);
        if (!shader_file) {
            std::cerr << "Cannot open SPIR-V shader: " << shader_path << '\n';
            break;
        }
        const std::streamsize shader_size = shader_file.tellg();
        if (shader_size <= 0 || (shader_size % 4) != 0) {
            std::cerr << "Invalid SPIR-V file size: " << shader_size << '\n';
            break;
        }
        shader_file.seekg(0, std::ios::beg);
        std::vector<uint32_t> shader_code(static_cast<size_t>(shader_size) / 4);
        if (!shader_file.read(reinterpret_cast<char *>(shader_code.data()), shader_size)) {
            std::cerr << "Failed to read SPIR-V shader.\n";
            break;
        }

        VkShaderModuleCreateInfo shader_info{};
        shader_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        shader_info.codeSize = static_cast<size_t>(shader_size);
        shader_info.pCode = shader_code.data();
        if (!check_vk(vkCreateShaderModule(device, &shader_info, nullptr, &shader),
                      "vkCreateShaderModule")) break;

        VkDescriptorSetLayoutBinding binding{};
        binding.binding = 0;
        binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        binding.descriptorCount = 1;
        binding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        VkDescriptorSetLayoutCreateInfo descriptor_layout_info{};
        descriptor_layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        descriptor_layout_info.bindingCount = 1;
        descriptor_layout_info.pBindings = &binding;
        if (!check_vk(vkCreateDescriptorSetLayout(device, &descriptor_layout_info,
                                                   nullptr, &descriptor_layout),
                      "vkCreateDescriptorSetLayout")) break;

        VkPushConstantRange push_range{};
        push_range.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        push_range.offset = 0;
        push_range.size = sizeof(PushConstants);
        VkPipelineLayoutCreateInfo pipeline_layout_info{};
        pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pipeline_layout_info.setLayoutCount = 1;
        pipeline_layout_info.pSetLayouts = &descriptor_layout;
        pipeline_layout_info.pushConstantRangeCount = 1;
        pipeline_layout_info.pPushConstantRanges = &push_range;
        if (!check_vk(vkCreatePipelineLayout(device, &pipeline_layout_info, nullptr,
                                              &pipeline_layout),
                      "vkCreatePipelineLayout")) break;

        VkComputePipelineCreateInfo pipeline_info{};
        pipeline_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        pipeline_info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipeline_info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipeline_info.stage.module = shader;
        pipeline_info.stage.pName = "main";
        pipeline_info.layout = pipeline_layout;
        if (!check_vk(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1,
                                                &pipeline_info, nullptr, &pipeline),
                      "vkCreateComputePipelines")) break;

        VkDescriptorPoolSize pool_size{};
        pool_size.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        pool_size.descriptorCount = 1;
        VkDescriptorPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.maxSets = 1;
        pool_info.poolSizeCount = 1;
        pool_info.pPoolSizes = &pool_size;
        if (!check_vk(vkCreateDescriptorPool(device, &pool_info, nullptr,
                                              &descriptor_pool),
                      "vkCreateDescriptorPool")) break;

        VkDescriptorSetAllocateInfo set_allocation{};
        set_allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        set_allocation.descriptorPool = descriptor_pool;
        set_allocation.descriptorSetCount = 1;
        set_allocation.pSetLayouts = &descriptor_layout;
        if (!check_vk(vkAllocateDescriptorSets(device, &set_allocation, &descriptor_set),
                      "vkAllocateDescriptorSets")) break;

        VkDescriptorBufferInfo descriptor_buffer{};
        descriptor_buffer.buffer = buffer;
        descriptor_buffer.offset = 0;
        descriptor_buffer.range = buffer_size;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = descriptor_set;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &descriptor_buffer;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

        VkCommandPoolCreateInfo command_pool_info{};
        command_pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        command_pool_info.queueFamilyIndex = compute_family;
        if (!check_vk(vkCreateCommandPool(device, &command_pool_info, nullptr,
                                           &command_pool),
                      "vkCreateCommandPool")) break;

        VkCommandBufferAllocateInfo command_allocation{};
        command_allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        command_allocation.commandPool = command_pool;
        command_allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        command_allocation.commandBufferCount = 1;
        if (!check_vk(vkAllocateCommandBuffers(device, &command_allocation,
                                                &command_buffer),
                      "vkAllocateCommandBuffers")) break;

        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        if (!check_vk(vkBeginCommandBuffer(command_buffer, &begin),
                      "vkBeginCommandBuffer")) break;
        vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE,
                                pipeline_layout, 0, 1, &descriptor_set, 0, nullptr);
        const PushConstants params{add_value, count};
        vkCmdPushConstants(command_buffer, pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT,
                           0, sizeof(params), &params);
        vkCmdDispatch(command_buffer, (count + 63) / 64, 1, 1);
        if (!check_vk(vkEndCommandBuffer(command_buffer), "vkEndCommandBuffer")) break;

        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (!check_vk(vkCreateFence(device, &fence_info, nullptr, &fence),
                      "vkCreateFence")) break;

        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command_buffer;
        bool submit_ok = true;
        for (uint32_t dispatch = 0; dispatch < dispatch_count; ++dispatch) {
            if (!check_vk(vkQueueSubmit(queue, 1, &submit, fence), "vkQueueSubmit")) {
                submit_ok = false;
                break;
            }
            if (!check_vk(vkWaitForFences(device, 1, &fence, VK_TRUE,
                                          UINT64_MAX), "vkWaitForFences")) {
                submit_ok = false;
                break;
            }
            if (dispatch + 1 < dispatch_count &&
                !check_vk(vkResetFences(device, 1, &fence), "vkResetFences")) {
                submit_ok = false;
                break;
            }
        }
        if (!submit_ok) break;
        std::cout << "sync_mode: fence_wait" << '\n';

        if (!check_vk(vkMapMemory(device, memory, 0, buffer_size, 0, &mapped),
                      "vkMapMemory(readback)")) break;
        values = static_cast<float *>(mapped);
        bool values_ok = true;
        std::cout << "dispatch_count: " << dispatch_count << '\n';
        for (uint32_t i = 0; i < count; ++i) {
            const float expected = static_cast<float>(i) + add_value * dispatch_count;
            const bool match = std::fabs(values[i] - expected) <= 0.0001f;
            values_ok = values_ok && match;
            std::cout << "out[" << i << "]=" << values[i]
                      << " expected=" << expected
                      << " " << (match ? "OK" : "MISMATCH") << '\n';
        }
        vkUnmapMemory(device, memory);
        passed = values_ok;
        std::cout << "result: " << (passed ? "GPU_COMPUTE_PASS" : "GPU_COMPUTE_FAIL")
                  << '\n';
    } while (false);

    if (device != VK_NULL_HANDLE) vkDeviceWaitIdle(device);
    if (device != VK_NULL_HANDLE && fence != VK_NULL_HANDLE)
        vkDestroyFence(device, fence, nullptr);
    if (device != VK_NULL_HANDLE && command_pool != VK_NULL_HANDLE)
        vkDestroyCommandPool(device, command_pool, nullptr);
    if (device != VK_NULL_HANDLE && descriptor_pool != VK_NULL_HANDLE)
        vkDestroyDescriptorPool(device, descriptor_pool, nullptr);
    if (device != VK_NULL_HANDLE && pipeline != VK_NULL_HANDLE)
        vkDestroyPipeline(device, pipeline, nullptr);
    if (device != VK_NULL_HANDLE && pipeline_layout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
    if (device != VK_NULL_HANDLE && descriptor_layout != VK_NULL_HANDLE)
        vkDestroyDescriptorSetLayout(device, descriptor_layout, nullptr);
    if (device != VK_NULL_HANDLE && shader != VK_NULL_HANDLE)
        vkDestroyShaderModule(device, shader, nullptr);
    if (device != VK_NULL_HANDLE && buffer != VK_NULL_HANDLE)
        vkDestroyBuffer(device, buffer, nullptr);
    if (device != VK_NULL_HANDLE && memory != VK_NULL_HANDLE)
        vkFreeMemory(device, memory, nullptr);
    if (device != VK_NULL_HANDLE) vkDestroyDevice(device, nullptr);
    if (instance != VK_NULL_HANDLE) vkDestroyInstance(instance, nullptr);

    return passed ? 0 : 1;
}
