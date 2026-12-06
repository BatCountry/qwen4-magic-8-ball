// WebGPU backend implementation for the web/wasm build.
// Design and byte-layout contracts: docs/wasm-port.md ("Frame pacing on web",
// "Backend design", "Shader module map"). Native builds never compile this
// file (CMake selects it only under Emscripten); everything is guarded anyway.
#include "webcontext.h"

#ifdef __EMSCRIPTEN__

#include <emscripten.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

// ---------------------------------------------------------------------------
// JS shims (EM_JS / EM_ASYNC_JS). Shared GPU state lives in
// globalThis.__m8bGpu, created by m8b_gpuInit; every shim looks it up fresh.
// HEAPU8 is referenced at call time each use (views can be re-created when
// wasm memory grows). All boundary arguments/returns are doubles: JS numbers
// cross the wasm boundary exactly for our value ranges (wasm32 pointers,
// small registry handles), so there are no i32/f64 import type mismatches.
// Shim names must stay in sync with the C++ call sites below.

// Async: requestAdapter/requestDevice are promises; EM_ASYNC_JS suspends the
// wasm stack across them (needs -sASYNCIFY=1; no ASYNCIFY_IMPORTS required).
EM_ASYNC_JS(double, m8b_gpuInit, (), {
    // Each failure path stashes an honest reason for the in-page banner
    // (m8b_showFatal below). A null adapter is an ENVIRONMENT refusal —
    // acceleration off, blocklisted/outdated driver, policy, OS gap — and is
    // NOT proof the machine lacks graphics hardware; the UI must not claim so.
    if (typeof navigator === 'undefined' || !navigator.gpu) {
        globalThis.__m8bGfxFailReason = 'navigator.gpu is undefined: this browser build does not expose WebGPU at all (too old, or unsupported on this OS).';
        console.error('[m8b-web] WebGPU not available in this browser');
        return 0;
    }
    let adapter = null;
    // One retry after a brief pause: an empty adapter list can be a transient
    // GPU-process state (crash/restart race at page load) on machines whose
    // chrome://gpu probes WebGPU as hardware-accelerated moments later. This
    // is resilience, NOT a fallback renderer — the request stays option-free;
    // forceFallbackAdapter (SwiftShader/software) is deliberately never used.
    for (let attempt = 1; attempt <= 2 && !adapter; attempt++) {
        try { adapter = await navigator.gpu.requestAdapter(); }
        catch (e) { globalThis.__m8bGfxFailReason = 'requestAdapter() threw: ' + ((e && e.message) || e); console.error('[m8b-web] requestAdapter threw:', e); return 0; }
        if (!adapter && attempt === 1) await new Promise((r) => setTimeout(r, 750));
    }
    if (!adapter) {
        globalThis.__m8bGfxFailReason = 'requestAdapter() returned null twice: the browser refused to hand over an adapter (hardware acceleration disabled, outdated or blocklisted GPU driver, enterprise policy, a remote-desktop/VM session, or no WebGPU support for this OS). This is not proof that the machine lacks capable graphics hardware.';
        console.error('[m8b-web] requestAdapter() returned null twice (reason stashed in __m8bGfxFailReason)');
        return 0;
    }
    const ainfo = adapter.info || {};
    console.log('[m8b-web] adapter: vendor=' + (ainfo.vendor || '?') +
                ' arch=' + (ainfo.architecture || '?') +
                (ainfo.description ? ' desc=' + ainfo.description : ''));
    let device = null;
    try { device = await adapter.requestDevice(); }
    catch (e) { console.error('[m8b-web] requestDevice threw:', e); return 0; }
    let canvas = document.querySelector('canvas');
    if (!canvas && typeof Module !== 'undefined' && Module && Module.canvas) canvas = Module.canvas;
    if (!canvas) { console.error('[m8b-web] no <canvas> in DOM at init'); return 0; }
    const format = navigator.gpu.getPreferredCanvasFormat();
    let context = null;
    try {
        context = canvas.getContext('webgpu');
        // Ask for COPY_SRC on the canvas texture so platform toBlob captures
        // work where supported; the field is ignored elsewhere.
        context.configure({ device, format, alphaMode: 'opaque',
                            usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
    } catch (e) { console.error('[m8b-web] canvas configure failed:', e); return 0; }
    device.addEventListener('uncapturederror',
        (ev) => console.error('[m8b-web] uncaptured GPU error:', ev.error && ev.error.message));

    const VERT = GPUShaderStage.VERTEX, FRAG = GPUShaderStage.FRAGMENT;
    // Explicit bind layout shared by ALL pipelines (docs/wasm-port.md table):
    //  0: Frame UBO (128 B)   vertex|fragment
    //  1: push-constant ring  vertex (256 B slots; one pre-built bind group
    //     per slot, no dynamic offsets — see m8b_gpuSetAtlas for why)
    //  2: atlas texture       fragment
    //  3: atlas sampler       fragment
    // NOTE: texture and sampler CANNOT share one entry anymore — gpuweb#5313
    // (merged Oct 2025) made the members of GPUBindGroupLayoutEntry exactly
    // one-of; Chrome rejects combined texture+sampler entries.
    const bindLayout = device.createBindGroupLayout({ entries: [
        { binding: 0, visibility: VERT | FRAG, buffer: { type: 'uniform' } },
        { binding: 1, visibility: VERT, buffer: { type: 'uniform', minBindingSize: 96 } },
        { binding: 2, visibility: FRAG,
          texture: { sampleType: 'float', viewDimension: '2d', multisampled: false } },
        { binding: 3, visibility: FRAG, sampler: { type: 'filtering' } },
    ]});
    const pipelineLayout = device.createPipelineLayout({ bindGroupLayouts: [bindLayout] });

    globalThis.__m8bGpu = {
        device, context, canvas, format, bindLayout, pipelineLayout,
        frameUBO: device.createBuffer({ size: 128, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }),
        pushRing: device.createBuffer({ size: 64 * 256, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST }),
        ringCursor: 0, ringSlots: 64, pushSize: 96,
        sampler: device.createSampler({ magFilter: 'linear', minFilter: 'linear', mipmapFilter: 'linear',
                                        addressModeU: 'clamp-to-edge', addressModeV: 'clamp-to-edge' }),
        bindGroups: [], // one per push-ring slot, built in m8b_gpuSetAtlas
        pipelines: [], meshes: [], textures: [],
        depthTex: null, depthView: null, width: 0, height: 0,
        encoder: null, pass: null, curTex: null,
    };
    return 1;
});

// Sync: copy FrameData (128 B at fdPtr) into the frame UBO, recreate the depth
// texture when the canvas size changed, begin the render pass with the same
// clear values as the Vulkan path. Returns 0 to skip the frame (canvas not
// laid out yet). No negative-height viewport needed: WebGPU maps NDC +y up.
EM_JS(double, m8b_gpuBeginFrame, (double fdPtr), {
    const s = globalThis.__m8bGpu;
    if (!s) return 0;
    const w = s.canvas.width | 0, h = s.canvas.height | 0;
    if (w < 1 || h < 1) return 0;
    s.device.queue.writeBuffer(s.frameUBO, 0, HEAPU8.subarray(fdPtr, fdPtr + 128));
    if (!s.depthTex || s.width !== w || s.height !== h) {
        if (s.depthTex) { s.depthView = null; s.depthTex.destroy(); }
        s.depthTex = s.device.createTexture({ size: [w, h], format: 'depth32float',
                                              usage: GPUTextureUsage.RENDER_ATTACHMENT });
        s.depthView = s.depthTex.createView();
        s.width = w; s.height = h;
    }
    const tex = s.context.getCurrentTexture();
    s.curTex = tex;
    s.encoder = s.device.createCommandEncoder();
    s.pass = s.encoder.beginRenderPass({
        colorAttachments: [{ view: tex.createView(),
                             clearValue: { r: 0.045, g: 0.06, b: 0.115, a: 1 }, // same backdrop as Vulkan path
                             loadOp: 'clear', storeOp: 'store' }],
        depthStencilAttachment: { view: s.depthView, depthClearValue: 1.0,
                                  depthLoadOp: 'clear', depthStoreOp: 'discard' },
    });
    return 1;
});

// Async so shader/pipeline validation errors can be caught via error scopes.
// cull: 0=none 1=back 2=front (CullMode enum). Blend factors mirror the VK
// pair exactly: color src-alpha/one-minus-src-alpha, alpha one/one-minus-src.
EM_ASYNC_JS(double, m8b_gpuMakePipeline,
            (double vsPtr, double vsLen, double fsPtr, double fsLen,
             double cull, double blend, double depthWrite), {
    const s = globalThis.__m8bGpu;
    if (!s) return 0;
    const text = new TextDecoder();
    const vsCode = text.decode(HEAPU8.subarray(vsPtr, vsPtr + vsLen));
    const fsCode = text.decode(HEAPU8.subarray(fsPtr, fsPtr + fsLen));
    s.device.pushErrorScope('validation');
    let pl = null;
    try {
        const target = { format: s.format };
        if (blend) {
            target.blend = {
                color: { srcFactor: 'src-alpha', dstFactor: 'one-minus-src-alpha', operation: 'add' },
                alpha: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha', operation: 'add' },
            };
        }
        pl = s.device.createRenderPipeline({
            layout: s.pipelineLayout,
            vertex: { module: s.device.createShaderModule({ code: vsCode }), entryPoint: 'main',
                      buffers: [{ arrayStride: 32, attributes: [
                          { shaderLocation: 0, format: 'float32x3', offset: 0 },  // pos
                          { shaderLocation: 1, format: 'float32x3', offset: 12 }, // nrm
                          { shaderLocation: 2, format: 'float32x2', offset: 24 }, // uv
                      ] }] },
            fragment: { module: s.device.createShaderModule({ code: fsCode }), entryPoint: 'main',
                        targets: [target] },
            primitive: { topology: 'triangle-list', frontFace: 'ccw',
                         cullMode: cull === 2 ? 'front' : (cull === 1 ? 'back' : 'none') },
            depthStencil: { format: 'depth32float', depthWriteEnabled: !!depthWrite,
                            depthCompare: 'less' },
            multisample: { count: 1 },
        });
    } catch (e) { console.error('[m8b-web] createRenderPipeline threw:', e); pl = null; }
    const err = await s.device.popErrorScope();
    if (err) {
        console.error('[m8b-web] pipeline validation failed:', err.message,
                      '\n--- fragment source ---\n' + fsCode);
        pl = null;
    }
    if (!pl) return 0;
    s.pipelines.push(pl);
    return s.pipelines.length; // handle = index + 1 (0 stays "null")
});

// Mesh upload straight from the wasm heap — no staging copy needed.
EM_JS(double, m8b_gpuUploadMesh,
      (double vPtr, double vBytes, double iPtr, double iBytes), {
    const s = globalThis.__m8bGpu;
    if (!s || vBytes <= 0 || iBytes <= 0) return 0;
    const vb = s.device.createBuffer({ size: vBytes, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
    const ib = s.device.createBuffer({ size: iBytes, usage: GPUBufferUsage.INDEX | GPUBufferUsage.COPY_DST });
    s.device.queue.writeBuffer(vb, 0, HEAPU8.subarray(vPtr, vPtr + vBytes));
    s.device.queue.writeBuffer(ib, 0, HEAPU8.subarray(iPtr, iPtr + iBytes));
    s.meshes.push({ vb, ib });
    return s.meshes.length;
});

// Atlas with baked mip chain (RGBA8, levels contiguous in `rgba`, same layout
// the Vulkan staging path used). Primary: queue.writeTexture per level (no
// 256-byte alignment rule). Fallback for engines without writeTexture: pad
// rows in JS and copyBufferToTexture through a staging buffer.
EM_JS(double, m8b_gpuUploadAtlas, (double w, double h, double mips, double rgbaPtr), {
    const s = globalThis.__m8bGpu;
    if (!s || w <= 0 || h <= 0 || mips <= 0) return 0;
    const W = w | 0, H = h | 0, M = mips | 0;
    const tex = s.device.createTexture({ size: [W, H], format: 'rgba8unorm',
                                         usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST,
                                         mipLevelCount: M });
    let off = 0;
    if (s.device.queue.writeTexture) {
        for (let m = 0; m < M; m++) {
            const mw = Math.max(1, W >> m), mh = Math.max(1, H >> m);
            const bytes = mw * mh * 4;
            s.device.queue.writeTexture({ texture: tex, mipLevel: m },
                HEAPU8.subarray(rgbaPtr + off, rgbaPtr + off + bytes),
                { bytesPerRow: mw * 4 }, [mw, mh, 1]);
            off += bytes;
        }
    } else {
        for (let m = 0; m < M; m++) {
            const mw = Math.max(1, W >> m), mh = Math.max(1, H >> m);
            const bpr = Math.ceil((mw * 4) / 256) * 256;
            const padded = new Uint8Array(bpr * mh);
            for (let y = 0; y < mh; y++)
                padded.set(HEAPU8.subarray(rgbaPtr + off + y * mw * 4,
                                           rgbaPtr + off + (y + 1) * mw * 4), y * bpr);
            off += mw * mh * 4;
            const stage = s.device.createBuffer({ size: bpr * mh, usage: GPUBufferUsage.COPY_SRC });
            s.device.queue.writeBuffer(stage, 0, padded);
            const enc = s.device.createCommandEncoder();
            enc.copyBufferToTexture({ buffer: stage, bytesPerRow: bpr },
                                    { texture: tex, mipLevel: m }, [mw, mh, 1]);
            s.device.queue.submit([enc.finish()]);
            stage.destroy();
        }
    }
    s.textures.push(tex);
    return s.textures.length;
});

// Builds one bind group PER push-ring slot (needs the atlas texture, which
// only exists after uploadAtlas — mirrors the Vulkan path binding the sampler
// in setAtlas). Each group declares its slot's exact 96 B subrange of the
// ring: NO dynamic offsets. Dawn validates a dynamic offset against the
// bound range's headroom (bufferSize - boundSize), and a full-buffer binding
// leaves zero — real-browser runs failed draws with "Dynamic binding offset
// ... would overrun". Pre-built subranges are unambiguous; 64 tiny bind
// groups is nothing. Resources are passed as objects directly (GPUTextureView
// / GPUSampler); there is no nested {textureView, sampler} dictionary form.
EM_JS(void, m8b_gpuSetAtlas, (double texId), {
    const s = globalThis.__m8bGpu;
    if (!s) return;
    const tex = s.textures[texId - 1];
    if (!tex) { console.error('[m8b-web] setAtlas: bad texture id', texId); return; }
    const view = tex.createView();
    s.bindGroups = [];
    for (let i = 0; i < s.ringSlots; i++) {
        s.bindGroups.push(s.device.createBindGroup({
            layout: s.bindLayout,
            entries: [
                { binding: 0, resource: { buffer: s.frameUBO } },
                { binding: 1, resource: { buffer: s.pushRing, offset: i * 256, size: s.pushSize } },
                { binding: 2, resource: view },
                { binding: 3, resource: s.sampler },
            ],
        }));
    }
});

// One draw: write 96 B of push constants into the next 256-B ring slot, then
// bind + draw indexed. Ring wraps after 64 draws; a frame issues ~8, and any
// wrap is only unsafe if >64 draws happen between submits (never here).
EM_JS(void, m8b_gpuDraw, (double meshId, double pipeId, double pcPtr, double indexCount), {
    const s = globalThis.__m8bGpu;
    if (!s || !s.pass || !s.bindGroups.length) return;
    const mesh = s.meshes[meshId - 1];
    const pl = s.pipelines[pipeId - 1];
    if (!mesh || !pl) { console.error('[m8b-web] draw: bad handles', meshId, pipeId); return; }
    const slot = s.ringCursor % s.ringSlots;
    s.ringCursor++;
    s.device.queue.writeBuffer(s.pushRing, slot * 256, HEAPU8.subarray(pcPtr, pcPtr + s.pushSize));
    s.pass.setPipeline(pl);
    s.pass.setBindGroup(0, s.bindGroups[slot]);
    s.pass.setVertexBuffer(0, mesh.vb);
    s.pass.setIndexBuffer(mesh.ib, 'uint32', 0);
    s.pass.drawIndexed(indexCount | 0, 1, 0, 0, 0);
});

EM_JS(void, m8b_gpuEndPass, (), {
    const s = globalThis.__m8bGpu;
    if (!s || !s.pass) return;
    s.pass.end();
    s.pass = null;
});

// Best-effort capture (docs/wasm-port.md "Capture"): the canvas texture is not
// a reliable copy SOURCE (usage flags are not user-settable everywhere), so we
// use canvas.toBlob in the same task as the submit — the frame is guaranteed
// valid until the next frame starts. Triggers a browser download named after
// the basename of the requested path.
EM_ASYNC_JS(void, m8b_gpuCapture, (double namePtr, double nameLen), {
    const s = globalThis.__m8bGpu;
    if (!s) return;
    let name = new TextDecoder().decode(HEAPU8.subarray(namePtr, namePtr + nameLen));
    const slash = name.lastIndexOf('/');
    if (slash >= 0) name = name.slice(slash + 1);
    try {
        const blob = await new Promise((res) => s.canvas.toBlob(res, 'image/png'));
        if (!blob || blob.size === 0) {
            console.error('[m8b-web] capture: canvas.toBlob returned empty — ' +
                          'this platform may not allow WebGPU canvas readback');
            return;
        }
        const url = URL.createObjectURL(blob);
        const a = document.createElement('a');
        a.href = url;
        a.download = name || 'm8b_capture.png';
        document.body.appendChild(a);
        a.click();
        a.remove();
        setTimeout(() => URL.revokeObjectURL(url), 4000);
        console.log('[m8b-web] wrote ' + a.download + ' (browser download)');
    } catch (e) { console.error('[m8b-web] capture failed:', e); }
});

EM_JS(void, m8b_gpuSubmit, (), {
    const s = globalThis.__m8bGpu;
    if (!s || !s.encoder) return;
    const enc = s.encoder;
    s.encoder = null;
    s.curTex = null;
    s.device.queue.submit([enc.finish()]);
});

// Yield to the browser event loop for one animation frame while the wasm stack
// stays suspended (ASYNCIFY). main()'s synchronous loop calls this at the top
// of every iteration; without it, input events would never dispatch and
// submitted frames would never composite. No-op-safe if called off-main-loop.
EM_ASYNC_JS(void, m8b_rafYield, (), {
    await new Promise((res) => requestAnimationFrame(res));
});

// Public web-only entry point used by main.cpp's loop.
void gfxWebYield() { m8b_rafYield(); }

std::vector<char> GfxContext::readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// In-page fatal banner: a visitor who never opens DevTools must still get an
// honest explanation when WebGPU refuses to start. Wording deliberately avoids
// claiming the device lacks graphics hardware — see the failure paths in
// m8b_gpuInit for why. Technical reason comes from __m8bGfxFailReason via
// textContent (never innerHTML: it can contain user-agent-derived text).
EM_JS(void, m8b_showFatal, (), {
    if (document.getElementById('m8b-gfx-fatal')) return; // idempotent
    const reason = globalThis.__m8bGfxFailReason || 'See the browser console for details.';
    const d = document.createElement('div');
    d.id = 'm8b-gfx-fatal';
    d.style.cssText = 'position:fixed;left:50%;top:50%;transform:translate(-50%,-50%);' +
        'max-width:32em;margin:1em;padding:1.1em 1.3em;background:#141927;color:#e8e6e0;' +
        'border:1px solid #3a4152;border-radius:10px;font:14px/1.55 system-ui,sans-serif;' +
        'box-shadow:0 10px 34px rgba(0,0,0,.55);z-index:9999';
    d.innerHTML =
        '<div style="font-weight:600;font-size:16px;margin-bottom:.45em">Magic 8 Ball could not start</div>' +
        '<p style="margin:.3em 0 .5em">The browser did not provide a WebGPU adapter for this page. ' +
        'That does <b>not</b> necessarily mean your device lacks graphics hardware. Common causes:</p>' +
        '<ul style="margin:.2em 0 .6em;padding-left:1.3em">' +
        '<li>hardware acceleration is disabled in the browser settings</li>' +
        '<li>an outdated or blocklisted GPU driver</li>' +
        '<li>a browser/OS combination without WebGPU support (yet)</li>' +
        '<li>an enterprise policy blocking WebGPU</li></ul>' +
        '<p style="margin:.3em 0 .5em">Try: update the browser and check that hardware acceleration ' +
        'is on (in Chrome or Edge, open <code>chrome://gpu</code>), or load this page in a different, ' +
        'up-to-date browser.</p>' +
        '<div style="margin-top:.6em;padding-top:.5em;border-top:1px solid #2a3040;' +
        'font:11px/1.45 ui-monospace,monospace;color:#9aa3b5"></div>';
    d.lastElementChild.textContent = reason;
    document.body.appendChild(d);
});

bool GfxContext::init(SDL_Window* window, const char* /*title*/) {
    win = window;
    if (m8b_gpuInit() != 1.0) {
        fprintf(stderr, "[m8b-web] gpu init failed\n");
        m8b_showFatal(); // in-page explanation; console keeps the technical detail
        return false;
    }
    ok_ = true;
    return true;
}

void GfxContext::shutdown() { ok_ = false; }

bool GfxContext::beginFrame(const FrameData& fd) {
    if (!ok_) return false;
    // &fd stays valid for the whole call; the shim copies 128 B synchronously.
    return m8b_gpuBeginFrame((double)(std::uintptr_t)&fd) == 1.0;
}

void GfxContext::draw(const MeshGPU& m, GfxPipeline pl, const PushConstants& pc) {
    m8b_gpuDraw((double)m.vb, (double)pl, (double)(std::uintptr_t)&pc, (double)m.iCount);
}

void GfxContext::endFrame() {
    // Order matters: end the pass first so a capture copy could legally read
    // the frame, then download-capture (if requested), then submit. Capture
    // reads the presented canvas via toBlob in the same task as submit.
    m8b_gpuEndPass();
    if (!capturePath_.empty()) {
        m8b_gpuCapture((double)(std::uintptr_t)capturePath_.data(), (double)capturePath_.size());
        capturePath_.clear();
    }
    m8b_gpuSubmit();
}

void GfxContext::requestCapture(const std::string& path) {
    if (capturePath_.empty()) capturePath_ = path; // ignore duplicates, like native
}

bool GfxContext::makePipeline(const char* vsPath, const char* fsPath, bool depthWrite,
                              bool blend, CullMode cull, GfxPipeline* out) {
    auto vs = readFile(vsPath);
    auto fs = readFile(fsPath);
    if (vs.empty() || fs.empty()) {
        fprintf(stderr, "missing wgsl shader: %s / %s\n", vsPath, fsPath);
        return false;
    }
    const double cullV = (cull == CullMode::None) ? 0.0 : (cull == CullMode::Back) ? 1.0 : 2.0;
    const double h = m8b_gpuMakePipeline((double)(std::uintptr_t)vs.data(), (double)vs.size(),
                                         (double)(std::uintptr_t)fs.data(), (double)fs.size(),
                                         cullV, blend ? 1.0 : 0.0, depthWrite ? 1.0 : 0.0);
    if (h == 0.0) {
        fprintf(stderr, "pipeline create failed: %s (%s/%s)\n", "webgpu", vsPath, fsPath);
        return false;
    }
    *out = (GfxPipeline)(std::uint64_t)h;
    return true;
}

bool GfxContext::uploadMesh(const MeshCPU& m, MeshGPU& out) {
    if (m.verts.empty() || m.idx.empty()) return false;
    const std::size_t vSz = m.verts.size() * sizeof(float);
    const std::size_t iSz = m.idx.size() * sizeof(uint32_t);
    const double id = m8b_gpuUploadMesh((double)(std::uintptr_t)m.verts.data(), (double)vSz,
                                        (double)(std::uintptr_t)m.idx.data(), (double)iSz);
    if (id == 0.0) { fprintf(stderr, "[m8b-web] mesh upload failed\n"); return false; }
    out.vb = (std::uint64_t)id; // one registry id owns both GPU buffers on web
    out.ib = 0;
    out.vSize = vSz;
    out.iSize = iSz;
    out.vCount = (uint32_t)(m.verts.size() / 8);
    out.iCount = (uint32_t)m.idx.size();
    printf("[upload-web] mesh id=%u vCount=%u iCount=%u\n",
            (unsigned)out.vb, out.vCount, out.iCount);
    return true;
}

bool GfxContext::uploadAtlas(int w, int h, int mips, const std::vector<unsigned char>& rgba,
                             GfxImage* img, GfxImageView* view) {
    if (rgba.empty()) return false;
    const double id = m8b_gpuUploadAtlas(w, h, mips, (double)(std::uintptr_t)rgba.data());
    if (id == 0.0) { fprintf(stderr, "[m8b-web] atlas upload failed\n"); return false; }
    atlasTex_ = (std::uint64_t)id;
    *img = (GfxImage)atlasTex_;
    *view = (GfxImageView)atlasTex_; // the view is created inside setAtlas
    return true;
}

void GfxContext::setAtlas(GfxImageView view) {
    m8b_gpuSetAtlas((double)view);
}

#endif // __EMSCRIPTEN__