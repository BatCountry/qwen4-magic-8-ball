# WebAssembly / WebGPU port — architecture record

Branch: `wasm`. Goal: build the Magic 8 Ball simulator for the browser via
Emscripten (C/C++ → wasm) with **WebGPU** as the render API, replacing Vulkan.
The native Vulkan+SDL3 build on `main` must stay green throughout.

## Decisions (and why)

1. **Keep all C++ geometry/physics**, compiled to wasm. `src/geom.cpp`,
   `src/physics.cpp`, `src/scene.h`, `src/main.cpp` loop logic are portable
   already; only the renderer backend (`vkcontext.*`) is Vulkan-specific.
   A TS rewrite would throw away ~950 lines of tested mesh/physics code and
   require reimplementing stb_truetype glyph rasterization in JS. Rejected.
2. **WebGPU (not "real" Vulkan) in the browser.** Browsers expose no Vulkan;
   WebGPU is the sanctioned equivalent. The Khronos "Vulkan Video in browsers"
   story does not apply to app rendering. User confirmed direction 2026-12-05.
3. **Emscripten SDL3 port for windowing/input.** Verified via Context7
   (emscripten-core/emscripten docs, 2026-12): an initial SDL3 port ships in
   emsdk ≥ 4.0.4 (`-sUSE_SDL=3`, experimental). `main.cpp` uses only
   window create/resize/events/perf-counter → expected to work as-is except
   the `SDL_WINDOW_VULKAN` flag, which we drop under `__EMSCRIPTEN__`.
4. **Async device init via `EM_ASYNC_JS` + `-sASYNCIFY=1`.** Verified via
   Context7: `navigator.gpu.requestAdapter()/requestDevice()` are promises;
   `EM_ASYNC_JS` (documented in emscripten porting/asyncify.rst) lets the C++
   stack suspend across them, so the whole backend API stays synchronous and
   `main.cpp` needs no state machine. Everything after device creation
   (`createShaderModule`, `createRenderPipeline`, …) is sync WebGPU API.
5. **Manual GLSL → WGSL conversion** of the 7 shaders into `shaders/wgsl/`,
   instead of build-time SPIR-V→WGSL (Tint). Shaders are small (~220 lines
   total), use no derivatives, no compute; manual translation is reviewable
   and needs no extra toolchain. GLSL remains the reference for native.

## Backend design: `WebContext` replaces `VkContext`

New files: `src/webcontext.h`, `src/webcontext.cpp` (class `GfxContext`, with
an EM_JS/EM_ASYNC_JS shim; JS glue lives inline in webcontext.cpp unless it
grows past ~300 lines, then moves to a `web/gpu_glue.js` js-library).

The public surface mirrors what `main.cpp` actually calls:

```
bool init(SDL_Window* win, const char* title);
void shutdown();
bool beginFrame(const FrameData& fd);
void draw(const MeshGPU& m, GfxPipeline pl, const PushConstants& pc);
void endFrame();
void requestCapture(const std::string& path);
bool makePipeline(const char* vsPath, const char* fsPath, bool depthWrite,
                  bool blend, CullMode cull, GfxPipeline* out);
bool uploadMesh(const MeshCPU& m, MeshGPU& out);
bool uploadAtlas(int w, int h, int mips, const std::vector<unsigned char>& rgba,
                 GfxImage* img, GfxImageView* view);
void setAtlas(GfxImageView view);
void setDirty(bool d);
```

### Shared types (`src/types.h`, extracted from `vkcontext.h`)

`Vec3`, `PushConstants`, `FrameData`, `MeshCPU` move verbatim (no Vulkan/SDL
includes). Plus cross-backend aliases so `main.cpp` compiles unchanged apart
from the listed edits:

```cpp
enum class CullMode { None, Back, Front };
#ifdef __EMSCRIPTEN__
using GfxPipeline  = std::uint64_t;  // index into JS-side pipeline registry (+1)
using GfxImage     = std::uint64_t;  // atlas texture registry id
using GfxImageView = std::uint64_t;  // == GfxImage on web (view made in setAtlas)
#else
#include <vulkan/vulkan.h>
using GfxPipeline  = VkPipeline;
using GfxImage     = VkImage;
using GfxImageView = VkImageView;
#endif
```

