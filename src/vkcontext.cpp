#include "vkcontext.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include <cstring>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <functional>
#include <algorithm>
#include <cstdlib>

namespace {

const char* vkResStr(VkResult r) {
    switch (r) {
        case VK_SUCCESS: return "VK_SUCCESS";
        case VK_NOT_READY: return "VK_NOT_READY";
        case VK_TIMEOUT: return "VK_TIMEOUT";
        case VK_EVENT_SET: return "VK_EVENT_SET";
        case VK_EVENT_RESET: return "VK_EVENT_RESET";
        case VK_INCOMPLETE: return "VK_INCOMPLETE";
        case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
        case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
        case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
        case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
        case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
        case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
        default: return "VK_ERROR(other)";
    }
}

#define VK_CHECK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { \
    fprintf(stderr, "Vulkan error %s at %s:%d\n", vkResStr(r_), __FILE__, __LINE__); return false; } } while (0)
#define VK_CHECK_V(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { \
    fprintf(stderr, "Vulkan error %s at %s:%d\n", vkResStr(r_), __FILE__, __LINE__); } } while (0)

uint32_t findMemoryType(VkPhysicalDevice phys, uint32_t typeFilter, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((typeFilter & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    return ~0u;
}

bool createBufferOn(VkPhysicalDevice phys, VkDevice dev, VkDeviceSize size, VkBufferUsageFlags usage,
                    VkMemoryPropertyFlags memProps, VkBuffer* buf, VkDeviceMemory* mem) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_CHECK(vkCreateBuffer(dev, &bi, nullptr, buf));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, *buf, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(phys, req.memoryTypeBits, memProps);
    if (ai.memoryTypeIndex == ~0u) { fprintf(stderr, "no memory type\n"); return false; }
    VK_CHECK(vkAllocateMemory(dev, &ai, nullptr, mem));
    VK_CHECK(vkBindBufferMemory(dev, *buf, *mem, 0));
    return true;
}

VkImageAspectFlags aspectFor(VkFormat f) {
    return (f == VK_FORMAT_D32_SFLOAT || f == VK_FORMAT_D32_SFLOAT_S8_UINT ||
            f == VK_FORMAT_D24_UNORM_S8_UINT)
               ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

bool createImageOn(VkPhysicalDevice phys, VkDevice dev, VkFormat fmt, VkExtent2D ext, int mips,
                   VkImageUsageFlags usage, VkImage* img, VkDeviceMemory* mem, VkImageView* view) {
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = fmt;
    ii.extent = {ext.width, ext.height, 1};
    ii.mipLevels = (uint32_t)mips;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(vkCreateImage(dev, &ii, nullptr, img));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, *img, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(phys, req.memoryTypeBits,
                                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == ~0u) { fprintf(stderr, "no device memory\n"); return false; }
    VK_CHECK(vkAllocateMemory(dev, &ai, nullptr, mem));
    VK_CHECK(vkBindImageMemory(dev, *img, *mem, 0));
    if (view) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = *img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt;
        vi.subresourceRange = {aspectFor(fmt), 0, (uint32_t)mips, 0, 1};
        VK_CHECK(vkCreateImageView(dev, &vi, nullptr, view));
    }
    return true;
}

// One-shot command buffer submit (uploads at init time).
bool oneShotSubmit(VkDevice dev, VkQueue queue, uint32_t family,
                   const std::function<void(VkCommandBuffer)>& fn) {
    VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    ci.queueFamilyIndex = family;
    VkCommandPool pool;
    VK_CHECK(vkCreateCommandPool(dev, &ci, nullptr, &pool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd;
    VK_CHECK(vkAllocateCommandBuffers(dev, &ai, &cmd));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cmd, &bi));
    fn(cmd);
    VK_CHECK(vkEndCommandBuffer(cmd));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    VK_CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
    VK_CHECK(vkQueueWaitIdle(queue));
    vkFreeCommandBuffers(dev, pool, 1, &cmd);
    vkDestroyCommandPool(dev, pool, nullptr);
    return true;
}

} // namespace

std::vector<char> VkContext::readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

