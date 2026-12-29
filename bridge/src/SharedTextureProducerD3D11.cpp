#include "SharedTextureProducerD3D11.h"

#if defined(_WIN32)

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <glad/gl.h>

#include <cstddef>
#include <iterator>
#include <utility>

namespace EngineHostBridge {
namespace {

using Microsoft::WRL::ComPtr;

// WGL_NV_DX_interop2 entry points. The extension ships with NVIDIA drivers;
// they are resolved through wglGetProcAddress at runtime so a machine without
// the extension keeps the PBO path instead of failing to load the DLL.
constexpr GLenum kWglAccessWriteDiscardNv = 0x0002;

using PFNWGLDXOPENDEVICENV = void* (WINAPI*)(void* dxDevice);
using PFNWGLDXCLOSEDEVICENV = BOOL(WINAPI*)(void* hDevice);
using PFNWGLDXREGISTEROBJECTNV = void* (WINAPI*)(void* hDevice, void* dxObject,
                                                 GLuint name, GLenum type,
                                                 GLenum access);
using PFNWGLDXUNREGISTEROBJECTNV = BOOL(WINAPI*)(void* hDevice, void* hObject);
using PFNWGLDXSETRESOURCESHAREHANDLENV = BOOL(WINAPI*)(void* dxObject,
                                                      HANDLE shareHandle);
using PFNWGLDXLOCKOBJECTSNV = BOOL(WINAPI*)(void* hDevice, GLint count,
                                            void* const* hObjects);
using PFNWGLDXUNLOCKOBJECTSNV = BOOL(WINAPI*)(void* hDevice, GLint count,
                                              void* const* hObjects);

struct WglInteropApi {
    PFNWGLDXOPENDEVICENV openDevice = nullptr;
    PFNWGLDXCLOSEDEVICENV closeDevice = nullptr;
    PFNWGLDXREGISTEROBJECTNV registerObject = nullptr;
    PFNWGLDXUNREGISTEROBJECTNV unregisterObject = nullptr;
    PFNWGLDXSETRESOURCESHAREHANDLENV setResourceShareHandle = nullptr;
    PFNWGLDXLOCKOBJECTSNV lockObjects = nullptr;
    PFNWGLDXUNLOCKOBJECTSNV unlockObjects = nullptr;

    bool Complete() const {
        return openDevice && closeDevice && registerObject &&
               unregisterObject && setResourceShareHandle && lockObjects &&
               unlockObjects;
    }
};

template <typename T>
T LoadProc(const char* name) {
    return reinterpret_cast<T>(wglGetProcAddress(name));
}

bool LoadWglInterop(WglInteropApi& api) {
    api.openDevice = LoadProc<PFNWGLDXOPENDEVICENV>("wglDXOpenDeviceNV");
    api.closeDevice = LoadProc<PFNWGLDXCLOSEDEVICENV>("wglDXCloseDeviceNV");
    api.registerObject =
        LoadProc<PFNWGLDXREGISTEROBJECTNV>("wglDXRegisterObjectNV");
    api.unregisterObject =
        LoadProc<PFNWGLDXUNREGISTEROBJECTNV>("wglDXUnregisterObjectNV");
    api.setResourceShareHandle = LoadProc<PFNWGLDXSETRESOURCESHAREHANDLENV>(
        "wglDXSetResourceShareHandleNV");
    api.lockObjects = LoadProc<PFNWGLDXLOCKOBJECTSNV>("wglDXLockObjectsNV");
    api.unlockObjects =
        LoadProc<PFNWGLDXUNLOCKOBJECTSNV>("wglDXUnlockObjectsNV");
    return api.Complete();
}

} // namespace

struct SharedTextureProducerD3D11::Impl {
    WglInteropApi api;
    GladGLContext* gl = nullptr;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<IDXGIKeyedMutex> keyedMutex;
    HANDLE interopDevice = nullptr;
    HANDLE interopObject = nullptr;
    HANDLE sharedHandle = nullptr;
    GLuint glTexture = 0;

    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t generation = 0;
    uint64_t frameId = 0;
    uint32_t status = 1;
};

namespace {

bool CreateDeviceOnAdapter(IDXGIAdapter1* adapter, ComPtr<ID3D11Device>& device,
                           ComPtr<ID3D11DeviceContext>& context) {
    D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
    D3D_DRIVER_TYPE driverType =
        adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;
    HRESULT hr = D3D11CreateDevice(
        adapter, driverType, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
        &device, &obtained, &context);
    return SUCCEEDED(hr) && device && context;
}

bool CreateInteropDevice(SharedTextureProducerD3D11::Impl& impl) {
    ComPtr<IDXGIFactory1> factory;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr) && factory) {
        for (UINT index = 0;; ++index) {
            ComPtr<IDXGIAdapter1> adapter;
            if (FAILED(factory->EnumAdapters1(index, &adapter)) || !adapter)
                break;
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11DeviceContext> context;
            if (!CreateDeviceOnAdapter(adapter.Get(), device, context))
                continue;
            HANDLE interop = impl.api.openDevice(device.Get());
            if (interop) {
                impl.device = std::move(device);
                impl.context = std::move(context);
                impl.interopDevice = interop;
                return true;
            }
        }
    }