`vkcontext.h` includes `types.h`, switches its API to `GfxPipeline`/`CullMode`
/`GfxImage`/`GfxImageView` (native types are identical aliases), and maps
`CullMode` → `VkCullModeFlags` inside `makePipeline`. Web `MeshGPU`:

```cpp
struct MeshGPU { std::uint64_t vb = 0, ib = 0;   // web: vb = mesh registry id
                 std::size_t vSize = 0, iSize = 0;
                 std::uint32_t vCount = 0, iCount = 0; };
```

(main.cpp only reads `vCount`/`iCount`.)

### WebGPU resource layout (single bind group for all pipelines)

Explicit `GPUBindLayout` (NOT 'auto' — several shaders declare fewer
resources than the group carries):

| binding | type                          | visibility        | content                                   |
|---------|-------------------------------|-------------------|-------------------------------------------|
| 0       | uniform buffer (128 B static) | VERTEX \| FRAGMENT| `FrameData`                               |
| 1       | uniform buffer (ring)        | VERTEX            | push-constant ring, 96 B per slot; one pre-built bind group per 256 B slot (no dynamic offsets) |
| 2       | texture_2d\<f32\>               | FRAGMENT          | die-inscription atlas (linear/clamp)      |
| 3       | sampler                        | FRAGMENT          | filtering sampler for binding 2           |

WGSL mirrors the C++ byte layouts exactly (both are uniform-buffer compatible):

```wgsl
struct Frame { viewProj: mat4x4<f32>, camPos: vec4<f32>, lightDir: vec4<f32>,
               p0: vec4<f32>, p1: vec4<f32> }        // 128 B; vec4 not vec3 to
                                                     // match C++ float[4] pad
struct Push  { model: mat4x4<f32>, tint: vec4<f32>, params: vec4<f32> } // 96 B
```

Push-constant ring: one `GPUBuffer` (e.g. 64 slots × 256 B = 16 KiB; WebGPU
requires dynamic offsets to be multiples of 256). Per draw: `queue.writeBuffer`
96 B from the wasm heap (`HEAPU8.subarray(pcPtr, pcPtr+96)`) into slot
`cursor++ % 64`, then `setBindGroup(0, group, [slot*256])`.

### Shader module map (GLSL → WGSL)

| GLSL                  | WGSL (`shaders/wgsl/`)   | bindings used      | notes                                |
|-----------------------|--------------------------|--------------------|--------------------------------------|
| `common.vert`         | `common.vert.wgsl`       | 0,1                | push → @group(0)@binding(1); frame UBO → @binding(0); outputs via `struct VertexOutput` @location(0..4) |
| `opaque.frag`         | `opaque.frag.wgsl`       | 0                  | straight port; all funcs exist in WGSL |
| `inner.frag`          | `inner.frag.wgsl`        | (none)             | only vTint; unlit                    |
| `die.frag`            | `die.frag.wgsl`          | 0                  | uses frame.p0.z                      |
| `fluid.frag`          | `fluid.frag.wgsl`        | 0                  |                                      |
| `glass.frag`          | `glass.frag.wgsl`        | 0                  |                                      |
| `decal.frag`          | `decal.frag.wgsl`        | 2,3               | `texture(atlas,uv)` → `textureSample(atlasTex, atlasSamp, vUV)` (implicit LOD ok in fragment) |

Conversion rules used: entry-point IO structs instead of global
`@location` vars; `mat3(m4)` ctor exists in WGSL; `frame.camPos.xyz` →
`frame.camPos.xyz` on vec4 (no change needed); no fwidth/derivatives anywhere;
sampler state (linear/linear, clamp-to-edge) set JS-side — Vulkan's `maxLod=16`
has no WGSL equivalent but the atlas mip count is below that anyway.

### Frame flow (per frame)