bool VkContext::init(SDL_Window* window, const char* /*title*/) {
    win = window;

    uint32_t extCount = 0;
    const char* const* extNames = SDL_Vulkan_GetInstanceExtensions(&extCount);
    std::vector<const char*> exts(extNames, extNames + extCount);
    exts.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.enabledExtensionCount = (uint32_t)exts.size();
    ici.ppEnabledExtensionNames = exts.data();
    VK_CHECK(vkCreateInstance(&ici, nullptr, &inst));
    if (!SDL_Vulkan_CreateSurface(win, inst, nullptr, &surface)) { fprintf(stderr, "surface: %s\n", SDL_GetError()); return false; }

    uint32_t ndev = 0;
    vkEnumeratePhysicalDevices(inst, &ndev, nullptr);
    std::vector<VkPhysicalDevice> devs(ndev);
    vkEnumeratePhysicalDevices(inst, &ndev, devs.data());
    int bestScore = -1;
    for (auto d : devs) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(d, &p);
        int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2
                  : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 0;
        if (score > bestScore) { bestScore = score; phys = d; }
    }
    if (phys == VK_NULL_HANDLE) { fprintf(stderr, "no vulkan device\n"); return false; }

    uint32_t qCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &qCount, nullptr);
    std::vector<VkQueueFamilyProperties> qprops(qCount);
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &qCount, qprops.data());
    for (uint32_t i = 0; i < qCount; i++) {
        if (!(qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(phys, i, surface, &present);
        if (present) { queueFamily = i; break; }
    }
    if (queueFamily >= qCount) { fprintf(stderr, "no present-capable queue\n"); return false; }

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    const char* devExts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = devExts;
    VK_CHECK(vkCreateDevice(phys, &dci, nullptr, &dev));
    vkGetDeviceQueue(dev, queueFamily, 0, &queue);

    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VK_CHECK(vkCreateSemaphore(dev, &si, nullptr, &acquireSem));
    renderDone.resize(kMaxFrames);
    fences.resize(kMaxFrames);
    for (uint32_t i = 0; i < kMaxFrames; i++) {
        VK_CHECK(vkCreateSemaphore(dev, &si, nullptr, &renderDone[i]));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VK_CHECK(vkCreateFence(dev, &fi, nullptr, &fences[i]));
    }

    VkAttachmentDescription atts[2] = {};
    atts[0].format = colorFormat;
    atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
    atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    atts[0].finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    atts[1].format = VK_FORMAT_D32_SFLOAT;
    atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
    atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &colorRef;
    sub.pDepthStencilAttachment = &depthRef;
    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo rpci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpci.attachmentCount = 2;
    rpci.pAttachments = atts;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 1;
    rpci.pDependencies = &dep;
    VK_CHECK(vkCreateRenderPass(dev, &rpci, nullptr, &pass_));

    VkDescriptorSetLayoutBinding dsl[2] = {};
    dsl[0].binding = 0;
    dsl[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    dsl[0].descriptorCount = 1;
    dsl[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    dsl[1].binding = 1;
    dsl[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    dsl[1].descriptorCount = 1;
    dsl[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dslic{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslic.bindingCount = 2;
    dslic.pBindings = dsl;
    VK_CHECK(vkCreateDescriptorSetLayout(dev, &dslic, nullptr, &dsLayout_));
    if (!makePipelineLayout()) return false;

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 16.0f;
    VK_CHECK(vkCreateSampler(dev, &sci, nullptr, &sampler_));

    uboBufs.resize(kMaxFrames);
    uboMem.resize(kMaxFrames);
    uboMapped.resize(kMaxFrames);
    for (uint32_t i = 0; i < kMaxFrames; i++) {
        if (!createBufferOn(phys, dev, sizeof(FrameData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            &uboBufs[i], &uboMem[i])) return false;
        VK_CHECK(vkMapMemory(dev, uboMem[i], 0, sizeof(FrameData), 0, &uboMapped[i]));
    }
    {
        VkDescriptorPoolSize ps[2] = {};
        ps[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        ps[0].descriptorCount = kMaxFrames;
        ps[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        ps[1].descriptorCount = kMaxFrames;
        VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pci.maxSets = kMaxFrames;
        pci.poolSizeCount = 2;
        pci.pPoolSizes = ps;
        VK_CHECK(vkCreateDescriptorPool(dev, &pci, nullptr, &descPool));
        descSets.resize(kMaxFrames);
        VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        sa.descriptorPool = descPool;
        sa.descriptorSetCount = 1;
        sa.pSetLayouts = &dsLayout_;
        for (uint32_t i = 0; i < kMaxFrames; i++)
            VK_CHECK(vkAllocateDescriptorSets(dev, &sa, &descSets[i]));
        // Bind the per-frame UBOs now; the atlas sampler is bound in setAtlas().
        for (uint32_t i = 0; i < kMaxFrames; i++) {
            VkDescriptorBufferInfo bi{uboBufs[i], 0, sizeof(FrameData)};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = descSets[i];
            w.dstBinding = 0;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            w.pBufferInfo = &bi;
            vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
        }
    }
    pipelineCache = VK_NULL_HANDLE; // DEBUG

    if (!createSwapchain()) return false;
    return true;
}

bool VkContext::makePipelineLayout() {
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    if (!getenv("M8B_NODESC")) {
        VkPushConstantRange pc{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(PushConstants)};
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &dsLayout_;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pc;
    }
    VK_CHECK(vkCreatePipelineLayout(dev, &plci, nullptr, &layout_));
    return true;
}

bool VkContext::createSwapchain() {
    uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &fmtCount, fmts.data());
    for (auto& f : fmts)
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM) colorFormat = f.format;

    uint32_t modeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &modeCount, nullptr);
    std::vector<VkPresentModeKHR> modes(modeCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &modeCount, modes.data());
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR; // DEBUG: force FIFO
    (void)modes;

    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps);
    uint32_t upper = caps.maxImageCount > 0 ? caps.maxImageCount : 8u;
    uint32_t nImages = std::clamp(caps.minImageCount + 1, caps.minImageCount, upper);
    if (nImages < 2) nImages = 2;

    VkExtent2D ext = caps.currentExtent;
    if (ext.width == UINT32_MAX) {
        int w, h;
        SDL_GetWindowSizeInPixels(win, &w, &h);
        ext.width = (uint32_t)std::max(1, w);
        ext.height = (uint32_t)std::max(1, h);
    }
    extent = ext;

    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = surface;
    sci.minImageCount = nImages;
    sci.imageFormat = colorFormat;
    sci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    sci.imageExtent = extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT; // DEBUG
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = presentMode;
    sci.clipped = VK_TRUE;
    sci.oldSwapchain = swap;
    VK_CHECK(vkCreateSwapchainKHR(dev, &sci, nullptr, &swap));

    vkGetSwapchainImagesKHR(dev, swap, &frameCount, nullptr);
    images.resize(frameCount);
    vkGetSwapchainImagesKHR(dev, swap, &frameCount, images.data());
    imgViews.resize(frameCount);
    for (uint32_t i = 0; i < frameCount; i++) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = images[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = colorFormat;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_CHECK(vkCreateImageView(dev, &vi, nullptr, &imgViews[i]));
    }

    if (!createImageOn(phys, dev, VK_FORMAT_D32_SFLOAT, extent, 1,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                       &depthImage, &depthMem, &depthView)) return false;

    framebuffers.resize(frameCount);
    for (uint32_t i = 0; i < frameCount; i++) {
        VkImageView attachments[2] = {imgViews[i], depthView};
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = pass_;
        fi.attachmentCount = 2;
        fi.pAttachments = attachments;
        fi.width = extent.width;
        fi.height = extent.height;
        fi.layers = 1;
        VK_CHECK(vkCreateFramebuffer(dev, &fi, nullptr, &framebuffers[i]));
    }

    if (cmdPool == VK_NULL_HANDLE) {
        VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        ci.queueFamilyIndex = queueFamily;
        ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        VK_CHECK(vkCreateCommandPool(dev, &ci, nullptr, &cmdPool));
    }
    if (!cmds.empty()) vkFreeCommandBuffers(dev, cmdPool, (uint32_t)cmds.size(), cmds.data());
    cmds.resize(kMaxFrames);
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = cmdPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = kMaxFrames;
    VK_CHECK(vkAllocateCommandBuffers(dev, &ai, cmds.data()));
    return true;
}

void VkContext::destroySwapchain() {
    vkDeviceWaitIdle(dev);
    for (auto fb : framebuffers) vkDestroyFramebuffer(dev, fb, nullptr);
    for (auto v : imgViews) vkDestroyImageView(dev, v, nullptr);
    if (depthView) { vkDestroyImageView(dev, depthView, nullptr); depthView = VK_NULL_HANDLE; }
    if (depthImage) { vkDestroyImage(dev, depthImage, nullptr); depthImage = VK_NULL_HANDLE; }
    if (depthMem) { vkFreeMemory(dev, depthMem, nullptr); depthMem = VK_NULL_HANDLE; }
    framebuffers.clear();
    imgViews.clear();
    images.clear();
    if (!cmds.empty()) {
        vkFreeCommandBuffers(dev, cmdPool, (uint32_t)cmds.size(), cmds.data());
        cmds.clear();
    }
    if (swap != VK_NULL_HANDLE) { vkDestroySwapchainKHR(dev, swap, nullptr); swap = VK_NULL_HANDLE; }
}

bool VkContext::beginFrame(const FrameData& fd) {
    if (dirty_) {
        dirty_ = false;
        destroySwapchain();
        if (!createSwapchain()) return false;
    }
    vkWaitForFences(dev, 1, &fences[frameIdx], VK_TRUE, UINT64_MAX);
    vkResetFences(dev, 1, &fences[frameIdx]);

    uint32_t idx = 0;
    VkResult r = vkAcquireNextImageKHR(dev, swap, UINT64_MAX, acquireSem, VK_NULL_HANDLE, &idx);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) { dirty_ = true; return false; }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        fprintf(stderr, "acquire failed: %s\n", vkResStr(r));
        return false;
    }
    curImage_ = idx;
    memcpy(uboMapped[frameIdx], &fd, sizeof(FrameData));

    VkCommandBuffer cb = cmds[frameIdx];
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK_V(vkBeginCommandBuffer(cb, &bi));

    VkClearValue clears[2] = {};
    // Deep dark blue backdrop: dim, but it separates the near-black ball.
    clears[0].color = {{0.045f, 0.06f, 0.115f, 1.0f}};
    clears[1].depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo rpi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rpi.renderPass = pass_;
    rpi.framebuffer = framebuffers[idx];
    rpi.renderArea = {{0, 0}, extent};
    rpi.clearValueCount = 2;
    rpi.pClearValues = clears;
    vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);

    // Vulkan framebuffer y grows downward while NDC +y is up: use a
    // negative-height viewport so the scene is not rendered upside down.
    VkViewport vp{0, (float)extent.height, (float)extent.width, -(float)extent.height, 0, 1};
    vkCmdSetViewport(cb, 0, 1, &vp);
    VkRect2D sc{{0, 0}, extent};
    vkCmdSetScissor(cb, 0, 1, &sc);
    return true;
}

void VkContext::draw(const MeshGPU& m, VkPipeline pl, const PushConstants& pc) {
    VkCommandBuffer cb = cmds[frameIdx];
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl);
    vkCmdPushConstants(cb, layout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                       sizeof(PushConstants), &pc);
    VkDescriptorSet set = descSets[frameIdx];
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0,
                            1, &set, 0, nullptr);
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cb, 0, 1, &m.vb, &off);
    vkCmdBindIndexBuffer(cb, m.ib, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cb, m.iCount, 1, 0, 0, 0);
}

