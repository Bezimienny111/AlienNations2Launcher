#define VK_USE_PLATFORM_WIN32_KHR
#define VOLK_IMPLEMENTATION
#include <volk.h>
#include "../window_target.h"
#include "shaders.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>

namespace an2 {
namespace {
constexpr VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
constexpr VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr VkImageSubresourceLayers layer{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
constexpr auto stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
struct Settings { float width, height; Operation color, alpha; };
static_assert(sizeof(Settings) == 16);

void verify(VkResult result) {
    if (result != VK_SUCCESS)
        throw std::runtime_error("Vulkan VkResult " + std::to_string(result));
}

template<class T, class Query>
auto list(Query query) {
    UINT count = 0;
    verify(query(&count, nullptr));
    std::vector<T> values(count);
    verify(query(&count, values.data()));
    values.resize(count);
    return values;
}

struct Context {
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkDevice device{};
    VkQueue queue{};
    UINT family{};
    bool canDisableExclusive{};
    VkPhysicalDeviceMemoryProperties memory{};

    ~Context() {
        if (device) vkDestroyDevice(device, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    VkDeviceMemory allocate(VkMemoryRequirements requirements, VkMemoryPropertyFlags flags) {
        for (UINT i = 0; i < memory.memoryTypeCount; ++i) {
            if (!(requirements.memoryTypeBits & (1u << i)) ||
                (memory.memoryTypes[i].propertyFlags & flags) != flags) continue;
            VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            info.allocationSize = requirements.size;
            info.memoryTypeIndex = i;
            VkDeviceMemory result;
            verify(vkAllocateMemory(device, &info, nullptr, &result));
            return result;
        }
        throw std::runtime_error("Vulkan memory type unavailable");
    }

    void createInstance() {
        static const auto loader = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        static const auto proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
            loader ? GetProcAddress(loader, "vkGetInstanceProcAddr") : nullptr);
        if (!proc) throw std::runtime_error("Missing 32-bit Vulkan loader");
        volkInitializeCustom(proc);
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "AN2 Vulkan";
        app.apiVersion = VK_API_VERSION_1_3;
        const char* extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
                                    VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME};
        const auto available = list<VkExtensionProperties>([](UINT* n, VkExtensionProperties* p) {
            return vkEnumerateInstanceExtensionProperties(nullptr, n, p);
        });
        canDisableExclusive = std::ranges::any_of(available, [](const auto& e) {
            return !strcmp(e.extensionName, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
        });
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo = &app;
        ci.enabledExtensionCount = canDisableExclusive ? 3 : 2;
        ci.ppEnabledExtensionNames = extensions;
        verify(vkCreateInstance(&ci, nullptr, &instance));
        volkLoadInstance(instance);
    }

    void select(VkSurfaceKHR surface) {
        const char* extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME,
                                    VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME};
        auto devices = list<VkPhysicalDevice>([&](UINT* n, VkPhysicalDevice* p) {
            return vkEnumeratePhysicalDevices(instance, n, p);
        });
        for (auto candidate : devices) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(candidate, &props);
            if (props.apiVersion < VK_API_VERSION_1_3) continue;
            auto supported = list<VkExtensionProperties>([&](UINT* n, VkExtensionProperties* p) {
                return vkEnumerateDeviceExtensionProperties(candidate, nullptr, n, p);
            });
            const auto supports = [&](const char* name) {
                return std::ranges::any_of(supported, [&](const auto& e) { return !strcmp(e.extensionName, name); });
            };
            if (!supports(extensions[0]) || !supports(extensions[1])) continue;
            VkPhysicalDeviceDynamicRenderingFeatures dynamic{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
            VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &dynamic};
            vkGetPhysicalDeviceFeatures2(candidate, &features);
            if (!dynamic.dynamicRendering) continue;
            UINT count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());
            for (family = 0; family < count; ++family) {
                VkBool32 present = false;
                verify(vkGetPhysicalDeviceSurfaceSupportKHR(candidate, family, surface, &present));
                if (!present || !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
                float priority = 1;
                VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
                q.queueFamilyIndex = family;
                q.queueCount = 1;
                q.pQueuePriorities = &priority;
                VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &dynamic};
                ci.queueCreateInfoCount = 1;
                ci.pQueueCreateInfos = &q;
                canDisableExclusive = canDisableExclusive && supports(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME);
                ci.enabledExtensionCount = canDisableExclusive ? 3 : 2;
                ci.ppEnabledExtensionNames = extensions;
                verify(vkCreateDevice(candidate, &ci, nullptr, &device));
                gpu = candidate;
                vkGetDeviceQueue(device, family, 0, &queue);
                vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
                return;
            }
        }
        throw std::runtime_error("Vulkan 1.3, dynamic rendering and VK_KHR_push_descriptor required");
    }
};

struct Buffer {
    VkDevice device{};
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    BYTE* data{};
    size_t size{}, used{};