- `beginFrame(fd)`: EM_JS `gpuBeginFrame(fdPtr)` → read 128 B from
  `HEAPU8.subarray(ptr, ptr+128)` → `queue.writeBuffer(frameUBO, …)`;
  recreate depth texture if canvas size changed (dirty handling kept in C++:
  `setDirty` → next beginFrame reconfigures); `context.getCurrentTexture()
  .createView()`; create encoder + render pass with clear color
  `{0.045, 0.06, 0.115, 1}` and depth clear 1.0 (same as Vulkan path).
- `draw(...)`: EM_JS `gpuDraw(meshId, pipelineId, pcPtr)` → write ring slot,
  setPipeline/setBindGroup(dyn offset)/setVertexBuffer/setIndexBuffer('uint32')/
  drawIndexed(iCount).
- `endFrame()`: end pass, `queue.submit([encoder.finish()])`. WebGPU presents
  implicitly; no semaphores/fences/frame-in-flight bookkeeping (simpler than
  the Vulkan path, which used kMaxFrames=2).
- **No negative-height viewport**: WebGPU NDC +y-up maps to the canvas
  correctly with a plain `[0,0,w,h]` viewport (the Vulkan path needed the flip).

### Pipeline creation (`makePipeline`)

EM_ASYNC_JS (so validation errors can be caught via `pushErrorScope`/
`popErrorScope` and printed): decode WGSL text from wasm heap with
`new TextDecoder().decode(HEAPU8.subarray(p, p+len))`, `createShaderModule` ×2,
`createRenderPipeline({layout: explicitBindLayout, vertex: {module, entryPoint:
"main", buffers:[{arrayStride:32, attribute:{pos:float32x3@0, nrm:float32x3@12,
uv:float32x2@24}}]}, primitive: {topology:'triangle-list', frontFace:'ccw',
cullMode}, depthStencil: {format:'depth24plus'? — use 'depth32float' to match
VK_FORMAT_D32_SFLOAT, depthWriteEnabled, compare:'less'}, fragment targets:
[canvas format], blend chunk if blend: color src='src-alpha', dst=
'one-minus-src-alpha'; alpha src='one', dst='one-minus-src-alpha' (matches the
VK factor pair exactly)}. Store in JS array; return handle = index+1 as f64.

### Meshes / atlas uploads

- `uploadMesh(vertsPtr, vertsBytes, idxPtr, idxBytes)` via one EM_JS:
  create GPUBuffer(COPY_DST|VERTEX) and (COPY_DST|INDEX), `queue.writeBuffer`
  from `HEAPU8.subarray(...)`, store `{vb, ib}` in a JS registry; return id.
  (No staging copy needed — wasm heap is directly readable.)
- `uploadAtlas(w,h,mips,rgbaPtr)`: createTexture with `mipLevelCount: mips`,
  per-level `writeBuffer` at computed offsets/sizes (`(w>>m)*(h>>m)*4`),
  return texture id for both out params (view created in setAtlas).
- `setAtlas(texId)`: createView + build the single bind group
  (frameUBO, pushRing, {textureView, sampler}); store as JS state.

### Capture (`requestCapture`) — deviation

Vulkan path reads back the swapchain image → stb PNG → file. On web: after
`endFrame`, `canvas.toDataURL('image/png')`-style grab (EM_ASYNC_JS with
`convertToBlob`), then trigger a browser **download** named after the basename
of `path`. The `--shot/--auto` CLI flows are desktop-only in practice; this is
best-effort parity, not a goal. Filesystem write via Emscripten FS optional later.

## `main.cpp` edits (the complete list)

1. Include selection:
   `#ifdef __EMSCRIPTEN__ #include "webcontext.h" using VkContext = GfxContext;
   #else #include "vkcontext.h" #endif`
2. `VkPipeline plOpaque, …` → `GfxPipeline`; `VK_CULL_MODE_BACK_BIT/NONE/FRONT_BIT`
   → `CullMode::Back/None/Front`.
3. Shader paths: build names through a small helper that appends
   `.wgsl` (web) or `.spv` (native) instead of the six hardcoded `"*.spv"`
   strings, e.g. `auto S = [&](const char* n){ return sd + n + kShaderExt; };`