void VkContext::endFrame() {
    uint32_t idx = curImage_;
    VkCommandBuffer cb = cmds[frameIdx];
    vkCmdEndRenderPass(cb);

    bool capturing = !pending_.path.empty();
    if (capturing) {
        VkImageMemoryBarrier b1{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b1.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b1.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b1.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b1.image = images[idx];
        b1.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b1);
        VkBufferImageCopy reg{};
        reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        reg.imageExtent = {extent.width, extent.height, 1};
        vkCmdCopyImageToBuffer(cb, images[idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               pending_.staging, 1, &reg);
        VkImageMemoryBarrier b2{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b2.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b2.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b2.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
        b2.image = images[idx];
        b2.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &b2);
    }

    VK_CHECK_V(vkEndCommandBuffer(cb));
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &acquireSem;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &renderDone[frameIdx];
    VK_CHECK_V(vkQueueSubmit(queue, 1, &si, fences[frameIdx]));

    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &renderDone[frameIdx];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swap;
    pi.pImageIndices = &idx;
    VkResult pr = vkQueuePresentKHR(queue, &pi);
    if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) dirty_ = true;
    frameIdx = (frameIdx + 1) % kMaxFrames;

    if (capturing) {
        vkDeviceWaitIdle(dev);
        VkDeviceSize sz = (VkDeviceSize)extent.width * extent.height * 4;
        void* mapped = nullptr;
        vkMapMemory(dev, pending_.stagingMem, 0, sz, 0, &mapped);
        std::vector<unsigned char> rgba(sz);
        const unsigned char* src = (const unsigned char*)mapped;
        for (size_t i = 0; i < sz; i += 4) { // B8G8R8A8 -> R8G8B8A8
            rgba[i + 0] = src[i + 2];
            rgba[i + 1] = src[i + 1];
            rgba[i + 2] = src[i + 0];
            rgba[i + 3] = 255;
        }
        vkUnmapMemory(dev, pending_.stagingMem);
        stbi_write_png(pending_.path.c_str(), (int)extent.width, (int)extent.height, 4,
                       rgba.data(), (int)extent.width * 4);
        fprintf(stderr, "[m8b] wrote %s\n", pending_.path.c_str());
        vkDestroyBuffer(dev, pending_.staging, nullptr);
        vkFreeMemory(dev, pending_.stagingMem, nullptr);
        pending_ = PendingCapture{};
    }
}