    // No enumerated adapter opened: fall back to the default hardware device.
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    if (!CreateDeviceOnAdapter(nullptr, device, context))
        return false;
    HANDLE interop = impl.api.openDevice(device.Get());
    if (!interop)
        return false;
    impl.device = std::move(device);
    impl.context = std::move(context);
    impl.interopDevice = interop;
    return true;
}

bool CreateSharedTexture(SharedTextureProducerD3D11::Impl& impl,
                         uint32_t width, uint32_t height) {
    if (!impl.device || width == 0 || height == 0)
        return false;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;

    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(impl.device->CreateTexture2D(&desc, nullptr, &texture)) ||
        !texture) {
        return false;
    }

    ComPtr<IDXGIKeyedMutex> keyedMutex;
    if (FAILED(texture.As(&keyedMutex)) || !keyedMutex)
        return false;

    ComPtr<IDXGIResource> resource;
    HANDLE sharedHandle = nullptr;
    if (FAILED(texture.As(&resource)) || !resource ||
        FAILED(resource->GetSharedHandle(&sharedHandle)) || !sharedHandle) {
        return false;
    }

    // The producer explicitly shares with a non-GL client (ANGLE), so the
    // extension requires the share handle to be associated before registration.
    if (!impl.api.setResourceShareHandle(texture.Get(), sharedHandle)) {
        return false;
    }

    GLuint glTexture = 0;
    impl.gl->GenTextures(1, &glTexture);
    if (glTexture == 0)
        return false;

    HANDLE interopObject = impl.api.registerObject(
        impl.interopDevice, texture.Get(), glTexture, GL_TEXTURE_2D,
        kWglAccessWriteDiscardNv);
    if (!interopObject) {
        impl.gl->DeleteTextures(1, &glTexture);
        return false;
    }

    impl.texture = std::move(texture);
    impl.keyedMutex = std::move(keyedMutex);
    impl.sharedHandle = sharedHandle;
    impl.glTexture = glTexture;
    impl.interopObject = interopObject;
    impl.width = width;
    impl.height = height;
    impl.frameId = 0;
    impl.status = 0;
    ++impl.generation;
    return true;
}

uint32_t FailureStatus(SharedTextureProducerD3D11::Impl& impl) {
    if (impl.device) {
        const HRESULT removed = impl.device->GetDeviceRemovedReason();
        if (FAILED(removed)) return 2u;
    }
    return 1u;
}

void ReleaseTexture(SharedTextureProducerD3D11::Impl& impl) {
    if (impl.interopObject && impl.interopDevice) {
        impl.api.unregisterObject(impl.interopDevice, impl.interopObject);
    }
    impl.interopObject = nullptr;
    if (impl.glTexture != 0 && impl.gl) {
        impl.gl->DeleteTextures(1, &impl.glTexture);
    }
    impl.glTexture = 0;
    impl.sharedHandle = nullptr;
    impl.keyedMutex.Reset();
    impl.texture.Reset();
}

} // namespace

