// Direct3D 12 implementation of upstream native/gpu/gpu.h, matching the
// drawing semantics of its software reference, gpu-host.c: a 1280x720
// target, triangles in pixel coordinates, premultiplied 0xRRGGBBAA vertex
// colors multiplied by a bilinear, edge-clamped texture sample, and
// ONE, INV_SRC_ALPHA blending for color and alpha alike.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
#include "gpu.h"
}
#include "gpu-d3d12.h"

#include <rnxD3d12AlphaPixelShader.h>
#include <rnxD3d12RgbaPixelShader.h>
#include <rnxD3d12VertexShader.h>

using Microsoft::WRL::ComPtr;

namespace {

#ifndef RNX_D3D12_ARENA_VERTICES
#define RNX_D3D12_ARENA_VERTICES (2 * 1024 * 1024)  // gpu-host.c's arena
#endif
constexpr UINT SlotCount = 2;        // frames the CPU may record ahead of the GPU
constexpr UINT MaxTextures = 4096;
constexpr DXGI_FORMAT TargetFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr UINT64 MinUploadBytes = 8u << 20;

struct Texture {
    ComPtr<ID3D12Resource> resource;
    uint8_t* pixels;
    uint32_t width, height, pitchInBytes;
    GpuTextureFormat format;
    D3D12_RESOURCE_STATES state;
    bool dirty;
};

// Upload memory one frame writes. The GPU reads it until the slot's fence.
struct UploadBuffer {
    ComPtr<ID3D12Resource> resource;
    uint8_t* bytes = nullptr;
    UINT64 capacity = 0, used = 0;
};

struct Slot {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12Resource> arena;
    GpuVertex* vertices = nullptr;
    uint32_t verticesUsed = 0;
    UploadBuffer upload;
    std::vector<UploadBuffer> retired;  // outgrown this frame, freed at reuse
    UINT64 fence = 0;
};

struct Backend {
    IUnknown* window = nullptr;
    char error[256] = {};
    bool ready = false, inFrame = false;

    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12GraphicsCommandList> commands;
    ComPtr<ID3D12CommandAllocator> utilityAllocator;
    ComPtr<ID3D12Fence> fence;
    HANDLE fenceEvent = nullptr;
    UINT64 fenceValue = 0;

    ComPtr<IDXGISwapChain3> swapChain;
    ComPtr<IDXGIOutput> output;
    ComPtr<ID3D12Resource> targets[SlotCount];
    D3D12_RESOURCE_STATES targetStates[SlotCount] = {};
    ComPtr<ID3D12DescriptorHeap> rtvHeap, srvHeap;
    UINT rtvStride = 0, srvStride = 0;
    ComPtr<ID3D12Resource> readback;

    ComPtr<ID3D12RootSignature> rootSignature;
    ComPtr<ID3D12PipelineState> alphaPipeline, rgbaPipeline;
    ID3D12PipelineState* boundPipeline = nullptr;
    uint32_t boundTexture = 0;

    Slot slots[SlotCount];
    uint64_t frameNumber = 0;   // frames begun
    UINT target = 0, lastTarget = UINT(-1);
    std::vector<Texture> textures;
    GpuFrontBuffer cpuFrontBuffer = {};

    LARGE_INTEGER frequency = {}, vblankBase = {};
    uint64_t fenceWaitMicroseconds = 0;
    uint32_t vblankCount = 0;
};

Backend gpu;

bool fail(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return false;
    if (!gpu.error[0]) std::snprintf(gpu.error, sizeof gpu.error, "%s failed: 0x%08lX", what, (unsigned long)result);
    gpu.ready = false;
    gpu.inFrame = false;
    return true;
}

uint64_t now_microseconds() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return uint64_t(now.QuadPart) * 1000000 / uint64_t(gpu.frequency.QuadPart);
}

// A removed device reports UINT64_MAX as completed, so waits end.
bool wait_for_fence(UINT64 value, DWORD timeoutMs) {
    if (gpu.fence->GetCompletedValue() >= value) return true;
    if (fail(gpu.fence->SetEventOnCompletion(value, gpu.fenceEvent), "SetEventOnCompletion")) return true;
    WaitForSingleObjectEx(gpu.fenceEvent, timeoutMs, FALSE);
    return gpu.fence->GetCompletedValue() >= value;
}