void VkContext::requestCapture(const std::string& path) {
    if (!pending_.path.empty()) return;
    pending_.path = path;
    VkDeviceSize sz = (VkDeviceSize)extent.width * extent.height * 4;
    createBufferOn(phys, dev, sz, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &pending_.staging, &pending_.stagingMem);
}

bool VkContext::makePipeline(const char* vsPath, const char* fsPath, bool depthWrite,
                             bool blend, CullMode cull, GfxPipeline* out) {
    auto vs = readFile(vsPath);
    auto fs = readFile(fsPath);
    if (vs.empty() || fs.empty()) {
        fprintf(stderr, "missing shader spirv: %s / %s\n", vsPath, fsPath);
        return false;
    }
    VkShaderModuleCreateInfo smi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smi.codeSize = vs.size();
    smi.pCode = (const uint32_t*)vs.data();
    VkShaderModule vsm;
    VK_CHECK(vkCreateShaderModule(dev, &smi, nullptr, &vsm));
    smi.codeSize = fs.size();
    smi.pCode = (const uint32_t*)fs.data();
    VkShaderModule fsm;
    VK_CHECK(vkCreateShaderModule(dev, &smi, nullptr, &fsm));

    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vsm;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fsm;
    stages[1].pName = "main";

    VkVertexInputBindingDescription bind{0, sizeof(float) * 8, VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[3] = {};
    attrs[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};
    attrs[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12};
    attrs[2] = {2, 0, VK_FORMAT_R32G32_SFLOAT, 24};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = 3;
    vi.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = (cull == CullMode::None)  ? VK_CULL_MODE_NONE
                : (cull == CullMode::Front) ? VK_CULL_MODE_FRONT_BIT
                                            : VK_CULL_MODE_BACK_BIT;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = depthWrite ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (blend) {
        cba.blendEnable = VK_TRUE;
        cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.colorBlendOp = VK_BLEND_OP_ADD;
        cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cba.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;

    VkGraphicsPipelineCreateInfo gpi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pDynamicState = &dyn;
    gpi.pVertexInputState = &vi;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vp;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pDepthStencilState = &ds;
    gpi.pColorBlendState = &cb;
    gpi.layout = layout_;
    gpi.renderPass = pass_;
    gpi.subpass = 0;
    VkResult r = vkCreateGraphicsPipelines(dev, pipelineCache, 1, &gpi, nullptr, out);
    vkDestroyShaderModule(dev, vsm, nullptr);
    vkDestroyShaderModule(dev, fsm, nullptr);
    if (r != VK_SUCCESS) {
        fprintf(stderr, "pipeline create failed: %s (%s/%s)\n", vkResStr(r), vsPath, fsPath);
        return false;
    }
    return true;
}

bool VkContext::uploadMesh(const MeshCPU& m, MeshGPU& out) {
    if (m.verts.empty() || m.idx.empty()) return false;
    VkDeviceSize vSz = m.verts.size() * sizeof(float);
    VkDeviceSize iSz = m.idx.size() * sizeof(uint32_t);
    VkBuffer staging; VkDeviceMemory stagingMem;
    if (!createBufferOn(phys, dev, vSz + iSz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                        &staging, &stagingMem)) return false;
    void* mapped;
    vkMapMemory(dev, stagingMem, 0, vSz + iSz, 0, &mapped);
    memcpy(mapped, m.verts.data(), (size_t)vSz);
    memcpy((char*)mapped + vSz, m.idx.data(), (size_t)iSz);
    vkUnmapMemory(dev, stagingMem);

    if (!createBufferOn(phys, dev, vSz,
                        VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &out.vb, &out.vbMem)) return false;
    if (!createBufferOn(phys, dev, iSz,
                        VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &out.ib, &out.ibMem)) return false;
    ownedBufs_.push_back({out.vb, out.vbMem});
    ownedBufs_.push_back({out.ib, out.ibMem});
    out.vSize = vSz; out.iSize = iSz;
    out.vCount = (uint32_t)(m.verts.size() / 8);
    out.iCount = (uint32_t)m.idx.size();
    fprintf(stderr, "[upload] vb=%p ib=%p vSz=%llu iSz=%llu vCount=%u iCount=%u\n",
            (void*)out.vb, (void*)out.ib, (unsigned long long)vSz, (unsigned long long)iSz,
            out.vCount, out.iCount);

    oneShotSubmit(dev, queue, queueFamily, [&](VkCommandBuffer cmd) {
        VkBufferCopy c{0, 0, vSz};
        vkCmdCopyBuffer(cmd, staging, out.vb, 1, &c);
        VkBufferCopy c2{vSz, 0, iSz}; // srcOffset, dstOffset, size
        vkCmdCopyBuffer(cmd, staging, out.ib, 1, &c2);
    });
    if (getenv("M8B_VERIFY")) {
        VkBuffer rb; VkDeviceMemory rbMem;
        createBufferOn(phys, dev, vSz + iSz, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &rb, &rbMem);
        oneShotSubmit(dev, queue, queueFamily, [&](VkCommandBuffer cmd) {
            VkBufferCopy c{0, 0, vSz};
            vkCmdCopyBuffer(cmd, out.vb, rb, 1, &c);
            VkBufferCopy c2{0, vSz, iSz};
            vkCmdCopyBuffer(cmd, out.ib, rb, 1, &c2);
        });
        void* mp;
        vkMapMemory(dev, rbMem, 0, vSz + iSz, 0, &mp);
        const unsigned char* g = (const unsigned char*)mp;
        int badV = memcmp(g, m.verts.data(), (size_t)vSz);
        int badI = memcmp(g + vSz, m.idx.data(), (size_t)iSz);
        const uint32_t* gi = (const uint32_t*)(g + vSz);
        uint32_t gmax = 0;
        for (size_t i = 0; i < m.idx.size(); i++) gmax = std::max(gmax, gi[i]);
        printf("[verify] vSz=%llu iSz=%llu vbOK=%d ibOK=%d gpuMaxIdx=%u vbCount=%u\n",
               (unsigned long long)vSz, (unsigned long long)iSz, badV, badI, gmax,
               (unsigned)(m.verts.size() / 8));
        if (getenv("M8B_DUMP")) {
            printf("  vb[0..3]:");
            for (int i = 0; i < 16; i++) printf(" %08x", ((const uint32_t*)g)[i]);
            printf("\n  ib[0..7]:");
            for (int i = 0; i < 8; i++) printf(" %u", gi[i]);
            printf("  ib[%u..]:", (unsigned)(m.idx.size() - 4));
            for (size_t i = m.idx.size() - 4; i < m.idx.size(); i++) printf(" %u", gi[i]);
            printf("\n");
        }
        vkUnmapMemory(dev, rbMem);
        vkDestroyBuffer(dev, rb, nullptr);
        vkFreeMemory(dev, rbMem, nullptr);
    }
    vkDestroyBuffer(dev, staging, nullptr);
    vkFreeMemory(dev, stagingMem, nullptr);
    return true;
}

bool VkContext::uploadAtlas(int w, int h, int mips, const std::vector<unsigned char>& rgba,
                            GfxImage* img, GfxImageView* view) {
    VkImage image; VkDeviceMemory mem;
    if (!createImageOn(phys, dev, VK_FORMAT_R8G8B8A8_UNORM, {(uint32_t)w, (uint32_t)h}, mips,
                       VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       &image, &mem, view)) return false;
    ownedImgs_.push_back({image, mem});
    *img = image;

    // One staging buffer holding every mip level contiguously.
    VkDeviceSize total = 0;
    for (int m = 0; m < mips; m++)
        total += (VkDeviceSize)(w >> m) * (h >> m) * 4;
    VkBuffer staging; VkDeviceMemory stagingMem;
    if (!createBufferOn(phys, dev, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                        &staging, &stagingMem)) return false;
    void* mapped;
    vkMapMemory(dev, stagingMem, 0, total, 0, &mapped);
    memcpy(mapped, rgba.data(), (size_t)total);
    vkUnmapMemory(dev, stagingMem);

    oneShotSubmit(dev, queue, queueFamily, [&](VkCommandBuffer cmd) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.image = image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, (uint32_t)mips, 0, 1};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkDeviceSize off = 0;
        for (int m = 0; m < mips; m++) {
            uint32_t mw = std::max(1u, (uint32_t)(w >> m));
            uint32_t mh = std::max(1u, (uint32_t)(h >> m));
            VkBufferImageCopy reg{};
            reg.bufferOffset = off;
            reg.bufferRowLength = 0;
            reg.bufferImageHeight = 0;
            reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)m, 0, 1};
            reg.imageOffset = {0, 0, 0};
            reg.imageExtent = {mw, mh, 1};
            vkCmdCopyBufferToImage(cmd, staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
            off += (VkDeviceSize)mw * mh * 4;
        }
        VkImageMemoryBarrier b2{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b2.image = image;
        b2.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, (uint32_t)mips, 0, 1};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b2);
    });
    vkDestroyBuffer(dev, staging, nullptr);
    vkFreeMemory(dev, stagingMem, nullptr);
    return true;
}

