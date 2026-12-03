# Copyright 2025 The Dawn & Tint Authors
#
# Consumer example demonstrating how to integrate this Dawn extraction into
# another CMake project via add_subdirectory().
#
#   cmake -S . -B build -G Ninja
#   cmake --build build
#   ./build/consumer

cmake_minimum_required(VERSION 3.22)
project(DawnConsumerExample LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Pull in the Dawn repository (one level up from this directory).
# DAWN_BUILD_MONOLITHIC_LIBRARY defaults to STATIC, so a single
# `dawn::webgpu_dawn` target contains dawn native + procs + headers.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/.. DawnBuild)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE dawn::webgpu_dawn)

# The D3D backends load d3dcompiler_47.dll from next to the executable at
# runtime (upstream Dawn behavior). Copy it from the Windows SDK like the
# upstream tests/samples do.
if(WIN32)
    include(${CMAKE_CURRENT_SOURCE_DIR}/../third_party/CopyWindowsSDKDLL.cmake)
    AddCopyWindowsSDKDLLTarget(copy_d3dcompiler_dll_for_consumer "d3dcompiler_47.dll")
    add_dependencies(consumer copy_d3dcompiler_dll_for_consumer)
endif()
