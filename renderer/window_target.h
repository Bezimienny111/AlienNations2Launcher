#pragma once
#include "renderer.h"
#ifndef AN2_VULKAN
#include <dxgi1_2.h>
#endif

namespace an2 {
class WindowTarget {
public:
    explicit WindowTarget(HWND window);
    ~WindowTarget();
    bool exclusive() const;
    bool setExclusive(bool enabled, UINT width = 0, UINT height = 0);
#ifdef AN2_VULKAN
    Device* device() const { return device_.get(); }
    HRESULT present(UINT interval = 1);
    bool refreshMenuBackground();
#else
    Device* device() const { return device_.Get(); }
    HRESULT present(UINT interval = 1) { return chain_->Present(interval, 0); }
#endif
    HWND handle() const { return window_; }
    UINT width() const { return width_; }
    UINT height() const { return height_; }
    // Returns null while the client area is empty or minimized.
    RenderTarget* acquire();

private:
    HWND window_;
#ifdef AN2_VULKAN
    std::unique_ptr<Device> device_;
    Texture target_;
#else
    ComPtr<ID3D11Device> device_;
    ComPtr<IDXGISwapChain1> chain_;
    ComPtr<ID3D11RenderTargetView> target_;
#endif
    UINT width_ = 0, height_ = 0;
};
}
