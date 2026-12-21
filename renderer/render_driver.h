#pragma once
#include "renderer.h"

namespace an2 {
// Typed subset of the observed RenderDriver calls. The caller owns the slots.
class RenderDriver {
public:
    explicit RenderDriver(Renderer& renderer) : renderer_(renderer) {}
    static constexpr UINT side = 128;

    struct Slot { Texture texture; };
    void load(Slot& slot, UINT width, UINT height, UINT pitchBytes, std::span<const uint16_t> pixels);
    void drawFan(UINT fvf, std::span<const Vertex> vertices, const Slot& slot);
    void setState(UINT methodOffset, UINT value);

private:
    void uploadTile(Slot& slot, UINT pitch, std::span<const uint16_t> pixels);
    Renderer& renderer_;
    State state_;
};
}
