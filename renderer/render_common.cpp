#include "renderer.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <system_error>

namespace an2 {
void check(HRESULT result) {
    if (FAILED(result)) throw std::system_error(result, std::system_category(), backendName);
}

Quad rectangle(float x, float y, float w, float h, uint32_t color) {
    x -= 0.5f;
    y -= 0.5f;
    return {{{x, y, 0, 1, color, 0, 0}, {x+w, y, 0, 1, color, 1, 0},
             {x+w, y+h, 0, 1, color, 1, 1}, {x, y+h, 0, 1, color, 0, 1}}};
}

View View::fit(UINT w, UINT h, UINT ow, UINT oh) {
    if (!w || !h || !ow || !oh) throw std::invalid_argument("Empty viewport");
    const double scale = std::min(double(ow) / w, double(oh) / h);
    const UINT pw = std::max(1u, UINT(std::round(w * scale)));
    const UINT ph = std::max(1u, UINT(std::round(h * scale)));
    return {w, h, (ow - pw) / 2, (oh - ph) / 2, pw, ph};
}

std::optional<POINT> View::mouse(int cx, int cy) const {
    if (cx < 0 || cy < 0 || UINT(cx) < x || UINT(cy) < y) return {};
    const UINT dx = UINT(cx) - x, dy = UINT(cy) - y;
    if (dx >= pixelsX || dy >= pixelsY) return {};
    // At reduced scale the outermost screen pixels must still reach the map edges.
    auto axis = [](UINT position, UINT physical, UINT logical) {
        if (!position) return 0L;
        if (position == physical - 1) return LONG(logical - 1);
        return LONG((position + 0.5) * logical / physical);
    };
    return POINT{axis(dx, pixelsX, width), axis(dy, pixelsY, height)};
}

void validatePixels(UINT w, UINT h, UINT pitch, PixelFormat format,
                           std::span<const uint16_t> pixels) {
    if ((format != rgb565 && format != argb4444) ||
        !w || !h || pitch < 2ull*w || pitch % 2 ||
        uint64_t(h - 1)*pitch + 2ull*w > pixels.size_bytes())
        throw std::invalid_argument("Invalid 16-bit texture");
}

void Renderer::clip(UINT x, UINT y, UINT width, UINT height) {
    if (!active_) throw std::logic_error("Frame not started");
    if (x > view_.width || y > view_.height || width > view_.width - x || height > view_.height - y)
        throw std::invalid_argument("Clip outside viewport");
    // XYZRHW coordinates already include the viewport origin. Clip without moving them.
    auto edge = [](UINT position, UINT origin, UINT pixels, UINT logical) {
        return LONG(origin + std::ceil(double(position) * pixels / logical - 0.5));
    };
    const RECT rect{
        edge(x, view_.x, view_.pixelsX, view_.width),
        edge(y, view_.y, view_.pixelsY, view_.height),
        edge(x + width, view_.x, view_.pixelsX, view_.width),
        edge(y + height, view_.y, view_.pixelsY, view_.height)
    };
    flush();
    setScissor(rect);
}

void Renderer::draw(const Quad& quad, const Texture& texture, State state) {
    if (!active_) throw std::logic_error("Frame not started");
    if (!texture) throw std::invalid_argument("Missing texture");
    if (pending_.size() == capacity || texture_ != texture || state_ != state) {
        flush();
        texture_ = texture;
        state_ = state;
    }
    pending_.push_back(quad);
}

void convertScene565(const BYTE* data, UINT pitch, bool bgra, View view, std::span<uint16_t> pixels) {
    for (UINT y = 0; y < view.height; ++y) {
        const UINT sy = view.y + (2*y+1)*view.pixelsY/(2*view.height);
        const auto* row = data + sy*pitch;
        for (UINT x = 0; x < view.width; ++x) {
            const UINT sx = view.x + (2*x+1)*view.pixelsX/(2*view.width);
            const auto* p = row + sx*4;
            pixels[y*view.width+x] = uint16_t(((p[bgra ? 2 : 0] >> 3) << 11) |
                                              ((p[1] >> 2) << 5) | (p[bgra ? 0 : 2] >> 3));
        }
    }
}
}