4. Default font path under `__EMSCRIPTEN__`: `"assets/DejaVuSans-Bold.ttf"`
   (preloaded into MEMFS); native default unchanged. `exeDir()` returns "." on
   wasm (readlink of /proc/self/exe fails) → shader dir "./shaders/" resolves
   against Emscripten cwd "/" → preload target must be `@shaders`.
5. Drop `SDL_WINDOW_VULKAN` from the window flags under `__EMSCRIPTEN__`
   (canvas-based port doesn't do Vulkan surfaces; flag may be rejected).
6. Loop top: `#ifdef __EMSCRIPTEN__ gfxWebYield(); #endif` — rAF pacing so the
   browser event loop runs between frames (see "Frame pacing on web" above).
7. Everything else (input, physics stepping, auto-script, camera math) compiles
   unchanged. `getenv("M8B_*")` debug hooks still work if env is passed at
   runtime (`Module.arguments`/shell query), harmless otherwise.

## Build integration (CMakeLists.txt)

Detect Emscripten: `if(CMAKE_SYSTEM_NAME STREQUAL "Emscripten")` (emcmake sets
it). Then:

- sources: swap `src/vkcontext.cpp` → `src/webcontext.cpp`; no `find_package(Vulkan)`,
  no pkg-config SDL3 (use `-sUSE_SDL=3` link flag instead).
- shader target: copy/convert only — WGSL files are pre-authored in
  `shaders/wgsl/`; add a custom target that copies them to `${SHADER_OUT_WGSL}`
  (keeps one output dir for preload).
- link flags: `-sUSE_SDL=3 -sASYNCIFY=1 -o ${CMAKE_BINARY_DIR}/web/index.html`
  (+ `--shell-file web/shell.html` optional, `-sMIN_WEBGL_VERSION`-style not
  needed; consider `-O3`, `-sALLOW_MEMORY_GROWTH=1`).
- preload: `--preload-file ${SHADER_OUT_WGSL}@shaders` and
  `--preload-file <font>@assets/DejaVuSans-Bold.ttf`. Font source: host copy of
  `/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf` committed under
  `web/assets/` (DejaVu license permits redistribution; include its license
  file) — avoids depending on a system path at runtime.
- keep the native (Vulkan) branch byte-for-byte behavior-identical: same
  targets, only the API-alias refactor touches it.

Verified build commands once emsdk lands (user installing):

```sh
emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web --parallel
# serve: cd build-web/web && python3 -m http.server 8080  (index.html + *.wasm/.data)
```

### Frame pacing on web (ASYNCIFY rAF yield)

A synchronous `while(running)` loop inside `main()` starves the browser event
loop: SDL port input handlers never fire and submitted frames never composite.
Fix: `gfxWebYield()` — an `EM_ASYNC_JS` that awaits one `requestAnimationFrame`
while the wasm stack stays suspended under ASYNCIFY — called at the **top of
each loop iteration** in main.cpp. The C++ loop shape stays identical to
native; events are queued by the time `SDL_PollEvent` runs, and each frame is
composited between iterations. (Verified via Context7: `EM_ASYNC_JS` +
`-sASYNCIFY=1` needs no `ASYNCIFY_IMPORTS`; emscripten Changelog 2.0.27.)

## Risks / open questions

- **SDL3 port fidelity** (experimental in emsdk 4.0.4+): event types used are
  basic (key/mouse/wheel/resize/quit). If the port misbehaves, fallback is an
  EM_JS input shim posting into the same SDL_PollEvent loop — decide after
  first browser run.
- **ASYNCIFY overhead**: only one await point (device init); steady-state loop
  is fully synchronous wasm. Stack-size defaults should be fine; revisit with
  `-sASYNCIFY_STACK_SIZE` if it overflows.
- **WGSL validation** can't be done locally until the toolchain exists; first
  `makePipeline` run in browser will surface compile errors (shim prints them
  via error scopes). Manual review against GLSL is the interim check.
- **depth32float** attachment support is universal in WebGPU implementations;
  if a device lacks it, fall back to depth24plus (note only).
- Capture-to-PNG parity is download-based via `canvas.toBlob` in the same task
  as submit (accepted deviation). The canvas texture is NOT a reliable
  `copyTextureToBuffer` source (usage flags aren't user-settable on all
  platforms — RENDER_ATTACHMENT-only on macOS Chrome per WebXR-JP findings),
  so no GPU readback path; `configure({usage: RENDER_ATTACHMENT|COPY_SRC})` is
  requested as a hint and ignored where unsupported. If toBlob comes back
  empty on a target browser, the fallback would be double-rendering capture
  frames into an owned COPY_SRC texture — not implemented.
- RESOLVED at first real-browser run (user's Chrome, 2026-12-05): dynamic
  offsets on the push ring failed with "Dynamic binding offset index 0 with
  offset 256 would overrun the buffer bound to BindGroup … the binding binds
  bytes 0..16384, meaning the maximum the binding can be offset is 0 bytes".
  Dawn bounds a dynamic offset by the bound range's headroom
  (bufferSize − boundSize), and a full-buffer bind-group entry leaves zero.
  Fix: drop `hasDynamicOffset` entirely — `m8b_gpuSetAtlas` pre-builds 64
  bind groups, one per ring slot, each declaring its exact 96 B subrange.
  NOTE: headless Chrome in this container never surfaced these errors (its
  WebGPU instance dies at submit before recording-time validation reaches the
  error listener), so real-browser runs are the only witness for draw-path
  validation; treat "headless smoke clean" as necessary-not-sufficient.
- RESOLVED at first smoke test (Chrome 157, emscripten 7.0.1): the combined
  texture+sampler layout entry is rejected — gpuweb#5313 (merged Oct 2025)
  made GPUBindGroupLayoutEntry members exactly one-of, so the atlas now uses
  binding 2 (texture) + binding 3 (sampler). Bind-group `resource` values are
  passed as the objects themselves (GPUTextureView / GPUSampler); there is no
  nested `{textureView, sampler}` dictionary form. Also fixed: WGSL has no
  mat3x3(mat4x4) constructor (GLSL-only) — common.vert.wgsl builds the
  upper-left 3x3 by column.

## Status checklist

- [x] branch `wasm` created
- [x] source + shader survey (this doc's tables derive from it)
- [x] docs/wasm-port.md committed (084eb7d)
- [x] shaders/wgsl/*.wgsl (7 files) (3a41d68)
- [x] src/types.h + vkcontext.{h,cpp} alias refactor; native rebuild green (cbcce45)
- [x] src/webcontext.{h,cpp} (8d9e819)
- [x] main.cpp #ifdef edits (cbcce45, 8d9e819)
- [x] CMake Emscripten branch + web assets (font, shell) (e3e7e13) — untested
      until emsdk lands; flag semantics verified against emscripten docs/tests
- [x] build-web links (emscripten 7.0.1, Chrome-era flags; needed
      `-sALLOW_MEMORY_GROWTH` for the scene build and `-sMINIFY_HTML=0`
      because Debian's emscripten lacks html-minifier-terser)
- [x] headless wiring smoke test (Chrome 157, 2026-12-05): WebGPU adapter/
      device/canvas init OK, all 6 pipelines validate against real Chrome
      (this caught the gpuweb#5313 bind-split and the WGSL mat3x3 gap),
      7 meshes + atlas uploaded, bind group live, ~3.3k draws submitted over
      7 s with zero validation errors/exceptions, app loop running
- [x] on-screen pixels in a real browser (user's Chrome, 2026-12-05): the
      Magic 8 Ball renders after the per-slot bind-group fix. Not verifiable
      in this container — headless Chrome 157 tears down the WebGPU instance
      after submit (a minimal correct red-clear page also shows nothing:
      mapAsync fails with "external Instance reference no longer exists",
      screencast/screenshot show an empty canvas under every flag combo
      tried), so a real browser was the only possible witness for
      orientation/aspect/capture.
- [x] README web-build section