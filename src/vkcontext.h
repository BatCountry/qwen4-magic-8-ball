#pragma once
#include <vulkan/vulkan.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vector>
#include <string>
#include <cstdint>
#include <utility>
#include <array>

struct Vec3 { float x, y, z; };

// Push constants (96 bytes, vertex stage): model matrix + material params.
struct PushConstants {
    float model[16]; // column-major mat4
    float tint[4];   // base color rgb, alpha base
    float params[4]; // per-material: x=mode/spec, y=shininess/fogLen, z=bump, w=unused
};

// Per-frame uniform block (128 bytes, std140).
struct FrameData {
    float viewProj[16];
    float camPos[4];   // xyz
    float lightDir[4]; // xyz = direction TO the light
    float p0[4];       // time, shakeWave, windowY, pad
    float p1[4];       // fluidY, 0,0,0
};

// Interleaved vertex: pos(3) nrm(3) uv(2) = 32 bytes.
struct MeshCPU {
    std::vector<float> verts;
    std::vector<uint32_t> idx;
    void vert(const Vec3& p, const Vec3& n, const std::array<float, 2>& u) {
        verts.insert(verts.end(), {p.x, p.y, p.z, n.x, n.y, n.z, u[0], u[1]});
    }
    void tri(uint32_t a, uint32_t b, uint32_t c) {
        idx.insert(idx.end(), {a, b, c});
    }
};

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
                      bool blend, VkCullModeFlags cull, VkPipeline* out);
    bool uploadMesh(const MeshCPU& m, MeshGPU& out);
    bool uploadAtlas(int w, int h, int mips, const std::vector<unsigned char>& rgba,
                     VkImage* img, VkImageView* view);
    void setAtlas(VkImageView view); // binds the atlas sampler into all descriptor sets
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