UINT64 signal() {
    fail(gpu.queue->Signal(gpu.fence.Get(), ++gpu.fenceValue), "Signal");
    return gpu.fenceValue;
}

ComPtr<ID3D12Resource> create_buffer(D3D12_HEAP_TYPE type, UINT64 size, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES heap = {type};
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> buffer;
    fail(gpu.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
        IID_PPV_ARGS(&buffer)), "CreateCommittedResource(buffer)");
    return buffer;
}

void* map(ID3D12Resource* resource) {
    void* bytes = nullptr;
    D3D12_RANGE noRead = {0, 0};
    if (!resource || fail(resource->Map(0, &noRead, &bytes), "Map")) return nullptr;
    return bytes;
}

// Space for size bytes in this frame's upload memory, aligned for texture copies.
uint8_t* upload_space(UINT64 size, ID3D12Resource** resource, UINT64* offset) {
    Slot& slot = gpu.slots[gpu.frameNumber % SlotCount];
    UploadBuffer& upload = slot.upload;
    UINT64 start = (upload.used + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) & ~UINT64(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1);
    if (!upload.resource || start + size > upload.capacity) {
        if (upload.resource) slot.retired.push_back(std::move(upload));
        UploadBuffer grown;
        grown.capacity = std::max({MinUploadBytes, size, upload.capacity * 2});
        grown.resource = create_buffer(D3D12_HEAP_TYPE_UPLOAD, grown.capacity, D3D12_RESOURCE_STATE_GENERIC_READ);
        grown.bytes = static_cast<uint8_t*>(map(grown.resource.Get()));
        if (!grown.bytes) return nullptr;
        upload = std::move(grown);
        start = 0;
    }
    upload.used = start + size;
    *resource = upload.resource.Get();
    *offset = start;
    return upload.bytes + start;
}

void transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES& state, D3D12_RESOURCE_STATES next) {
    if (state == next) return;
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = state;
    barrier.Transition.StateAfter = next;
    gpu.commands->ResourceBarrier(1, &barrier);
    state = next;
}

