#pragma once
#include "renderer.h"

namespace an2 {
class Hud {
public:
    static bool fits(UINT width, UINT height, UINT percent) {
        return percent == 100 || (width * 100 >= 805 * percent && height * 100 >= 600 * percent);
    }

    void begin(UINT width, UINT height, UINT percent);
    bool transform(Quad& quad, RECT& clip, UINT caller, bool gold);
    POINT mouse(POINT position) const;
    bool visible() const { return clock_ || left_ || selection_ || strip_; }

private:
    float width_ = 0, height_ = 0, scale_ = 1;
    bool map_ = false;
    bool clock_ = false, left_ = false, selection_ = false, strip_ = false;
};
}
