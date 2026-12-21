#include "renderer.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <system_error>

namespace an2 {
namespace {
constexpr char shader[] = R"(
cbuffer Settings : register(b0) {
    float2 logicalSize;
    uint colorOp;
    uint alphaOp;
};
struct Pixel {
    float4 position : SV_Position;
    float4 color : COLOR;
    float2 uv : TEXCOORD;
};
Pixel vertexMain(float4 screen : POSITION, float4 bgra : COLOR, float2 uv : TEXCOORD) {
    Pixel p;
    // D3D7 pixel centers are at integers. D3D11 centers start at (0.5, 0.5).
    float2 ndc = (screen.xy + 0.5) / logicalSize * float2(2, -2) + float2(-1, 1);
    p.position = float4(ndc, screen.z, 1) / screen.w;
    p.color = bgra.bgra;
    p.uv = uv;
    return p;
}
Texture2D image : register(t0);
SamplerState filtering : register(s0);
float4 combine(uint op, float4 diffuse, float4 texel) {
    return op == 0 ? diffuse : (op == 1 ? texel : diffuse * texel);
}
float4 pixelMain(Pixel p) : SV_Target {
    float4 texel = image.Sample(filtering, p.uv);
    float4 result = combine(colorOp, p.color, texel);
    result.a = combine(alphaOp, p.color, texel).a;
    clip(result.a - 16.0 / 255.0);
    return result;
}
)";

ComPtr<ID3DBlob> compile(const char* entry, const char* profile) {
    ComPtr<ID3DBlob> code, errors;
    HRESULT hr = D3DCompile(shader, sizeof(shader) - 1, nullptr, nullptr, nullptr,
                            entry, profile, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (FAILED(hr) && errors)
        throw std::runtime_error(static_cast<const char*>(errors->GetBufferPointer()));
    check(hr);
    return code;
}
}

Renderer::Renderer(ID3D11Device* device) : device_(device) {
    if (!device) throw std::invalid_argument("Missing device");
    device->GetImmediateContext(&context_);
    const auto vs = compile("vertexMain", "vs_4_0");
    const auto ps = compile("pixelMain", "ps_4_0");
    check(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_));
    check(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_));
    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0}
    };
    check(device->CreateInputLayout(elements, 3, vs->GetBufferPointer(), vs->GetBufferSize(), &layout_));

    pending_.reserve(capacity);
    std::array<uint16_t, capacity * 6> order;
    for (UINT i = 0; i < capacity; ++i) {
        constexpr uint16_t fan[] = {0, 1, 2, 0, 2, 3};
        for (UINT j = 0; j < 6; ++j) order[6*i+j] = uint16_t(4*i + fan[j]);
    }
    D3D11_BUFFER_DESC ib{sizeof(order), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER};
    D3D11_SUBRESOURCE_DATA data{order.data()};
    check(device->CreateBuffer(&ib, &data, &indices_));
    D3D11_BUFFER_DESC vb{capacity * sizeof(Quad), D3D11_USAGE_DYNAMIC,
                         D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE};
    check(device->CreateBuffer(&vb, nullptr, &vertices_));
    D3D11_BUFFER_DESC cb{16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER};
    check(device->CreateBuffer(&cb, nullptr, &constants_));

    CD3D11_RASTERIZER_DESC raster(D3D11_DEFAULT);
    raster.CullMode = D3D11_CULL_NONE;
    raster.ScissorEnable = TRUE;
    check(device->CreateRasterizerState(&raster, &raster_));
    for (UINT i = 0; i < samplers_.size(); ++i) {
        CD3D11_SAMPLER_DESC sampler(D3D11_DEFAULT);
        sampler.Filter = (i & 1) ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU = sampler.AddressV = (i & 2) ? D3D11_TEXTURE_ADDRESS_WRAP
                                                     : D3D11_TEXTURE_ADDRESS_CLAMP;
        check(device->CreateSamplerState(&sampler, &samplers_[i]));
    }
    for (UINT i = 0; i < blends_.size(); ++i) {
        CD3D11_BLEND_DESC blend(D3D11_DEFAULT);
        auto& rt = blend.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = (i & 1) ? D3D11_BLEND_SRC_ALPHA : D3D11_BLEND_ONE;
        rt.DestBlend = (i & 2) ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_ZERO;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        check(device->CreateBlendState(&blend, &blends_[i]));
    }
}


Texture Renderer::upload(UINT w, UINT h, UINT pitch, DXGI_FORMAT format,
                         std::span<const uint16_t> pixels) const {
    validatePixels(w, h, pitch, format, pixels);
    CD3D11_TEXTURE2D_DESC desc(format, w, h, 1, 1, D3D11_BIND_SHADER_RESOURCE);
    D3D11_SUBRESOURCE_DATA data{pixels.data(), pitch};
    ComPtr<ID3D11Texture2D> texture;
    check(device_->CreateTexture2D(&desc, &data, &texture));
    Texture view;
    check(device_->CreateShaderResourceView(texture.Get(), nullptr, &view));
    return view;
}

