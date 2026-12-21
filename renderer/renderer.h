#pragma once

#include <windows.h>
#ifdef AN2_VULKAN
#include <memory>
#else
#include <d3d11.h>
#include <wrl/client.h>
#endif
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace an2 {
#ifdef AN2_VULKAN
inline constexpr char backendName[] = "Vulkan";
struct VulkanDevice;
struct VulkanImage;
using Device = VulkanDevice;
using RenderTarget = VulkanImage;
using Texture = std::shared_ptr<VulkanImage>;
using Scene = Texture;
enum class PixelFormat { RGB565, ARGB4444 };
constexpr auto rgb565 = PixelFormat::RGB565, argb4444 = PixelFormat::ARGB4444;
#else
inline constexpr char backendName[] = "DX11";
using Microsoft::WRL::ComPtr;
using Texture = ComPtr<ID3D11ShaderResourceView>;
using Scene = ComPtr<ID3D11Texture2D>;
using Device = ID3D11Device;
using RenderTarget = ID3D11RenderTargetView;
using PixelFormat = DXGI_FORMAT;
constexpr auto rgb565 = DXGI_FORMAT_B5G6R5_UNORM, argb4444 = DXGI_FORMAT_B4G4R4A4_UNORM;
#endif

struct Vertex {
    float x, y, z, rhw;
    uint32_t argb;
    float u, v;
};
static_assert(sizeof(Vertex) == 28 && offsetof(Vertex, argb) == 16);
using Quad = std::array<Vertex, 4>;
Quad rectangle(float x, float y, float w, float h, uint32_t color = 0xffffffff);

enum class Operation : uint32_t { Diffuse, Texture, Modulate };
struct State {
    Operation color = Operation::Texture;
    Operation alpha = Operation::Texture;
    bool sourceAlpha = true;
    bool inverseSourceAlpha = true;
    bool linear = false;
    bool wrap = false;
    bool operator==(const State&) const = default;
};

struct View {
    UINT width, height;        // logical drawing area
    UINT x, y, pixelsX, pixelsY;
    static View fit(UINT width, UINT height, UINT outputWidth, UINT outputHeight);
    std::optional<POINT> mouse(int clientX, int clientY) const;
};

void check(HRESULT result);
void validatePixels(UINT w, UINT h, UINT pitch, PixelFormat format, std::span<const uint16_t> pixels);
void convertScene565(const BYTE* data, UINT pitch, bool bgra, View view, std::span<uint16_t> pixels);

class Renderer {
public:
    explicit Renderer(Device* device);
    Texture upload(UINT width, UINT height, UINT pitchBytes, PixelFormat format,
                   std::span<const uint16_t> pixels) const;
    void update(const Texture& texture, UINT pitchBytes, std::span<const uint16_t> pixels);
    void begin(RenderTarget* target, View view);
    void clip(UINT x, UINT y, UINT width, UINT height);
    void draw(const Quad& quad, const Texture& texture, State state = {});
    void captureScene(Scene& scene);
    void readScene565(const Scene& scene, View view, std::span<uint16_t> pixels);
    UINT end(); // number of DrawIndexed calls submitted

private:
    void flush();
    void setScissor(RECT rect);
    static constexpr UINT capacity = 1024;
#ifdef AN2_VULKAN
    Device* device_;
    RenderTarget* target_ = nullptr;
    RECT scissor_{};
#else
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11Buffer> vertices_, indices_, constants_;
    ComPtr<ID3D11RasterizerState> raster_;
    std::array<ComPtr<ID3D11SamplerState>, 4> samplers_;
    std::array<ComPtr<ID3D11BlendState>, 4> blends_;
#endif
    std::vector<Quad> pending_;
    Texture texture_;
    State state_;
    View view_{};
    UINT draws_ = 0;
    bool active_ = false;
};
}