// Copies pixels laid out with a 256-byte pitch, as gpu_create_texture
// allocates them, into a texture or render target of the same size.
void copy_pixels(ID3D12Resource* destination, const uint8_t* pixels, DXGI_FORMAT format,
                 uint32_t width, uint32_t height, uint32_t pitchInBytes) {
    ID3D12Resource* source = nullptr;
    UINT64 offset = 0;
    uint8_t* bytes = upload_space(UINT64(pitchInBytes) * height, &source, &offset);
    if (!bytes) return;
    std::memcpy(bytes, pixels, size_t(pitchInBytes) * height);
    D3D12_TEXTURE_COPY_LOCATION to = {destination, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
    D3D12_TEXTURE_COPY_LOCATION from = {source, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
    from.PlacedFootprint = {offset, {format, width, height, 1, pitchInBytes}};
    gpu.commands->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
}

void upload_texture(uint32_t handle) {
    Texture& texture = gpu.textures[handle - 1];
    transition(texture.resource.Get(), texture.state, D3D12_RESOURCE_STATE_COPY_DEST);
    copy_pixels(texture.resource.Get(), texture.pixels,
        texture.format == GPU_TEXTURE_ALPHA8 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM,
        texture.width, texture.height, texture.pitchInBytes);
    transition(texture.resource.Get(), texture.state, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    texture.dirty = false;
}

bool create_pipelines() {
    D3D12_ROOT_PARAMETER parameters[2] = {};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants = {0, 0, 2};
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable = {1, &range};
    parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC root = {2, parameters, 1, &sampler,
        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    ComPtr<ID3DBlob> blob, error;
    if (fail(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error), "D3D12SerializeRootSignature")) return false;
    if (fail(gpu.device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
        IID_PPV_ARGS(&gpu.rootSignature)), "CreateRootSignature")) return false;

    const D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(GpuVertex, x), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(GpuVertex, u), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32_UINT, 0, offsetof(GpuVertex, rgba), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline = {};
    pipeline.pRootSignature = gpu.rootSignature.Get();
    pipeline.VS = {rnxD3d12VertexShader, sizeof(rnxD3d12VertexShader)};
    D3D12_RENDER_TARGET_BLEND_DESC& blend = pipeline.BlendState.RenderTarget[0];
    blend.BlendEnable = TRUE;
    blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blend.LogicOp = D3D12_LOGIC_OP_NOOP;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pipeline.SampleMask = UINT_MAX;
    pipeline.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pipeline.RasterizerState.DepthClipEnable = TRUE;
    pipeline.InputLayout = {layout, UINT(std::size(layout))};
    pipeline.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipeline.NumRenderTargets = 1;
    pipeline.RTVFormats[0] = TargetFormat;
    pipeline.SampleDesc.Count = 1;
    pipeline.PS = {rnxD3d12AlphaPixelShader, sizeof(rnxD3d12AlphaPixelShader)};
    if (fail(gpu.device->CreateGraphicsPipelineState(&pipeline, IID_PPV_ARGS(&gpu.alphaPipeline)), "CreateGraphicsPipelineState(alpha)")) return false;
    pipeline.PS = {rnxD3d12RgbaPixelShader, sizeof(rnxD3d12RgbaPixelShader)};
    return !fail(gpu.device->CreateGraphicsPipelineState(&pipeline, IID_PPV_ARGS(&gpu.rgbaPipeline)), "CreateGraphicsPipelineState(rgba)");
}

bool create_targets() {
    D3D12_DESCRIPTOR_HEAP_DESC heap = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, SlotCount};
    if (fail(gpu.device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&gpu.rtvHeap)), "CreateDescriptorHeap(RTV)")) return false;
    gpu.rtvStride = gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    if (gpu.window) {
        // The UI is laid out at 1280x720; the console scales it to the display.
        ComPtr<IDXGIFactory2> factory;
        if (fail(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2")) return false;
        DXGI_SWAP_CHAIN_DESC1 desc = {};
        desc.Width = GPU_WIDTH;
        desc.Height = GPU_HEIGHT;
        desc.Format = TargetFormat;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = SlotCount;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        ComPtr<IDXGISwapChain1> swapChain;
        if (fail(factory->CreateSwapChainForCoreWindow(gpu.queue.Get(), gpu.window, &desc, nullptr, &swapChain), "CreateSwapChainForCoreWindow")) return false;
        if (fail(swapChain.As(&gpu.swapChain), "IDXGISwapChain3")) return false;
        if (FAILED(gpu.swapChain->GetContainingOutput(&gpu.output))) gpu.output.Reset();
    } else {
        gpu.readback = create_buffer(D3D12_HEAP_TYPE_READBACK, UINT64(GPU_WIDTH) * GPU_HEIGHT * 4, D3D12_RESOURCE_STATE_COPY_DEST);
        if (!gpu.readback) return false;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = gpu.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT index = 0; index < SlotCount; index++) {
        if (gpu.swapChain) {
            if (fail(gpu.swapChain->GetBuffer(index, IID_PPV_ARGS(&gpu.targets[index])), "GetBuffer")) return false;
        } else {
            D3D12_HEAP_PROPERTIES heapType = {D3D12_HEAP_TYPE_DEFAULT};
            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = GPU_WIDTH;
            desc.Height = GPU_HEIGHT;
            desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.Format = TargetFormat;
            desc.SampleDesc.Count = 1;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            if (fail(gpu.device->CreateCommittedResource(&heapType, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&gpu.targets[index])), "CreateCommittedResource(target)")) return false;
        }
        gpu.targetStates[index] = D3D12_RESOURCE_STATE_PRESENT;
        gpu.device->CreateRenderTargetView(gpu.targets[index].Get(), nullptr, {rtv.ptr + index * gpu.rtvStride});
    }
    return true;
}