    void create(Context& ctx, size_t bytes, VkBufferUsageFlags usage) {
        device = ctx.device;
        size = bytes;
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        verify(vkCreateBuffer(device, &info, nullptr, &buffer));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device, buffer, &req);
        memory = ctx.allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        verify(vkBindBufferMemory(device, buffer, memory, 0));
        void* mapped;
        verify(vkMapMemory(device, memory, 0, size, 0, &mapped));
        data = static_cast<BYTE*>(mapped);
    }
    ~Buffer() {
        if (data) vkUnmapMemory(device, memory);
        if (buffer) vkDestroyBuffer(device, buffer, nullptr);
        if (memory) vkFreeMemory(device, memory, nullptr);
    }
};

void transition(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = colorRange;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &barrier);
}
}

struct VulkanImage {
    std::shared_ptr<Context> owner;
    VkImage image{};
    VkImageView view{};
    VkDeviceMemory memory{};
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkExtent3D extent{};
    PixelFormat source{};

    void change(VkCommandBuffer cmd, VkImageLayout next) {
        transition(cmd, image, layout, next);
        layout = next;
    }
    ~VulkanImage() {
        auto d = owner->device;
        if (view) vkDestroyImageView(d, view, nullptr);
        if (image) vkDestroyImage(d, image, nullptr);
        if (memory) vkFreeMemory(d, memory, nullptr);
    }
};

