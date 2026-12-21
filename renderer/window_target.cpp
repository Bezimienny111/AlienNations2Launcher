#include "window_target.h"
#include <stdexcept>

namespace an2 {
WindowTarget::WindowTarget(HWND window) : window_(window) {
    if (!IsWindow(window)) throw std::invalid_argument("Invalid window");
    auto create = [&](D3D_DRIVER_TYPE type) {
        return D3D11CreateDevice(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                 device_.ReleaseAndGetAddressOf(), nullptr, nullptr);
    };
    if (FAILED(create(D3D_DRIVER_TYPE_HARDWARE))) check(create(D3D_DRIVER_TYPE_WARP));
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    check(device_.As(&dxgi));
    check(dxgi->GetAdapter(&adapter));
    check(adapter->GetParent(IID_PPV_ARGS(&factory)));
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferCount = 2;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    check(factory->CreateSwapChainForHwnd(device_.Get(), window, &desc, nullptr, nullptr, &chain_));
    check(factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER));
}

WindowTarget::~WindowTarget() {
    if (exclusive()) chain_->SetFullscreenState(FALSE, nullptr);
}

bool WindowTarget::exclusive() const {
    BOOL active = FALSE;
    return SUCCEEDED(chain_->GetFullscreenState(&active, nullptr)) && active;
}

bool WindowTarget::setExclusive(bool enabled, UINT width, UINT height) {
    if (enabled == exclusive()) return true;
    target_.Reset(); // The flip model requires ResizeBuffers before the next Present.
    if (chain_->SetFullscreenState(enabled, nullptr) != S_OK) return false;
    if (!enabled) return true;
    DXGI_MODE_DESC mode{};
    mode.Width = width;
    mode.Height = height;
    mode.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    if (chain_->ResizeTarget(&mode) == S_OK && exclusive()) return true;
    chain_->SetFullscreenState(FALSE, nullptr);
    return false;
}

ID3D11RenderTargetView* WindowTarget::acquire() {
    RECT client{};
    if (!GetClientRect(window_, &client)) throw std::invalid_argument("Invalid window");
    if (!client.right || !client.bottom || IsIconic(window_)) return nullptr;
    const UINT w = client.right, h = client.bottom;
    if (!target_ || width_ != w || height_ != h) {
        target_.Reset();
        check(chain_->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH));
        ComPtr<ID3D11Texture2D> back;
        check(chain_->GetBuffer(0, IID_PPV_ARGS(&back)));
        check(device_->CreateRenderTargetView(back.Get(), nullptr, &target_));
        width_ = w;
        height_ = h;
    }
    return target_.Get();
}
}
