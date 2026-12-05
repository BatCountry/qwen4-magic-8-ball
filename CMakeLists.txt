cmake_minimum_required(VERSION 3.20)
project(magic8ball CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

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