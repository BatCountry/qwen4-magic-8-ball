# Qwen4 reimagining of a Magic 8 Ball toy

Careful prompting, cajoling and browbeating got Qwen4-35B-A3B at Q_8 to succeed in making a magic 8 ball simulation in Vulkan. This is not good code, do not emulate.

Needs cmake, a build toolchain, SDL3, and Vulkan headers

```sh
# Building
cmake -S . -B build
cmake --build build --parallel

```

## Web (WebAssembly + WebGPU) build

The `wasm` branch compiles the same C++ (geometry, physics, main loop) to
WASM via Emscripten and swaps the Vulkan renderer for a WebGPU backend
(`src/webcontext.cpp`). Architecture and deviations: `docs/wasm-port.md`.

Needs [Emscripten](https://emscripten.org) ≥ 4.0.9 (the SDL3 port is
experimental; older emsdk versions lack it) and a WebGPU-capable browser.

```sh
# Building (from an activated emsdk environment, so emcmake is on PATH)
emcmake cmake -S . -B build-web -G Ninja
cmake --build build-web --parallel

# Running: serve over http — the preloaded shader/font .data file is fetched
# at startup and file:// blocks that.
python3 -m http.server -d build-web 8080
# then open http://localhost:8080/m8b.html
```

WGSL shaders and the font are baked into `m8b.data` at build time (MEMFS
preload), so shader edits need a rebuild. Native and web builds are fully
independent directories (`build/` vs `build-web/`).