std::unique_ptr<SharedTextureProducerD3D11> SharedTextureProducerD3D11::Create(
    GladGLContext& gl, uint32_t width, uint32_t height) {
    auto producer = std::unique_ptr<SharedTextureProducerD3D11>(
        new SharedTextureProducerD3D11());
    producer->m_Impl = std::make_unique<Impl>();
    auto& impl = *producer->m_Impl;
    impl.gl = &gl;

    if (!LoadWglInterop(impl.api))
        return producer; // status stays 1: extension unsupported.

    // Publish copies the frame with glCopyImageSubData; without it the
    // producer could create a texture but never fill it, so stay on PBO.
    if (!gl.CopyImageSubData)
        return producer;

    if (!CreateInteropDevice(impl))
        return producer;

    if (!CreateSharedTexture(impl, width, height)) {
        if (impl.interopDevice)
            impl.api.closeDevice(impl.interopDevice);
        impl.interopDevice = nullptr;
        impl.device.Reset();
        impl.context.Reset();
        return producer;
    }
    return producer;
}

SharedTextureProducerD3D11::~SharedTextureProducerD3D11() {
    if (!m_Impl)
        return;
    auto& impl = *m_Impl;
    if (wglGetCurrentContext() != nullptr)
        ReleaseTexture(impl);
    else
        impl.glTexture = 0;
    if (impl.interopDevice && impl.api.closeDevice)
        impl.api.closeDevice(impl.interopDevice);
    impl.interopDevice = nullptr;
    impl.keyedMutex.Reset();
    impl.texture.Reset();
    impl.context.Reset();
    impl.device.Reset();
}

bool SharedTextureProducerD3D11::IsAvailable() const noexcept {
    return m_Impl && m_Impl->status == 0 && m_Impl->interopObject != nullptr;
}

uint32_t SharedTextureProducerD3D11::Status() const noexcept {
    return m_Impl ? m_Impl->status : 1;
}

void SharedTextureProducerD3D11::SimulateDeviceLostForTest() noexcept {
    if (m_Impl && m_Impl->status == 0) m_Impl->status = 2;
}

bool SharedTextureProducerD3D11::Resize(GladGLContext& gl, uint32_t width,
                                        uint32_t height) {
    if (!m_Impl)
        return false;
    auto& impl = *m_Impl;
    impl.gl = &gl;
    if (impl.status != 0 || !impl.interopDevice)
        return false;
    if (width == impl.width && height == impl.height)
        return true;

    ReleaseTexture(impl);
    impl.status = 1;
    if (!CreateSharedTexture(impl, width, height)) {
        impl.status = FailureStatus(impl);
        impl.frameId = 0;
        return false;
    }
    return true;
}

bool SharedTextureProducerD3D11::Publish(GladGLContext& gl,
                                          uint32_t sourceTexture,
                                          uint32_t width, uint32_t height,
                                          uint64_t frameId) {
    if (!IsAvailable() || sourceTexture == 0 || width == 0 || height == 0)
        return false;
    auto& impl = *m_Impl;
    impl.gl = &gl;
    if (width != impl.width || height != impl.height)
        return false;

    // The consumer may still own the previous frame. Probe the keyed mutex
    // non-blockingly instead of stalling the render thread forever when the
    // editor is minimised or the presenter is not consuming frames.
    if (impl.keyedMutex) {
        HRESULT acquire = impl.keyedMutex->AcquireSync(0, 0);
        if (acquire == static_cast<HRESULT>(WAIT_TIMEOUT))
            return false;
        if (FAILED(acquire)) {
            impl.status = FailureStatus(impl);
            return false;
        }
        impl.keyedMutex->ReleaseSync(0);
    }

    if (!impl.api.lockObjects(impl.interopDevice, 1,
                              &impl.interopObject)) {
        impl.status = FailureStatus(impl);
        return false;
    }

    if (gl.CopyImageSubData) {
        gl.CopyImageSubData(sourceTexture, GL_TEXTURE_2D, 0, 0, 0, 0,
                            impl.glTexture, GL_TEXTURE_2D, 0, 0, 0, 0,
                            static_cast<GLsizei>(width),
                            static_cast<GLsizei>(height), 1);
    } else {
        impl.api.unlockObjects(impl.interopDevice, 1, &impl.interopObject);
        impl.status = FailureStatus(impl);
        return false;
    }

    if (!impl.api.unlockObjects(impl.interopDevice, 1,
                                &impl.interopObject)) {
        impl.status = FailureStatus(impl);
        return false;
    }

    // WGL's unlock hands the mutex back at key 0. The managed Avalonia/ANGLE
    // consumer takes the frame with AcquireSync(1) and releases it at key 0,
    // so publish the frame at key 1 here. This also keeps the next producer
    // probe (AcquireSync(0)) honest: it waits until the consumer is done.
    if (impl.keyedMutex) {
        HRESULT handoff = impl.keyedMutex->AcquireSync(0, 0);
        if (FAILED(handoff)) {
            impl.status = FailureStatus(impl);
            return false;
        }
        impl.keyedMutex->ReleaseSync(1);
    }

    impl.frameId = frameId;
    return true;
}

