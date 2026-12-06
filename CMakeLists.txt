cmake_minimum_required(VERSION 3.20)
project(magic8ball CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    # ------------------------------------------------------------------------
    # Web target (emcmake). Requires emsdk >= 4.0.9 for the SDL3 port; see
    # docs/wasm-port.md. Vulkan/pkg-config/SDL3 discovery below does not apply:
    # SDL3 comes from the emscripten-ports sysroot (-sUSE_SDL=3) and rendering
    # goes through src/webcontext.cpp (WebGPU).
    #   emcmake cmake -B build-web -G Ninja && cmake --build build-web
    # Output: m8b.{html,js,wasm,data}. Serve over http — the .data preload is
    # fetched at startup and file:// blocks it, e.g.:
    #   python3 -m http.server -d build-web
    # ------------------------------------------------------------------------
    set(CMAKE_EXECUTABLE_SUFFIX ".html") # emcc then emits m8b.html + siblings
                                         # (idiom from emscripten's own cmake
                                         # test/cmake/target_html)

    add_executable(m8b
        src/main.cpp
        src/webcontext.cpp
        src/geom.cpp
        src/physics.cpp)
    target_include_directories(m8b PRIVATE src third_party)
    target_compile_options(m8b PRIVATE -Wall -Wextra -Wno-missing-field-initializers
                           "-sUSE_SDL=3") # ASYNCIFY is link-time only; passing it
                                          # at compile draws an ignored-setting warning
    target_link_options(m8b PRIVATE
        "-sUSE_SDL=3"           # SDL3 port (applies at compile and link)
        "-sASYNCIFY=1"          # EM_ASYNC_JS: async gpuInit + rAF pacing
        "-sSTACK_SIZE=1048576"  # headroom for asyncify unwind/rewind
        "-sALLOW_MEMORY_GROWTH=1" # scene build (mesh CPU buffers, atlas mips)
                                  # exceeds the default heap; all EM_JS heap
                                  # pointers are used within one synchronous
                                  # call, so view re-creation on growth is safe
        "-sMINIFY_HTML=0"       # Debian emscripten lacks html-minifier-terser (npm);
                                # the unminified shell is correct as generated
        "--shell-file=${CMAKE_SOURCE_DIR}/web/shell.html")

    # Preload WGSL shaders + font into MEMFS with explicit file@dest mappings:
    # main.cpp opens "./shaders/<name>.wgsl" and "assets/DejaVuSans-Bold.ttf"
    # relative to the VFS cwd ("/"). exeDir() returns "." on wasm.
    # NOTE: --preload-file=VALUE (equals form) is required — CMake de-duplicates
    # identical items in link options, which would collapse repeated bare
    # "--preload-file" flags into one and orphan the mappings as input files.
    foreach(f common.vert opaque.frag die.frag fluid.frag glass.frag decal.frag inner.frag)
        target_link_options(m8b PRIVATE
            "--preload-file=${CMAKE_SOURCE_DIR}/shaders/wgsl/${f}.wgsl@/shaders/${f}.wgsl")
    endforeach()
    target_link_options(m8b PRIVATE
        "--preload-file=${CMAKE_SOURCE_DIR}/web/assets/DejaVuSans-Bold.ttf@/assets/DejaVuSans-Bold.ttf")
else()
find_package(Vulkan REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)

# --- shaders: GLSL -> SPIR-V via glslc ---
set(SHADER_SRC ${CMAKE_SOURCE_DIR}/shaders)
set(SHADER_OUT ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_OUT})
set(SPV_FILES "")
foreach(f common.vert opaque.frag die.frag fluid.frag glass.frag decal.frag inner.frag)
    set(out ${SHADER_OUT}/${f}.spv)
    add_custom_command(
        OUTPUT ${out}
        COMMAND glslc --target-env=vulkan1.2 -O ${SHADER_SRC}/${f} -o ${out}
        DEPENDS ${SHADER_SRC}/${f}
        COMMENT "glslc ${f}")
    list(APPEND SPV_FILES ${out})
endforeach()
add_custom_target(shaders DEPENDS ${SPV_FILES})

add_executable(m8b
    src/main.cpp
    src/vkcontext.cpp
    src/geom.cpp
    src/physics.cpp)
add_dependencies(m8b shaders)
target_include_directories(m8b PRIVATE src third_party ${SDL3_INCLUDE_DIRS})
target_link_libraries(m8b PRIVATE Vulkan::Vulkan PkgConfig::SDL3)
target_compile_options(m8b PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif() # CMAKE_SYSTEM_NAME STREQUAL "Emscripten"