// Backend-neutral types shared by the native Vulkan backend (vkcontext.h)
// and the WebGPU/web backend (webcontext.h), plus main.cpp. Extracted from
// vkcontext.h unchanged; see docs/wasm-port.md for the port architecture.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

struct Vec3 { float x, y, z; };

// Push constants (96 bytes, vertex stage): model matrix + material params.
// WGSL mirror: shaders/wgsl/common.vert.wgsl `struct Push` (identical layout).
struct PushConstants {
    float model[16]; // column-major mat4
    float tint[4];   // base color rgb, alpha base
    float params[4]; // per-material: x=mode/spec, y=shininess/fogLen, z=bump, w=unused
};

// Per-frame uniform block (128 bytes, std140).
// WGSL mirror: `struct Frame` in the wgsl shaders (camPos/lightDir are vec4
// here as float[4], NOT vec3 — that padding is part of the byte layout).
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

// Raster state both backends understand; the Vulkan backend maps it to
// VkCullModeFlags internally.
enum class CullMode { None, Back, Front };

#ifdef __EMSCRIPTEN__
// Web handles are indices into JS-side registries (0 = null).
using GfxPipeline  = std::uint64_t;
using GfxImage     = std::uint64_t; // atlas texture id; view is created in setAtlas
using GfxImageView = std::uint64_t;
#else
#include <vulkan/vulkan.h>
using GfxPipeline  = VkPipeline;
using GfxImage     = VkImage;
using GfxImageView = VkImageView;
#endif