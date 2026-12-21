#pragma once
#include "archive.h"
#include "renderer.h"

namespace an2 {
class HudFonts {
public:
    static constexpr const char* names[] = {"small", "arn_w", "albertus_M_10", "arial7",
                                            "arial8", "arial9", "sanserif7", "system9"};
    void load(Renderer& renderer, Archive& archive, bool gold);
    Texture match(std::span<const uint16_t> pixels) const;
private:
    struct Tile {
        std::vector<uint16_t> source;
        size_t ink;
        Texture replacement;
    };
    std::vector<Tile> tiles_;
};
}