struct VulkanDevice {
    std::shared_ptr<Context> ctx = std::make_shared<Context>();
    VkDevice d{};
    VkSurfaceKHR surface{};
    VkSwapchainKHR chain{};
    VkExtent2D extent{};
    bool vsync{};
    VkPresentModeKHR fast = VK_PRESENT_MODE_FIFO_KHR;
    std::vector<VkImage> images;
    VkFence acquired{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkDescriptorSetLayout descriptors{};
    VkPipelineLayout layout{};
    VkPipeline pipelines[4]{};
    VkSampler samplers[4]{};
    Buffer indices;
    std::vector<std::unique_ptr<Buffer>> buffers;
    std::vector<Texture> retained;
    bool recording{}, rendering{};

    ~VulkanDevice() {
        if (d) {
            vkDeviceWaitIdle(d);
            vkDestroyCommandPool(d, pool, nullptr);
            vkDestroyFence(d, acquired, nullptr);
            for (auto pipeline : pipelines) vkDestroyPipeline(d, pipeline, nullptr);
            for (auto sampler : samplers) vkDestroySampler(d, sampler, nullptr);
            vkDestroyPipelineLayout(d, layout, nullptr);
            vkDestroyDescriptorSetLayout(d, descriptors, nullptr);
            vkDestroySwapchainKHR(d, chain, nullptr);
        }
        if (surface) vkDestroySurfaceKHR(ctx->instance, surface, nullptr);
    }

    void init(HWND window) {
        ctx->createInstance();
        VkWin32SurfaceCreateInfoKHR surfaceInfo{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        surfaceInfo.hinstance = GetModuleHandleW(nullptr);
        surfaceInfo.hwnd = window;
        verify(vkCreateWin32SurfaceKHR(ctx->instance, &surfaceInfo, nullptr, &surface));
        ctx->select(surface);
        d = ctx->device;
        const auto formats = list<VkSurfaceFormatKHR>([&](UINT* n, VkSurfaceFormatKHR* p) {
            return vkGetPhysicalDeviceSurfaceFormatsKHR(ctx->gpu, surface, n, p);
        });
        if (!std::ranges::any_of(formats, [](auto f) {
            return f.format == format && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        })) throw std::runtime_error("Vulkan BGRA8 presentation unavailable");
        const auto modes = list<VkPresentModeKHR>([&](UINT* n, VkPresentModeKHR* p) {
            return vkGetPhysicalDeviceSurfacePresentModesKHR(ctx->gpu, surface, n, p);
        });
        for (auto mode : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::ranges::find(modes, mode) != modes.end()) fast = mode;
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        verify(vkCreateFence(d, &fence, nullptr, &acquired));
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cp.queueFamilyIndex = ctx->family;
        verify(vkCreateCommandPool(d, &cp, nullptr, &pool));
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = pool;
        alloc.commandBufferCount = 1;
        verify(vkAllocateCommandBuffers(d, &alloc, &cmd));
        createPipelines();
    }

    void createPipelines() {
        VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                             VK_SHADER_STAGE_FRAGMENT_BIT};
        VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
        set.bindingCount = 1;
        set.pBindings = &binding;
        verify(vkCreateDescriptorSetLayout(d, &set, nullptr, &descriptors));
        VkPushConstantRange constants{stages, 0, sizeof(Settings)};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount = li.pushConstantRangeCount = 1;
        li.pSetLayouts = &descriptors;
        li.pPushConstantRanges = &constants;
        verify(vkCreatePipelineLayout(d, &li, nullptr, &layout));

        VkShaderModuleCreateInfo code[] = {
            {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(vertexCode), vertexCode},
            {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(fragmentCode), fragmentCode}};
        VkPipelineShaderStageCreateInfo shaders[] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, {}, "main"},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, {}, "main"}};
        struct Modules {
            VkDevice device;
            VkPipelineShaderStageCreateInfo* shaders;
            ~Modules() {
                for (int i = 0; i < 2; ++i) vkDestroyShaderModule(device, shaders[i].module, nullptr);
            }
        } modules{d, shaders};
        for (int i = 0; i < 2; ++i)
            verify(vkCreateShaderModule(d, &code[i], nullptr, &shaders[i].module));

        VkVertexInputBindingDescription vertex{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attributes[] = {
            {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {1, 0, VK_FORMAT_R8G8B8A8_UNORM, 16},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, 20}};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &vertex;
        input.vertexAttributeDescriptionCount = std::size(attributes);
        input.pVertexAttributeDescriptions = attributes;
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable = VK_TRUE;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.colorWriteMask = 15;
        VkPipelineColorBlendStateCreateInfo color{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        color.attachmentCount = 1;
        color.pAttachments = &blend;
        VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = std::size(states);
        dynamic.pDynamicStates = states;
        VkPipelineRenderingCreateInfo output{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        output.colorAttachmentCount = 1;
        output.pColorAttachmentFormats = &format;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &output};
        info.stageCount = std::size(shaders);
        info.pStages = shaders;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &vp;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &samples;
        info.pColorBlendState = &color;
        info.pDynamicState = &dynamic;
        info.layout = layout;
        for (UINT i = 0; i < 4; ++i) {
            blend.srcColorBlendFactor = (i & 1) ? VK_BLEND_FACTOR_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
            blend.dstColorBlendFactor = (i & 2) ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ZERO;
            verify(vkCreateGraphicsPipelines(d, {}, 1, &info, nullptr, &pipelines[i]));
            VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sampler.minFilter = sampler.magFilter = (i & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            sampler.addressModeU = sampler.addressModeV = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                                                                   : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            verify(vkCreateSampler(d, &sampler, nullptr, &samplers[i]));
        }
    }

    Texture image(UINT w, UINT h, VkImageUsageFlags usage) {
        auto result = std::make_shared<VulkanImage>();
        result->owner = ctx;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = format;
        ci.extent = result->extent = {w, h, 1};
        ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = usage;
        verify(vkCreateImage(d, &ci, nullptr, &result->image));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(d, result->image, &req);
        result->memory = ctx->allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        verify(vkBindImageMemory(d, result->image, result->memory, 0));
        if (usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) {
            VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.image = result->image;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = format;
            vi.subresourceRange = colorRange;
            verify(vkCreateImageView(d, &vi, nullptr, &result->view));
        }
        return result;
    }

    // Recorded transfers and draws keep distinct slices until the queue finishes.
    Buffer& reserve(size_t bytes) {
        for (auto& b : buffers) if (b->size - b->used >= bytes) return *b;
        auto b = std::make_unique<Buffer>();
        b->create(*ctx, std::max<size_t>(4*1024*1024, bytes),
                  VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        return *buffers.emplace_back(std::move(b));
    }

    void record() {
        if (recording) return;
        verify(vkResetCommandPool(d, pool, 0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        verify(vkBeginCommandBuffer(cmd, &begin));
        recording = true;
    }

    void stopRendering() {
        if (rendering) vkCmdEndRendering(cmd);
        rendering = false;
    }

    void render(VulkanImage& target, bool clear) {
        if (rendering) return;
        record();
        target.change(cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = target.view;
        color.imageLayout = target.layout;
        color.loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.clearValue.color.float32[3] = 1;
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        info.renderArea.extent = {target.extent.width, target.extent.height};
        info.layerCount = info.colorAttachmentCount = 1;
        info.pColorAttachments = &color;
        vkCmdBeginRendering(cmd, &info);
        rendering = true;
    }

    void submit() {
        if (!recording) return;
        stopRendering();
        verify(vkEndCommandBuffer(cmd));
        VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        info.commandBufferCount = 1;
        info.pCommandBuffers = &cmd;
        verify(vkQueueSubmit(ctx->queue, 1, &info, {}));
        verify(vkQueueWaitIdle(ctx->queue));
        recording = false;
        retained.clear();
        for (auto& b : buffers) b->used = 0;
    }

    void read(VulkanImage& image, void* dest) {
        Buffer buffer;
        const size_t bytes = image.extent.width * image.extent.height * 4;
        buffer.create(*ctx, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        record();
        stopRendering();
        image.change(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy copy{0, 0, 0, layer, {}, image.extent};
        vkCmdCopyImageToBuffer(cmd, image.image, image.layout, buffer.buffer, 1, &copy);
        submit();
        std::memcpy(dest, buffer.data, bytes);
    }

    void resetChain() {
        verify(vkDeviceWaitIdle(d));
        vkDestroySwapchainKHR(d, chain, nullptr);
        chain = {};
    }

    bool swapchain(VulkanImage& source, bool sync) {
        if (chain && vsync == sync && extent.width == source.extent.width &&
            extent.height == source.extent.height) return true;
        if (chain) resetChain();
        VkSurfaceCapabilitiesKHR caps;
        verify(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx->gpu, surface, &caps));
        if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT))
            throw std::runtime_error("Vulkan surface cannot receive transfers");
        extent = {source.extent.width, source.extent.height};
        if (caps.currentExtent.width != UINT_MAX && (caps.currentExtent.width != extent.width ||
            caps.currentExtent.height != extent.height)) return false;
        VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        // Keep the Win32 F9 popup composited above the borderless game.
        VkSurfaceFullScreenExclusiveInfoEXT policy{VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT};
        policy.fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT;
        if (ctx->canDisableExclusive) ci.pNext = &policy;
        ci.surface = surface;
        ci.minImageCount = std::max(3u, caps.minImageCount);
        if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
        ci.imageFormat = format;
        ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        ci.imageExtent = extent;
        ci.imageArrayLayers = 1;
        ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ci.preTransform = caps.currentTransform;
        ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        ci.presentMode = sync ? VK_PRESENT_MODE_FIFO_KHR : fast;
        ci.clipped = VK_TRUE;
        verify(vkCreateSwapchainKHR(d, &ci, nullptr, &chain));
        images = list<VkImage>([&](UINT* n, VkImage* p) { return vkGetSwapchainImagesKHR(d, chain, n, p); });
        vsync = sync;
        return true;
    }

    void present(VulkanImage& source, bool sync) {
        if (!swapchain(source, sync)) { submit(); return; }
        UINT i;
        auto result = vkAcquireNextImageKHR(d, chain, 250000000, {}, acquired, &i);
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_TIMEOUT) {
            submit();
            if (result == VK_ERROR_OUT_OF_DATE_KHR) resetChain();
            return;
        }
        if (result != VK_SUBOPTIMAL_KHR) verify(result);
        verify(vkWaitForFences(d, 1, &acquired, VK_TRUE, UINT64_MAX));
        verify(vkResetFences(d, 1, &acquired));
        record();
        source.change(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        transition(cmd, images[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageCopy copy{layer, {}, layer, {}, source.extent};
        vkCmdCopyImage(cmd, source.image, source.layout, images[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        transition(cmd, images[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        submit();
        VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        info.swapchainCount = 1;
        info.pSwapchains = &chain;
        info.pImageIndices = &i;
        result = vkQueuePresentKHR(ctx->queue, &info);
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) resetChain();
        else verify(result);
    }
};

WindowTarget::WindowTarget(HWND window) : window_(window), device_(std::make_unique<Device>()) {
    if (!IsWindow(window)) throw std::invalid_argument("Invalid window");
    device_->init(window);
}

WindowTarget::~WindowTarget() = default;
bool WindowTarget::exclusive() const { return false; }
bool WindowTarget::setExclusive(bool enabled, UINT, UINT) { return !enabled; }

RenderTarget* WindowTarget::acquire() {
    RECT area{};
    if (!GetClientRect(window_, &area)) throw std::invalid_argument("Invalid window");
    if (!area.right || !area.bottom || IsIconic(window_)) return nullptr;
    if (width_ != UINT(area.right) || height_ != UINT(area.bottom)) {
        if (target_) device_->submit();
        target_ = device_->image(area.right, area.bottom,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        width_ = area.right;
        height_ = area.bottom;
    }
    return target_.get();
}

HRESULT WindowTarget::present(UINT interval) {
    if (!target_) return S_FALSE;
    device_->present(*target_, interval != 0);
    return S_OK;
}

bool WindowTarget::refreshMenuBackground() {
    if (!target_ || !device_->chain || device_->rendering || IsIconic(window_)) return false;
    device_->present(*target_, device_->vsync);
    return true;
}

Renderer::Renderer(Device* device) : device_(device) {
    if (!device) throw std::invalid_argument("Missing device");
    pending_.reserve(capacity);
    if (!device->indices.buffer) {
        device->indices.create(*device->ctx, capacity*6*sizeof(uint16_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        auto* order = reinterpret_cast<uint16_t*>(device->indices.data);
        constexpr uint16_t fan[] = {0, 1, 2, 0, 2, 3};
        for (UINT i = 0; i < capacity; ++i)
            for (UINT j = 0; j < 6; ++j) order[6*i+j] = uint16_t(4*i + fan[j]);
    }
}

static void uploadPixels(VulkanDevice& gpu, const Texture& texture, UINT pitch,
                         std::span<const uint16_t> pixels) {
    const UINT width = texture->extent.width, height = texture->extent.height;
    const size_t bytes = size_t(width)*height*4;
    auto& buffer = gpu.reserve(bytes);
    auto* out = reinterpret_cast<uint32_t*>(buffer.data + buffer.used);
    for (UINT y = 0; y < height; ++y) {
        const auto* row = pixels.data() + y*(pitch/2);
        if (texture->source == argb4444) {
            for (UINT x = 0; x < width; ++x) {
                const UINT p = row[x];
                *out++ = ((p & 15) | ((p & 0xf0) << 4) | ((p & 0xf00) << 8) | ((p & 0xf000) << 12))*17u;
            }
        } else {
            for (UINT x = 0; x < width; ++x) {
                const UINT p = row[x], r = p >> 11, g = (p >> 5) & 63, b = p & 31;
                *out++ = 0xff000000u | (((r*255+15)/31) << 16) | (((g*255+31)/63) << 8) | ((b*255+15)/31);
            }
        }
    }
    gpu.record();
    gpu.stopRendering();
    gpu.retained.push_back(texture);
    texture->change(gpu.cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy copy{buffer.used, 0, 0, layer, {}, texture->extent};
    vkCmdCopyBufferToImage(gpu.cmd, buffer.buffer, texture->image, texture->layout, 1, &copy);
    texture->change(gpu.cmd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    buffer.used += bytes;
}

Texture Renderer::upload(UINT w, UINT h, UINT pitch, PixelFormat source,
                         std::span<const uint16_t> pixels) const {
    validatePixels(w, h, pitch, source, pixels);
    if (w > 16384 || h > 16384) throw std::invalid_argument("Invalid texture extent");
    auto texture = device_->image(w, h, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    texture->source = source;
    uploadPixels(*device_, texture, pitch, pixels);
    return texture;
}

void Renderer::update(const Texture& texture, UINT pitch, std::span<const uint16_t> pixels) {
    if (!texture || texture->owner != device_->ctx) throw std::invalid_argument("Invalid texture");
    validatePixels(texture->extent.width, texture->extent.height, pitch, texture->source, pixels);
    if (texture_ == texture) flush();
    uploadPixels(*device_, texture, pitch, pixels);
}

void Renderer::begin(RenderTarget* target, View view) {
    if (active_) throw std::logic_error("Frame already started");
    if (!target || target->owner != device_->ctx || !view.width || !view.height ||
        !view.pixelsX || !view.pixelsY) throw std::invalid_argument("Invalid frame");
    target_ = target;
    view_ = view;
    draws_ = 0;
    device_->render(*target_, true);
    active_ = true;
    clip(0, 0, view.width, view.height);
}

void Renderer::setScissor(RECT rect) { scissor_ = rect; }

void Renderer::flush() {
    if (pending_.empty()) return;
    auto& gpu = *device_;
    gpu.render(*target_, false);
    gpu.retained.push_back(texture_);
    const size_t bytes = pending_.size()*sizeof(Quad);
    auto& buffer = gpu.reserve(bytes);
    const VkDeviceSize offset = buffer.used;
    std::memcpy(buffer.data + buffer.used, pending_.data(), bytes);
    buffer.used += bytes;
    const auto cmd = gpu.cmd;
    const auto pipeline = gpu.pipelines[UINT(state_.sourceAlpha) + 2*UINT(state_.inverseSourceAlpha)];
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    const VkViewport vp{float(view_.x), float(view_.y), float(view_.pixelsX), float(view_.pixelsY), 0, 1};
    const VkRect2D rect{{scissor_.left, scissor_.top},
                        {UINT(scissor_.right-scissor_.left), UINT(scissor_.bottom-scissor_.top)}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &rect);
    vkCmdBindVertexBuffers(cmd, 0, 1, &buffer.buffer, &offset);
    vkCmdBindIndexBuffer(cmd, gpu.indices.buffer, 0, VK_INDEX_TYPE_UINT16);
    const Settings settings{float(view_.width), float(view_.height), state_.color, state_.alpha};
    vkCmdPushConstants(cmd, gpu.layout, stages, 0, sizeof(settings), &settings);
    const auto sampler = gpu.samplers[UINT(state_.linear) + 2*UINT(state_.wrap)];
    VkDescriptorImageInfo image{sampler, texture_->view, texture_->layout};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gpu.layout, 0, 1, &write);
    vkCmdDrawIndexed(cmd, UINT(pending_.size())*6, 1, 0, 0, 0);
    ++draws_;
    pending_.clear();
}

void Renderer::captureScene(Scene& scene) {
    flush();
    auto& gpu = *device_;
    // A thumbnail readback can submit the current buffer halfway through a frame.
    gpu.record();
    gpu.stopRendering();
    auto extent = target_->extent;
    if (!scene || scene->extent.width != extent.width || scene->extent.height != extent.height)
        scene = gpu.image(extent.width, extent.height, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    gpu.retained.push_back(scene);
    target_->change(gpu.cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    scene->change(gpu.cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy copy{layer, {}, layer, {}, extent};
    vkCmdCopyImage(gpu.cmd, target_->image, target_->layout, scene->image, scene->layout, 1, &copy);
}

void Renderer::readScene565(const Scene& scene, View view, std::span<uint16_t> pixels) {
    if (!scene || view.x + view.pixelsX > scene->extent.width || view.y + view.pixelsY > scene->extent.height ||
        pixels.size() != size_t(view.width)*view.height) throw std::invalid_argument("Invalid scene readback");
    std::vector<uint32_t> bgra(size_t(scene->extent.width)*scene->extent.height);
    device_->read(*scene, bgra.data());
    convertScene565(reinterpret_cast<const BYTE*>(bgra.data()), scene->extent.width*4, true, view, pixels);
}

UINT Renderer::end() {
    if (!active_) throw std::logic_error("Frame not started");
    flush();
    device_->stopRendering();
    texture_.reset();
    active_ = false;
    return draws_;
}
}
