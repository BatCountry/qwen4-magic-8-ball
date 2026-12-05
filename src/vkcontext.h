#pragma once
#include "types.h" // Vec3, PushConstants, FrameData, MeshCPU, CullMode, Gfx* aliases
#include <vulkan/vulkan.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vector>
#include <string>
#include <cstdint>
#include <utility>
#include <array>

struct MeshGPU {
    VkBuffer vb = VK_NULL_HANDLE, ib = VK_NULL_HANDLE;
    VkDeviceMemory vbMem = VK_NULL_HANDLE, ibMem = VK_NULL_HANDLE;
    VkDeviceSize vSize = 0, iSize = 0;
    uint32_t vCount = 0, iCount = 0;
};

class VkContext {
public:
    bool init(SDL_Window* win, const char* title);
    void shutdown();

    // Frame loop. beginFrame returns false when the frame must be skipped
    // (swapchain out of date); endFrame must not be called then.
    bool beginFrame(const FrameData& fd);
    void draw(const MeshGPU& m, VkPipeline pl, const PushConstants& pc);
    void endFrame(); // end pass + submit + present (+ pending capture)

    // One-shot capture of the next rendered frame to a PNG.
    void requestCapture(const std::string& path);

    // Resources
    VkDevice device() const { return dev; }
    VkRenderPass pass() const { return pass_; }
    VkPipelineLayout layout() const { return layout_; }
    VkSampler sampler() const { return sampler_; }
    bool makePipeline(const char* vsPath, const char* fsPath, bool depthWrite,
                      bool blend, CullMode cull, GfxPipeline* out);
    bool uploadMesh(const MeshCPU& m, MeshGPU& out);
    bool uploadAtlas(int w, int h, int mips, const std::vector<unsigned char>& rgba,
                     GfxImage* img, GfxImageView* view);
    void setAtlas(GfxImageView view); // binds the atlas sampler into all descriptor sets
    void setDirty(bool d) { dirty_ = d; }

private:
    bool createSwapchain();
    void destroySwapchain();
    bool makePipelineLayout();
    static std::vector<char> readFile(const std::string& path);

    SDL_Window* win = nullptr;
    VkInstance inst = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
    VkRenderPass pass_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout dsLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descPool = VK_NULL_HANDLE;
    VkPipelineCache pipelineCache = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;

    // Swapchain
    VkSwapchainKHR swap = VK_NULL_HANDLE;
    std::vector<VkImage> images;
    std::vector<VkImageView> imgViews;
    VkImage depthImage = VK_NULL_HANDLE;
    VkDeviceMemory depthMem = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers;
    std::vector<VkCommandBuffer> cmds;
    VkCommandPool cmdPool = VK_NULL_HANDLE;
    VkFormat colorFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D extent{1280, 800};
    uint32_t frameCount = 3;
    bool dirty_ = false;
    uint32_t curImage_ = 0;

    // Sync
    static constexpr uint32_t kMaxFrames = 2;
    VkSemaphore acquireSem = VK_NULL_HANDLE;
    std::vector<VkSemaphore> renderDone;
    std::vector<VkFence> fences;
    uint32_t frameIdx = 0;

    // Uniform ring
    std::vector<VkBuffer> uboBufs;
    std::vector<VkDeviceMemory> uboMem;
    std::vector<void*> uboMapped;
    std::vector<VkDescriptorSet> descSets;

    // Owned resources freed at shutdown
    std::vector<std::pair<VkBuffer, VkDeviceMemory>> ownedBufs_;
    std::vector<std::pair<VkImage, VkDeviceMemory>> ownedImgs_;

    // Capture
    struct PendingCapture {
        std::string path;
        VkBuffer staging = VK_NULL_HANDLE;
        VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    } pending_;
};