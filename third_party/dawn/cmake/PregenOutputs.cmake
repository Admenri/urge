# Pre-generated output lists for every Dawn code generator target.
# Each variable holds files relative to DAWN_BUILD_GEN_DIR (the committed gen/ dir).
# Generated once during extraction; the code generators are not shipped in this repo.

set(DAWN_VERSION_AUTOGEN_HEADERS
    "${DAWN_BUILD_GEN_DIR}/include/dawn/dawn_version.h"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/common/Version_autogen.h"
)
set(DAWN_VERSION_AUTOGEN_SOURCES
)

set(DAWN_GPU_INFO_AUTOGEN_HEADERS
    "${DAWN_BUILD_GEN_DIR}/src/dawn/common/GPUInfo_autogen.h"
)
set(DAWN_GPU_INFO_AUTOGEN_SOURCES
    "${DAWN_BUILD_GEN_DIR}/src/dawn/common/GPUInfo_autogen.cpp"
)

set(DAWN_HEADERS_GEN_HEADERS
    "${DAWN_BUILD_GEN_DIR}/include/dawn/webgpu.h"
    "${DAWN_BUILD_GEN_DIR}/include/dawn/dawn_proc_table.h"
)
set(DAWN_HEADERS_GEN_SOURCES
)

set(DAWNCPP_HEADERS_GEN_HEADERS
    "${DAWN_BUILD_GEN_DIR}/include/dawn/webgpu_cpp.h"
    "${DAWN_BUILD_GEN_DIR}/include/dawn/webgpu_cpp_print.h"
    "${DAWN_BUILD_GEN_DIR}/include/webgpu/webgpu_cpp_chained_struct.h"
)
set(DAWNCPP_HEADERS_GEN_SOURCES
)

set(DAWNPROC_GEN_HEADERS
)
set(DAWNPROC_GEN_SOURCES
    "${DAWN_BUILD_GEN_DIR}/src/dawn/dawn_proc.cpp"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/dawn_thread_dispatch_proc.cpp"
)

set(WEBGPU_HEADERS_GEN_HEADERS
    "${DAWN_BUILD_GEN_DIR}/webgpu-headers/webgpu.h"
    "${DAWN_BUILD_GEN_DIR}/include/webgpu_upstream/webgpu/webgpu_cpp.h"
    "${DAWN_BUILD_GEN_DIR}/include/webgpu_upstream/webgpu/webgpu_cpp_chained_struct.h"
    "${DAWN_BUILD_GEN_DIR}/include/webgpu_upstream/webgpu/webgpu_cpp_print.h"
)
set(WEBGPU_HEADERS_GEN_SOURCES
)

set(DAWN_NATIVE_UTILS_GEN_HEADERS
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/ValidationUtils_autogen.h"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/dawn_platform_autogen.h"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/wgpu_structs_autogen.h"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/wgpu_structs_defaults_autogen.h"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/ChainUtils_autogen.h"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/Features_autogen.h"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/webgpu_absl_format_autogen.h"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/ObjectType_autogen.h"
)
set(DAWN_NATIVE_UTILS_GEN_SOURCES
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/ValidationUtils_autogen.cpp"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/wgpu_structs_autogen.cpp"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/wgpu_structs_defaults_autogen.cpp"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/ProcTable.cpp"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/ChainUtils_autogen.cpp"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/Features_autogen.inl"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/webgpu_absl_format_autogen.cpp"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/webgpu_StreamImpl_autogen.cpp"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/ObjectType_autogen.cpp"
)

set(WEBGPU_DAWN_NATIVE_PROC_GEN_HEADERS
)
set(WEBGPU_DAWN_NATIVE_PROC_GEN_SOURCES
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/webgpu_dawn_native_proc.cpp"
)

set(DAWNCPP_MODULES_GEN_HEADERS
)
set(DAWNCPP_MODULES_GEN_SOURCES
    "${DAWN_BUILD_GEN_DIR}/include/dawn/webgpu.ixx"
)

set(DAWN_NATIVE_OPENGL_AUTOGEN_HEADERS
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/opengl/OpenGLFunctionsBase_autogen.h"
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/opengl/opengl_platform_autogen.h"
)
set(DAWN_NATIVE_OPENGL_AUTOGEN_SOURCES
    "${DAWN_BUILD_GEN_DIR}/src/dawn/native/opengl/OpenGLFunctionsBase_autogen.cpp"
)