void Renderer::update(const Texture& texture, UINT pitch, std::span<const uint16_t> pixels) {
    if (!texture) throw std::invalid_argument("Missing texture");
    ComPtr<ID3D11Resource> resource;
    texture->GetResource(&resource);
    ComPtr<ID3D11Texture2D> surface;
    check(resource.As(&surface));
    D3D11_TEXTURE2D_DESC desc{};
    surface->GetDesc(&desc);
    validatePixels(desc.Width, desc.Height, pitch, desc.Format, pixels);
    if (desc.Usage != D3D11_USAGE_DEFAULT || desc.SampleDesc.Count != 1)
        throw std::invalid_argument("Texture not updatable");
    // Reusing a cache slot must not change earlier draws still queued on the CPU.
    if (texture_.Get() == texture.Get()) flush();
    context_->UpdateSubresource(surface.Get(), 0, nullptr, pixels.data(), pitch, 0);
}

void Renderer::begin(ID3D11RenderTargetView* target, View view) {
    if (active_) throw std::logic_error("Frame already started");
    if (!target || !view.width || !view.height || !view.pixelsX || !view.pixelsY)
        throw std::invalid_argument("Invalid frame");
    view_ = view;
    draws_ = 0;
    const D3D11_VIEWPORT viewport{float(view.x), float(view.y), float(view.pixelsX),
                                  float(view.pixelsY), 0, 1};
    constexpr float black[] = {0, 0, 0, 1};
    context_->OMSetRenderTargets(1, &target, nullptr);
    context_->ClearRenderTargetView(target, black);
    context_->RSSetViewports(1, &viewport);
    context_->RSSetState(raster_.Get());
    constexpr UINT stride = sizeof(Vertex), offset = 0;
    context_->IASetInputLayout(layout_.Get());
    context_->IASetVertexBuffers(0, 1, vertices_.GetAddressOf(), &stride, &offset);
    context_->IASetIndexBuffer(indices_.Get(), DXGI_FORMAT_R16_UINT, 0);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(vs_.Get(), nullptr, 0);
    context_->PSSetShader(ps_.Get(), nullptr, 0);
    context_->VSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    context_->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    active_ = true;
    clip(0, 0, view.width, view.height);
}

void Renderer::setScissor(RECT rect) {
    context_->RSSetScissorRects(1, &rect);
}

void Renderer::flush() {
    if (pending_.empty()) return;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(context_->Map(vertices_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
    std::memcpy(mapped.pData, pending_.data(), pending_.size() * sizeof(Quad));
    context_->Unmap(vertices_.Get(), 0);
    struct Settings { float width, height; Operation color, alpha; };
    static_assert(sizeof(Settings) == 16);
    const Settings settings{float(view_.width), float(view_.height), state_.color, state_.alpha};
    context_->UpdateSubresource(constants_.Get(), 0, nullptr, &settings, 0, 0);
    const UINT blend = UINT(state_.sourceAlpha) + 2 * UINT(state_.inverseSourceAlpha);
    context_->OMSetBlendState(blends_[blend].Get(), nullptr, ~0u);
    const UINT sampler = UINT(state_.linear) + 2 * UINT(state_.wrap);
    context_->PSSetSamplers(0, 1, samplers_[sampler].GetAddressOf());
    context_->PSSetShaderResources(0, 1, texture_.GetAddressOf());
    context_->DrawIndexed(UINT(pending_.size()) * 6, 0, 0);
    ++draws_;
    pending_.clear();
}

void Renderer::captureScene(ComPtr<ID3D11Texture2D>& scene) {
    flush();
    ComPtr<ID3D11RenderTargetView> target;
    context_->OMGetRenderTargets(1, &target, nullptr);
    ComPtr<ID3D11Resource> source;
    target->GetResource(&source);
    ComPtr<ID3D11Texture2D> texture;
    check(source.As(&texture));
    D3D11_TEXTURE2D_DESC desc{}, previous{};
    texture->GetDesc(&desc);
    if (scene) scene->GetDesc(&previous);
    if (previous.Width != desc.Width || previous.Height != desc.Height || previous.Format != desc.Format) {
        desc.BindFlags = desc.MiscFlags = 0;
        check(device_->CreateTexture2D(&desc, nullptr, scene.ReleaseAndGetAddressOf()));
    }
    // FLIP_DISCARD does not retain the presented scene. Keep one GPU copy before overlays.
    context_->CopyResource(scene.Get(), source.Get());
}

void Renderer::readScene565(const Scene& scene, View view, std::span<uint16_t> pixels) {
    D3D11_TEXTURE2D_DESC desc{};
    scene->GetDesc(&desc);
    const bool bgra = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM;
    if ((!bgra && desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM) ||
        view.x + view.pixelsX > desc.Width || view.y + view.pixelsY > desc.Height ||
        pixels.size() != size_t(view.width)*view.height)
        throw std::invalid_argument("Invalid scene readback");
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(device_->CreateTexture2D(&desc, nullptr, &staging));
    context_->CopyResource(staging.Get(), scene.Get());
    D3D11_MAPPED_SUBRESOURCE data{};
    check(context_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &data));
    convertScene565(static_cast<const BYTE*>(data.pData), data.RowPitch, bgra, view, pixels);
    context_->Unmap(staging.Get(), 0);
}

UINT Renderer::end() {
    if (!active_) throw std::logic_error("Frame not started");
    flush();
    ID3D11ShaderResourceView* empty = nullptr;
    context_->PSSetShaderResources(0, 1, &empty);
    context_->OMSetRenderTargets(0, nullptr, nullptr);
    texture_.Reset();
    active_ = false;
    return draws_;
}
}
