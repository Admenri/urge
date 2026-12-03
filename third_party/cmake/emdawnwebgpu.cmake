# Let the selected Emscripten SDK supply its matching Dawn C/C++ headers and
# the bridge to the browser's WebGPU. Emscripten builds the port on demand.
target_compile_options(urge-webgpu INTERFACE "--use-port=emdawnwebgpu")
target_link_options(urge-webgpu INTERFACE "--use-port=emdawnwebgpu")