bool create_device() {
    QueryPerformanceFrequency(&gpu.frequency);
    QueryPerformanceCounter(&gpu.vblankBase);
    if (fail(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&gpu.device)), "D3D12CreateDevice")) return false;
    D3D12_COMMAND_QUEUE_DESC queue = {D3D12_COMMAND_LIST_TYPE_DIRECT};
    if (fail(gpu.device->CreateCommandQueue(&queue, IID_PPV_ARGS(&gpu.queue)), "CreateCommandQueue")) return false;
    if (fail(gpu.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&gpu.utilityAllocator)), "CreateCommandAllocator")) return false;
    for (Slot& slot : gpu.slots) {
        if (fail(gpu.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator)), "CreateCommandAllocator")) return false;
        slot.arena = create_buffer(D3D12_HEAP_TYPE_UPLOAD, UINT64(RNX_D3D12_ARENA_VERTICES) * sizeof(GpuVertex), D3D12_RESOURCE_STATE_GENERIC_READ);
        slot.vertices = static_cast<GpuVertex*>(map(slot.arena.Get()));
        if (!slot.vertices) return false;
    }
    if (fail(gpu.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, gpu.utilityAllocator.Get(),
        nullptr, IID_PPV_ARGS(&gpu.commands)), "CreateCommandList")) return false;
    if (fail(gpu.commands->Close(), "Close")) return false;
    if (fail(gpu.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gpu.fence)), "CreateFence")) return false;
    gpu.fenceEvent = CreateEventExW(nullptr, nullptr, 0, EVENT_ALL_ACCESS);
    if (!gpu.fenceEvent) return !fail(HRESULT_FROM_WIN32(GetLastError()), "CreateEventEx");

    D3D12_DESCRIPTOR_HEAP_DESC heap = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, MaxTextures, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
    if (fail(gpu.device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&gpu.srvHeap)), "CreateDescriptorHeap(SRV)")) return false;
    gpu.srvStride = gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return create_pipelines() && create_targets();
}

bool create_texture_resource(Texture& texture, uint32_t handle) {
    D3D12_HEAP_PROPERTIES heap = {D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = texture.width;
    desc.Height = texture.height;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = texture.format == GPU_TEXTURE_ALPHA8 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    if (fail(gpu.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture.resource)), "CreateCommittedResource(texture)")) return false;
    texture.state = D3D12_RESOURCE_STATE_COPY_DEST;
    D3D12_CPU_DESCRIPTOR_HANDLE srv = gpu.srvHeap->GetCPUDescriptorHandleForHeapStart();
    srv.ptr += SIZE_T(handle - 1) * gpu.srvStride;
    gpu.device->CreateShaderResourceView(texture.resource.Get(), nullptr, srv);
    return true;
}

// Starts recording into the next frame slot once the GPU has finished with it.
bool open_frame() {
    if (!gpu.ready || gpu.inFrame) return false;
    gpu.frameNumber++;
    Slot& slot = gpu.slots[gpu.frameNumber % SlotCount];
    uint64_t start = now_microseconds();
    wait_for_fence(slot.fence, INFINITE);
    gpu.fenceWaitMicroseconds += now_microseconds() - start;
    slot.verticesUsed = 0;
    slot.upload.used = 0;
    slot.retired.clear();
    if (fail(slot.allocator->Reset(), "CommandAllocator::Reset")) return false;
    if (fail(gpu.commands->Reset(slot.allocator.Get(), nullptr), "CommandList::Reset")) return false;
    gpu.target = gpu.swapChain ? gpu.swapChain->GetCurrentBackBufferIndex() : UINT(gpu.frameNumber % SlotCount);
    gpu.boundPipeline = nullptr;
    gpu.boundTexture = 0;
    gpu.inFrame = true;
    return true;
}

