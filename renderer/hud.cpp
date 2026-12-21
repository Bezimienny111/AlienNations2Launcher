#include "hud.h"
#include <cmath>

namespace an2 {
void Hud::begin(UINT width, UINT height, UINT percent) {
    clock_ = left_ = selection_ = strip_ = false;
    map_ = false;
    width_ = float(width);
    height_ = float(height);
    scale_ = fits(width, height, percent) ? percent / 100.f : 1.f;
}

bool Hud::transform(Quad& quad, RECT& clip, UINT caller, bool gold) {
    // Return RVAs of the map and object painters in the two verified executables.
    if (caller == (gold ? 0x7ec262u : 0x719b62u) || caller == (gold ? 0x2d58bbu : 0x6767d0u)) {
        map_ = true;
        return false;
    }
    if (!map_ || (caller != (gold ? 0x7eb46bu : 0x718d6bu) &&
                  caller != (gold ? 0x7eaf6cu : 0x71886cu))) return false;

    // The painter clips each widget, even when its artwork extends past the panel.
    const bool clock = clip.right <= 216 && clip.bottom <= 76;
    const bool left = clip.right <= 524 && clip.top >= height_ - 195;
    const bool selection = clip.left >= width_ - 281 && clip.top >= height_ - 226;
    const bool strip = clip.left == 523 && clip.top == height_ - 45 && clip.right == width_;
    if (!clock && !left && !selection && !strip) return false;
    clock_ |= clock;
    left_ |= left;
    selection_ |= selection;
    strip_ |= strip;
    if (scale_ == 1) return false;
    // The strip has a 20px cap and repeated 100x46 tiles beneath right-aligned counters.
    const bool counter = strip && quad[0].x + .5f >= width_ - 276 &&
                         std::abs(quad[0].y - quad[2].y) < 46;
    const float dx = (selection || counter) ? width_ * (1 - scale_) : 0;
    const float dy = clock ? 0 : height_ * (1 - scale_);
    const auto edge = [&](LONG pos, float delta) { return LONG(std::ceil(pos*scale_ + delta - .5f)); };
    const RECT screen{0, 0, LONG(width_), LONG(height_)};
    const RECT scissor{edge(clip.left, dx), edge(clip.top, dy),
                       edge(clip.right, dx), edge(clip.bottom, dy)};
    IntersectRect(&clip, &scissor, &screen);
    for (auto& vertex : quad) {
        vertex.x = (vertex.x + .5f)*scale_ + dx - .5f;
        vertex.y = (vertex.y + .5f)*scale_ + dy - .5f;
    }
    return true;
}

POINT Hud::mouse(POINT position) const {
    if (scale_ == 1 || !visible()) return position;
    const LONG x = LONG((position.x + .5f) / scale_);
    const LONG y = LONG((position.y + .5f) / scale_);
    const LONG right = LONG(width_ + (position.x + .5f - width_) / scale_);
    const LONG bottom = LONG(height_ + (position.y + .5f - height_) / scale_);
    if (clock_ && x < 216 && y < 76) return {x, y};
    if (left_ && x < 524 && bottom >= height_ - 195) return {x, bottom};
    if (selection_ && right >= width_ - 281 && bottom >= height_ - 226) return {right, bottom};
    if (strip_ && x >= 523 && bottom >= height_ - 29)
        return {right >= width_ - 276 ? right : position.x, bottom};
    return position;
}
}