bool SharedTextureProducerD3D11::ConsumeForTest() noexcept {
    if (!IsAvailable() || !m_Impl->keyedMutex)
        return false;
    HRESULT acquire = m_Impl->keyedMutex->AcquireSync(1, 0);
    if (acquire == static_cast<HRESULT>(WAIT_TIMEOUT) || FAILED(acquire))
        return false;
    m_Impl->keyedMutex->ReleaseSync(0);
    return true;
}

uint64_t SharedTextureProducerD3D11::SharedHandle() const noexcept {
    return m_Impl ? reinterpret_cast<uint64_t>(m_Impl->sharedHandle) : 0;
}

uint32_t SharedTextureProducerD3D11::Width() const noexcept {
    return m_Impl ? m_Impl->width : 0;
}

uint32_t SharedTextureProducerD3D11::Height() const noexcept {
    return m_Impl ? m_Impl->height : 0;
}

uint32_t SharedTextureProducerD3D11::Format() const noexcept {
    return 0; // RGBA8
}

uint32_t SharedTextureProducerD3D11::Generation() const noexcept {
    return m_Impl ? m_Impl->generation : 0;
}

uint64_t SharedTextureProducerD3D11::FrameId() const noexcept {
    return m_Impl ? m_Impl->frameId : 0;
}

} // namespace EngineHostBridge

#else // !_WIN32: no D3D11 / WGL interop on this platform; keep the same
      // fail-soft surface so EngineHost compiles and links unchanged.

namespace EngineHostBridge {

struct SharedTextureProducerD3D11::Impl {};

std::unique_ptr<SharedTextureProducerD3D11> SharedTextureProducerD3D11::Create(
    GladGLContext&, uint32_t, uint32_t) {
    return nullptr;
}

SharedTextureProducerD3D11::~SharedTextureProducerD3D11() = default;

bool SharedTextureProducerD3D11::IsAvailable() const noexcept { return false; }
uint32_t SharedTextureProducerD3D11::Status() const noexcept { return 0; }
void SharedTextureProducerD3D11::SimulateDeviceLostForTest() noexcept {}
bool SharedTextureProducerD3D11::Resize(GladGLContext&, uint32_t, uint32_t) {
    return false;
}
bool SharedTextureProducerD3D11::Publish(GladGLContext&, uint32_t, uint32_t,
                                         uint32_t, uint64_t) {
    return false;
}
bool SharedTextureProducerD3D11::ConsumeForTest() noexcept { return false; }
uint64_t SharedTextureProducerD3D11::SharedHandle() const noexcept { return 0; }
uint32_t SharedTextureProducerD3D11::Width() const noexcept { return 0; }
uint32_t SharedTextureProducerD3D11::Height() const noexcept { return 0; }
uint32_t SharedTextureProducerD3D11::Format() const noexcept { return 0; }
uint32_t SharedTextureProducerD3D11::Generation() const noexcept { return 0; }
uint64_t SharedTextureProducerD3D11::FrameId() const noexcept { return 0; }

} // namespace EngineHostBridge

#endif // _WIN32
