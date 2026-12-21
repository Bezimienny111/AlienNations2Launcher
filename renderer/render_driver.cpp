#include "render_driver.h"
#include <algorithm>
#include <stdexcept>

namespace an2 {
void RenderDriver::load(Slot& slot, UINT width, UINT height, UINT pitch, std::span<const uint16_t> pixels) {
    if (!width || width > side || !height || height > side || pitch % 2 || pitch/2 < width ||
        uint64_t(height - 1) * (pitch/2) + width > pixels.size())
        throw std::invalid_argument("Invalid tile source");
    if (width == side && height == side) return uploadTile(slot, pitch, pixels);
    std::array<uint16_t, side * side> page{};
    for (UINT y = 0; y < height; ++y)
        std::copy_n(pixels.data() + y * (pitch/2), width, page.data() + y * side);
    uploadTile(slot, side*2, page);
}

void RenderDriver::uploadTile(Slot& slot, UINT pitch, std::span<const uint16_t> pixels) {
    if (slot.texture) renderer_.update(slot.texture, pitch, pixels);
    else slot.texture = renderer_.upload(side, side, pitch, argb4444, pixels);
}

void RenderDriver::drawFan(UINT fvf, std::span<const Vertex> vertices, const Slot& slot) {
    if (fvf != 0x144 || vertices.size() != 4)
        throw std::invalid_argument("Expected four FVF 0x144 vertices");
    Quad quad;
    std::copy_n(vertices.data(), quad.size(), quad.begin());
    renderer_.draw(quad, slot.texture, state_);
}

void RenderDriver::setState(UINT methodOffset, UINT value) {
    switch (methodOffset) {
    case 0x34: state_.wrap = value != 0; break;
    case 0x38: state_.linear = value != 0; break;
    case 0x4c: state_.sourceAlpha = (value & 0xff) != 0; break;
    case 0x50: state_.inverseSourceAlpha = (value & 0xff) != 0; break;
    case 0x54:
    case 0x58:
        if (value > 2) throw std::invalid_argument("Unsupported texture operation");
        (methodOffset == 0x54 ? state_.color : state_.alpha) = Operation(value);
        break;
    default: throw std::invalid_argument("Unsupported driver state");
    }
}
}
