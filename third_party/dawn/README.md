# Dawn (slimmed-down code extraction)

This is a slimmed-down, self-contained extraction of
[Dawn](https://dawn.googlesource.com/dawn) — the WebGPU implementation in
Chromium — intended to be consumed directly from other CMake projects via
`add_subdirectory()`. The source is taken from Chromium's
`third_party/dawn` (M156 branch).

Differences vs upstream Dawn:

- **All code generators were pre-run.** Their outputs are committed under
  `gen/` and listed in `cmake/PregenOutputs.cmake`. Dawn's own targets do not
  need Python at configure time anymore, and the generator scripts/templates
  are not shipped.
- **Removed non-library content**: the process-out-of-process `dawn_wire`
  layer, unit tests, fuzzers, samples, Node bindings, benchmarks, Kotlin
  bindings, Emscripten bindings, GN/Bazel build files and Chromium tooling.
- **Third-party dependencies are vendored** under `third_party/`:

  | dependency                | role                                              |
  |---------------------------|---------------------------------------------------|
  | `abseil-cpp`              | containers/strings/logging used by dawn and tint |
  | `spirv-headers`           | SPIR-V enum/grammar headers                      |
  | `spirv-tools`             | SPIR-V parsing/validation (Vulkan, GL ES)        |
  | `vulkan-headers`          | Vulkan API headers                               |
  | `vulkan-utility-libraries`| Vulkan helper headers                            |
  | `EGL-Registry`            | EGL headers for the OpenGL/ES backends           |
  | `OpenGL-Registry`         | GL headers + `gl.xml` for the OpenGL loader      |
  | `renderdoc`               | RenderDoc capture API headers                    |

  glslang (only used by tint's command-line tools) and protobuf (only used by
  tint's optional IR binary serialization) were dropped; those features are
  disabled. `dawn::partition_alloc` is Dawn's own std-based shim, so no
  PartitionAlloc sources are needed.

## Usage

```cmake
add_subdirectory(dawn)          # or wherever this directory lives

target_link_libraries(my_app PRIVATE dawn::webgpu_dawn)
```

- `dawn::webgpu_dawn` — monolithic library (dawn native + proc table + headers),
  built when `DAWN_BUILD_MONOLITHIC_LIBRARY` is on (default `STATIC`).
- Individual targets (`dawn::dawn_native`, `dawn::dawn_proc`, `dawn::dawn_headers`,
  `webgpu_cpp`, ...) are also available, see `src/*/CMakeLists.txt`.
- `DAWN_ENABLE_INSTALL=ON` adds install/export rules (`find_package(Dawn)`).

See `examples/` for a minimal `add_subdirectory` consumer that enumerates
adapters, creates a device and submits a clear pass.

## Main options

| option                        | default (Windows) | note                            |
|-------------------------------|-------------------|---------------------------------|
| `DAWN_ENABLE_D3D11`           | `ON`              |                                 |
| `DAWN_ENABLE_D3D12`           | `ON`              |                                 |
| `DAWN_ENABLE_VULKAN`          | `ON`              | pulls in SPIRV-Tools            |
| `DAWN_ENABLE_NULL`            | `ON`              |                                 |
| `DAWN_ENABLE_METAL`           | `OFF` (mac: `ON`) |                                 |
| `DAWN_ENABLE_DESKTOP_GL` / `DAWN_ENABLE_OPENGLES` | `OFF` (Linux: `ON`) | needs the vendored Khronos registries |
| `DAWN_BUILD_MONOLITHIC_LIBRARY` | `STATIC`        | `SHARED`, `STATIC` or `OFF`     |
| `DAWN_ENABLE_INSTALL`         | `OFF`             | install + `DawnConfig.cmake`    |
| `DAWN_BUILD_SAMPLES` / `DAWN_BUILD_TESTS` / node bindings / fuzzers | removed | not available in this extraction |

## Build notes

- Requires CMake ≥ 3.22 and a C++20 compiler. MSVC, clang, clang-cl, gcc and
  AppleClang toolchains are supported (same compiler matrix as upstream Dawn).
- **Platform support** — the CMake build is platform-generic; backend defaults
  follow the host platform and can be overridden with the `DAWN_ENABLE_*`
  cache options:

  | platform            | backends on by default                     | extra requirements              |
  |---------------------|--------------------------------------------|---------------------------------|
  | Windows / UWP       | D3D11, D3D12, Vulkan, Null                 | Windows SDK                     |
  | macOS               | Metal, Null                                | Xcode (Objective-C++ enabled automatically) |
  | iOS / tvOS          | Metal, Null                                | Xcode iOS toolchain             |
  | Linux               | Vulkan, OpenGL ES, desktop GL, Null        | X11/Wayland dev packages for surface support |
  | Android             | Vulkan, OpenGL ES, Null                    | NDK toolchain                   |

- The Emscripten runtime bindings (`emdawnwebgpu`) are **not** part of this
  extraction; configuring with the Emscripten toolchain fails early with an
  explicit error. All native platforms are unaffected.
- Python is only needed at **build** time when SPIRV-Tools is compiled
  (Vulkan/OpenGL ES backends enable it); Dawn's own codegen is pre-generated.
- Building a backend whose system SDK is absent fails only when that backend
  is enabled.
- `gen/` must be treated as part of the source tree: it contains the
  pre-generated headers/sources the build consumes. If `src/dawn/*.json` API
  definitions change, re-run the upstream Dawn generators and refresh `gen/`.

## License

See `LICENSE` (BSD 3-Clause, Dawn & Tint Authors). Vendored dependencies keep
their own licenses under `third_party/*/`.