void VkContext::setAtlas(GfxImageView view) {
    for (auto set : descSets) {
        VkDescriptorImageInfo ii{};
        ii.imageView = view;
        ii.sampler = sampler_;
        ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set;
        w.dstBinding = 1;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &ii;
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
    }
}

void VkContext::shutdown() {
    vkDeviceWaitIdle(dev);
    destroySwapchain();
    if (cmdPool) vkDestroyCommandPool(dev, cmdPool, nullptr);
    vkDestroySemaphore(dev, acquireSem, nullptr);
    for (auto s : renderDone) vkDestroySemaphore(dev, s, nullptr);
    for (auto f : fences) vkDestroyFence(dev, f, nullptr);
    for (uint32_t i = 0; i < uboBufs.size(); i++) {
        vkDestroyBuffer(dev, uboBufs[i], nullptr);
        vkFreeMemory(dev, uboMem[i], nullptr);
    }
    for (auto& [b, m] : ownedBufs_) { vkDestroyBuffer(dev, b, nullptr); vkFreeMemory(dev, m, nullptr); }
    for (auto& [i, m] : ownedImgs_) { vkDestroyImage(dev, i, nullptr); vkFreeMemory(dev, m, nullptr); }
    if (descPool) vkDestroyDescriptorPool(dev, descPool, nullptr);
    if (pipelineCache) vkDestroyPipelineCache(dev, pipelineCache, nullptr);
    if (sampler_) vkDestroySampler(dev, sampler_, nullptr);
    if (dsLayout_) vkDestroyDescriptorSetLayout(dev, dsLayout_, nullptr);
    if (layout_) vkDestroyPipelineLayout(dev, layout_, nullptr);
    if (pass_) vkDestroyRenderPass(dev, pass_, nullptr);
    vkDestroyDevice(dev, nullptr);
    vkDestroySurfaceKHR(inst, surface, nullptr);
    vkDestroyInstance(inst, nullptr);
}
