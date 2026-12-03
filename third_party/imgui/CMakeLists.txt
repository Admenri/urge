cmake_minimum_required(VERSION 3.30)

# Dear ImGui (docking branch) with the SDL3 platform backend and Dawn WebGPU.
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set_source_files_properties(backends/imgui_impl_wgpu.cpp PROPERTIES LANGUAGE OBJCXX)
endif()

add_library(imgui-docking STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/imgui.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/imgui_draw.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/imgui_tables.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/imgui_widgets.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/backends/imgui_impl_wgpu.cpp"
)

target_include_directories(imgui-docking PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/backends>
)
target_compile_definitions(imgui-docking PUBLIC IMGUI_IMPL_WEBGPU_BACKEND_DAWN=1)

# Android links the shared SDL the Java glue loaded (see
# third_party/CMakeLists.txt); everywhere else it is the static copy.
if(ANDROID)
  set(_imgui_sdl_target SDL3::SDL3)
else()
  set(_imgui_sdl_target SDL3::SDL3-static)
endif()

target_link_libraries(imgui-docking PUBLIC ${_imgui_sdl_target} urge-webgpu)
