#pragma once
// WebGPU backend for the web/wasm build — see docs/wasm-port.md.
// Mirrors VkContext's public surface so main.cpp compiles against either
// backend (it aliases VkContext -> GfxContext under __EMSCRIPTEN__).
//
// Handles are indices into JS-side registries inside the EM_JS glue; 0 means
// null. All GPU work for a frame is encoded between beginFrame() and
// endFrame(); WebGPU presents implicitly at submit, so unlike the Vulkan path
// there are no semaphores/fences/in-flight frames to bookkeep here.
#include "types.h"
#include <SDL3/SDL.h>

// rAF pacing hook (defined in webcontext.cpp under __EMSCRIPTEN__); called at
// the top of main()'s loop so the browser event loop runs between frames.
void gfxWebYield();
#include <vector>
#include <string>
#include <cstdint>

struct MeshGPU {
    // Web: vb is a mesh-registry id owning BOTH the vertex and index GPU
    // buffers; ib is unused. (Native keeps separate VkBuffer handles.)
    std::uint64_t vb = 0, ib = 0;
    std::size_t vSize = 0, iSize = 0;
    std::uint32_t vCount = 0, iCount = 0;
};

class GfxContext {
public:
    bool init(SDL_Window* win, const char* title);
    void shutdown();

    // Frame loop — same contract as VkContext. On web beginFrame never needs
    // to skip (no swapchain out-of-date); canvas resizes are picked up by the
    // glue each frame (depth texture is recreated when the size changes), so
    // setDirty() is accepted and ignored.
    bool beginFrame(const FrameData& fd);
    void draw(const MeshGPU& m, GfxPipeline pl, const PushConstants& pc);
    void endFrame(); // end pass + submit (+ best-effort capture download)

    // One-shot "capture": on web this downloads a PNG of the canvas named
    // after the basename of `path` (see docs/wasm-port.md — filesystem write
    // is an accepted deviation from the native stb_write_png behavior).
    void requestCapture(const std::string& path);

    // Resources
    bool makePipeline(const char* vsPath, const char* fsPath, bool depthWrite,
                      bool blend, CullMode cull, GfxPipeline* out);
    bool uploadMesh(const MeshCPU& m, MeshGPU& out);
    bool uploadAtlas(int w, int h, int mips, const std::vector<unsigned char>& rgba,
                     GfxImage* img, GfxImageView* view);
    void setAtlas(GfxImageView view); // builds the bind group around the atlas texture
    void setDirty(bool d) { dirty_ = d; }

private:
    static std::vector<char> readFile(const std::string& path);

    SDL_Window* win = nullptr;
    bool ok_ = false;
    bool dirty_ = false;
    std::uint64_t atlasTex_ = 0;     // current atlas texture registry id
    std::string capturePath_;        // pending capture request (empty = none)
};