void close_frame() {
    if (!gpu.inFrame) return;
    gpu.inFrame = false;
    transition(gpu.targets[gpu.target].Get(), gpu.targetStates[gpu.target], D3D12_RESOURCE_STATE_PRESENT);
    if (fail(gpu.commands->Close(), "CommandList::Close")) return;
    ID3D12CommandList* lists[] = {gpu.commands.Get()};
    gpu.queue->ExecuteCommandLists(1, lists);
    if (gpu.swapChain && fail(gpu.swapChain->Present(1, 0), "Present")) return;
    gpu.slots[gpu.frameNumber % SlotCount].fence = signal();
    gpu.lastTarget = gpu.target;
}

}  // namespace

extern "C" {

void gpu_d3d12_set_core_window(void* coreWindow) {
    gpu.window = static_cast<IUnknown*>(coreWindow);
}

const char* gpu_d3d12_error(void) {
    return gpu.error[0] ? gpu.error : nullptr;
}

void gpu_init(void) {
    if (gpu.ready || gpu.error[0]) return;
    gpu.cpuFrontBuffer.pixels = static_cast<uint32_t*>(std::calloc(GPU_WIDTH * GPU_HEIGHT, 4));
    gpu.ready = true;
    if (!create_device()) gpu.ready = false;
}

// The microcode belongs to the Xbox 360 command processor; Direct3D needs none.
void gpu_init_with_microcode(const uint32_t*, const uint32_t*) {
    gpu_init();
}

bool gpu_finish(uint32_t timeoutMs) {
    if (!gpu.ready) return true;
    return wait_for_fence(signal(), timeoutMs);
}

void gpu_shutdown(void) {
    if (gpu.ready) gpu_finish(INFINITE);
    for (Texture& texture : gpu.textures) texture.resource.Reset();
    for (Slot& slot : gpu.slots) slot = Slot();
    for (auto& target : gpu.targets) target.Reset();
    gpu.output.Reset();
    gpu.swapChain.Reset();
    gpu.readback.Reset();
    gpu.alphaPipeline.Reset();
    gpu.rgbaPipeline.Reset();
    gpu.rootSignature.Reset();
    gpu.rtvHeap.Reset();
    gpu.srvHeap.Reset();
    gpu.commands.Reset();
    gpu.utilityAllocator.Reset();
    gpu.fence.Reset();
    gpu.queue.Reset();
    gpu.device.Reset();
    if (gpu.fenceEvent) CloseHandle(gpu.fenceEvent);
    gpu.fenceEvent = nullptr;
    gpu.ready = gpu.inFrame = false;
}

// The guide and other system overlays are composited by the console itself.
bool gpu_is_system_ui_drawing(void) {
    return false;
}

void gpu_wait_vblank(void) {
    gpu.vblankCount++;
    if (gpu.output && SUCCEEDED(gpu.output->WaitForVBlank())) return;
    // No output to wait on: sleep to the next 60 Hz tick instead.
    if (!gpu.frequency.QuadPart) QueryPerformanceFrequency(&gpu.frequency);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const int64_t period = gpu.frequency.QuadPart / 60;
    const int64_t next = (now.QuadPart - gpu.vblankBase.QuadPart) / period * period + period + gpu.vblankBase.QuadPart;
    const int64_t remaining = (next - now.QuadPart) * 1000 / gpu.frequency.QuadPart;
    if (remaining > 1) Sleep(DWORD(remaining - 1));
    do QueryPerformanceCounter(&now);
    while (now.QuadPart < next);
}

uint32_t gpu_vblank_count(void) {
    return gpu.vblankCount;
}

// The CPU framebuffer path: 0xRRGGBBAA pixels, as on the Xbox 360.
GpuFrontBuffer* gpu_back_buffer(void) {
    return &gpu.cpuFrontBuffer;
}

void gpu_present(void) {
    if (!open_frame()) return;
    static std::vector<uint32_t> bytes;
    bytes.resize(GPU_WIDTH * GPU_HEIGHT);
    for (size_t index = 0; index < bytes.size(); index++) {
        const uint32_t pixel = gpu.cpuFrontBuffer.pixels[index];
        bytes[index] = (pixel >> 24) | ((pixel >> 8) & 0xFF00) | ((pixel << 8) & 0xFF0000) | (pixel << 24);
    }
    ID3D12Resource* target = gpu.targets[gpu.target].Get();
    transition(target, gpu.targetStates[gpu.target], D3D12_RESOURCE_STATE_COPY_DEST);
    copy_pixels(target, reinterpret_cast<const uint8_t*>(bytes.data()), TargetFormat, GPU_WIDTH, GPU_HEIGHT, GPU_WIDTH * 4);
    close_frame();
}

// Pixels stay in CPU memory the caller writes; gpu_texture_changed marks
// them for upload, which happens before the texture's next draw. The
// returned physicalAddress is the backend's handle for the texture.
GpuTexture gpu_create_texture(uint32_t width, uint32_t height, GpuTextureFormat format) {
    const uint32_t bytesPerPixel = format == GPU_TEXTURE_ALPHA8 ? 1 : 4;
    const uint32_t pitchInBytes = (width * bytesPerPixel + 255) & ~255u;
    uint8_t* pixels = static_cast<uint8_t*>(std::calloc(pitchInBytes, height ? height : 1));
    uint32_t handle = 0;
    if (gpu.ready && width && height && gpu.textures.size() < MaxTextures) {
        Texture texture = {nullptr, pixels, width, height, pitchInBytes, format, D3D12_RESOURCE_STATE_COMMON, true};
        handle = uint32_t(gpu.textures.size() + 1);
        if (create_texture_resource(texture, handle)) gpu.textures.push_back(std::move(texture));
        else handle = 0;
    }
    return GpuTexture{pixels, handle, width, height, pitchInBytes, format};
}

void gpu_texture_changed(const GpuTexture* texture) {
    if (texture && texture->physicalAddress && texture->physicalAddress <= gpu.textures.size())
        gpu.textures[texture->physicalAddress - 1].dirty = true;
}

uint32_t gpu_frames_in_flight(void) {
    if (!gpu.ready) return 0;
    const UINT64 completed = gpu.fence->GetCompletedValue();
    uint32_t count = 0;
    for (const Slot& slot : gpu.slots) count += slot.fence > completed;
    return count;
}

uint32_t gpu_take_fence_wait_microseconds(void) {
    const uint64_t waited = gpu.fenceWaitMicroseconds;
    gpu.fenceWaitMicroseconds = 0;
    return uint32_t(std::min<uint64_t>(waited, UINT32_MAX));
}

void gpu_begin_frame(uint32_t clearRgba) {
    if (!open_frame()) return;
    ID3D12Resource* target = gpu.targets[gpu.target].Get();
    transition(target, gpu.targetStates[gpu.target], D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = gpu.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += SIZE_T(gpu.target) * gpu.rtvStride;
    const float clear[4] = {(clearRgba >> 24) / 255.0f, ((clearRgba >> 16) & 0xFF) / 255.0f,
                            ((clearRgba >> 8) & 0xFF) / 255.0f, (clearRgba & 0xFF) / 255.0f};
    gpu.commands->ClearRenderTargetView(rtv, clear, 0, nullptr);
    gpu.commands->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    const D3D12_VIEWPORT viewport = {0, 0, float(GPU_WIDTH), float(GPU_HEIGHT), 0, 1};
    const D3D12_RECT scissor = {0, 0, GPU_WIDTH, GPU_HEIGHT};
    gpu.commands->RSSetViewports(1, &viewport);
    gpu.commands->RSSetScissorRects(1, &scissor);
    gpu.commands->SetGraphicsRootSignature(gpu.rootSignature.Get());
    ID3D12DescriptorHeap* heaps[] = {gpu.srvHeap.Get()};
    gpu.commands->SetDescriptorHeaps(1, heaps);
    const float pixelToClip[2] = {2.0f / GPU_WIDTH, -2.0f / GPU_HEIGHT};
    gpu.commands->SetGraphicsRoot32BitConstants(0, 2, pixelToClip, 0);
    gpu.commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

GpuVertex* gpu_allocate_vertices(uint32_t count) {
    if (!gpu.inFrame) return nullptr;
    Slot& slot = gpu.slots[gpu.frameNumber % SlotCount];
    if (count > RNX_D3D12_ARENA_VERTICES - slot.verticesUsed) return nullptr;
    GpuVertex* vertices = slot.vertices + slot.verticesUsed;
    slot.verticesUsed += count;
    return vertices;
}

void gpu_draw_triangles(const GpuTexture* texture, const GpuVertex* vertices, uint32_t count) {
    count -= count % 3;
    if (!gpu.inFrame || !texture || !vertices || !count) return;
    const uint32_t handle = texture->physicalAddress;
    if (!handle || handle > gpu.textures.size()) return;
    Slot& slot = gpu.slots[gpu.frameNumber % SlotCount];

    // Vertices from elsewhere than this frame's arena are copied into it.
    size_t first = size_t(vertices - slot.vertices);
    if (vertices < slot.vertices || first + count > slot.verticesUsed) {
        GpuVertex* copy = gpu_allocate_vertices(count);
        if (!copy) return;
        std::memcpy(copy, vertices, size_t(count) * sizeof(GpuVertex));
        first = size_t(copy - slot.vertices);
    }

    if (gpu.textures[handle - 1].dirty) upload_texture(handle);
    ID3D12PipelineState* pipeline = texture->format == GPU_TEXTURE_ALPHA8 ? gpu.alphaPipeline.Get() : gpu.rgbaPipeline.Get();
    if (pipeline != gpu.boundPipeline) {
        gpu.commands->SetPipelineState(pipeline);
        gpu.boundPipeline = pipeline;
    }
    if (handle != gpu.boundTexture) {
        D3D12_GPU_DESCRIPTOR_HANDLE srv = gpu.srvHeap->GetGPUDescriptorHandleForHeapStart();
        srv.ptr += UINT64(handle - 1) * gpu.srvStride;
        gpu.commands->SetGraphicsRootDescriptorTable(1, srv);
        gpu.boundTexture = handle;
    }
    const D3D12_VERTEX_BUFFER_VIEW view = {slot.arena->GetGPUVirtualAddress() + first * sizeof(GpuVertex),
                                           UINT(count * sizeof(GpuVertex)), sizeof(GpuVertex)};
    gpu.commands->IASetVertexBuffers(0, 1, &view);
    gpu.commands->DrawInstanced(count, 1, 0, 0);
}

void gpu_end_frame(void) {
    close_frame();
}

bool gpu_d3d12_read_frame(uint8_t* rgba) {
    if (!gpu.ready || gpu.inFrame || !gpu.readback || gpu.lastTarget >= SlotCount) return false;
    if (fail(gpu.utilityAllocator->Reset(), "CommandAllocator::Reset")) return false;
    if (fail(gpu.commands->Reset(gpu.utilityAllocator.Get(), nullptr), "CommandList::Reset")) return false;
    const UINT index = gpu.lastTarget;
    transition(gpu.targets[index].Get(), gpu.targetStates[index], D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION to = {gpu.readback.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
    to.PlacedFootprint = {0, {TargetFormat, GPU_WIDTH, GPU_HEIGHT, 1, GPU_WIDTH * 4}};
    D3D12_TEXTURE_COPY_LOCATION from = {gpu.targets[index].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
    gpu.commands->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    transition(gpu.targets[index].Get(), gpu.targetStates[index], D3D12_RESOURCE_STATE_PRESENT);
    if (fail(gpu.commands->Close(), "CommandList::Close")) return false;
    ID3D12CommandList* lists[] = {gpu.commands.Get()};
    gpu.queue->ExecuteCommandLists(1, lists);
    if (!gpu_finish(INFINITE) || !gpu.ready) return false;
    void* bytes = nullptr;
    const D3D12_RANGE all = {0, SIZE_T(GPU_WIDTH) * GPU_HEIGHT * 4};
    if (fail(gpu.readback->Map(0, &all, &bytes), "Map(readback)")) return false;
    std::memcpy(rgba, bytes, all.End);
    const D3D12_RANGE noWrite = {0, 0};
    gpu.readback->Unmap(0, &noWrite);
    return true;
}

}  // extern "C"
