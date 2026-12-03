// Copyright 2025 The Dawn & Tint Authors
//
// Minimal consumer example for the slimmed-down Dawn extraction:
//   - add_subdirectory()s this repository,
//   - links the monolithic dawn::webgpu_dawn target,
//   - enumerates adapters, creates a device and submits a trivial clear pass.
//
// Build: cmake -S . -B build && cmake --build build
#include <cstdio>
#include <vector>

#include <dawn/native/DawnNative.h>
#include <webgpu/webgpu_cpp.h>

int main() {
    // Dawn may terminate the process without a CRT exit flush (e.g. when a
    // loaded backend DLL tears the process down), so make stdout unbuffered
    // to keep console output deterministic.
    setvbuf(stdout, nullptr, _IONBF, 0);

    // Linking dawn::webgpu_dawn auto-registers every compiled backend
    // (D3D11 / D3D12 / Vulkan / Null on a default Windows build).
    dawn::native::Instance instance;

    std::vector<dawn::native::Adapter> adapters = instance.EnumerateAdapters();
    printf("Found %zu adapter(s):\n", adapters.size());
    for (const auto& adapter : adapters) {
        wgpu::Adapter infoAdapter{adapter.Get()};
        wgpu::AdapterInfo info;
        infoAdapter.GetInfo(&info);
        printf("  - backend=%d\n", static_cast<int>(info.backendType));
    }
    if (adapters.empty()) {
        printf("No adapters found.\n");
        return 1;
    }

    WGPUDevice deviceHandle = adapters.front().CreateDevice();
    if (deviceHandle == nullptr) {
        printf("Failed to create device.\n");
        return 1;
    }
    wgpu::Device device{deviceHandle};

    // Submit a trivial render pass that clears a 64x64 RGBA8 texture.
    wgpu::TextureDescriptor texDesc;
    texDesc.label = "example";
    texDesc.size = {64, 64, 1};
    texDesc.format = wgpu::TextureFormat::RGBA8Unorm;
    texDesc.usage = wgpu::TextureUsage::RenderAttachment;
    wgpu::Texture texture = device.CreateTexture(&texDesc);

    wgpu::RenderPassColorAttachment attachment;
    attachment.view = texture.CreateView();
    attachment.loadOp = wgpu::LoadOp::Clear;
    attachment.storeOp = wgpu::StoreOp::Store;
    attachment.clearValue = {0.f, 1.f, 0.f, 1.f};

    wgpu::RenderPassDescriptor renderPass;
    renderPass.colorAttachmentCount = 1;
    renderPass.colorAttachments = &attachment;

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    encoder.BeginRenderPass(&renderPass).End();
    wgpu::CommandBuffer commandBuffer = encoder.Finish();
    device.GetQueue().Submit(1, &commandBuffer);
    device.Tick();

    printf("Device created and clear pass submitted successfully.\n");
    return 0;
}
