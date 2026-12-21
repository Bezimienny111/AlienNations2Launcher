#include "hud_fonts.h"
#include <algorithm>
#include <memory>

namespace an2 {
namespace {
// Rasterize at twice the original size. The engine keeps its original advances,
// line wrapping and UVs, including characters split across two texture tiles.
std::vector<uint16_t> rasterize(const std::vector<Glyph>& glyphs, UINT codePage) {
    if (glyphs.empty()) return {};
    const int height = int(glyphs.front().bottom - glyphs.front().top)*2;
    if (height < 16 || height > 36) return {};
    std::unique_ptr<std::remove_pointer_t<HFONT>, decltype(&DeleteObject)> font(
        CreateFontW(height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                    OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Arial"),
        DeleteObject);
    std::unique_ptr<std::remove_pointer_t<HDC>, decltype(&DeleteDC)> dc(CreateCompatibleDC(nullptr), DeleteDC);
    if (!font || !dc || !SelectObject(dc.get(), font.get())) return {};
    TEXTMETRICW metrics{};
    if (!GetTextMetricsW(dc.get(), &metrics)) return {};
    const int baseline = metrics.tmAscent + (height - metrics.tmHeight)/2;
    std::vector<uint16_t> atlas(512*512, 0x0fff);
    std::array<BYTE, 64*64> mask{};
    for (const auto& g : glyphs) {
        if (g.code <= 32 || g.code == 160 || g.left == g.right) continue;
        const char byte = char(g.code);
        wchar_t ch;
        if (!MultiByteToWideChar(codePage, 0, &byte, 1, &ch, 1)) continue;
        SIZE advance{};
        if (!GetTextExtentPoint32W(dc.get(), &ch, 1, &advance) || !advance.cx) continue;
        const int width = int(g.right-g.left)*2;
        const LONG scale = MulDiv(width, 65536, advance.cx);
        MAT2 matrix{};
        matrix.eM11.value = SHORT(scale >> 16);
        matrix.eM11.fract = WORD(scale);
        matrix.eM22.value = 1;
        GLYPHMETRICS m{};
        const DWORD bytes = GetGlyphOutlineW(dc.get(), ch, GGO_GRAY8_BITMAP, &m,
                                              DWORD(mask.size()), mask.data(), &matrix);
        if (bytes == GDI_ERROR || bytes > mask.size()) return {};
        const UINT pitch = (m.gmBlackBoxX+3)&~3u;
        if (uint64_t(pitch)*m.gmBlackBoxY > bytes) return {};
        for (UINT y = 0; y < m.gmBlackBoxY; ++y) {
            const LONG row = baseline - m.gmptGlyphOrigin.y + LONG(y);
            if (row < 0 || row >= LONG(g.bottom-g.top)*2) continue;
            for (UINT x = 0; x < m.gmBlackBoxX; ++x) {
                const LONG col = m.gmptGlyphOrigin.x + LONG(x);
                if (col < 0 || col >= width) continue;
                const UINT alpha = (mask[y*pitch+x]*15+32)/64;
                atlas[(2*g.top+row)*512 + 2*g.left+col] |= uint16_t(alpha << 12);
            }
        }
    }
    return atlas;
}
}

void HudFonts::load(Renderer& renderer, Archive& archive, bool gold) {
    tiles_.clear();
    for (const std::string name : names) {
        const auto atlas = rasterize(archive.readGlyphs(name+".fif"), gold ? 1252 : 1250);
        if (atlas.empty()) continue;
        const auto page = archive.readFontPage(name+"_0.tga.raw");
        for (UINT y : {0u,128u}) for (UINT x : {0u,128u}) {
            std::vector<uint16_t> tile(128*128);
            for (UINT row = 0; row < 128; ++row)
                std::copy_n(page.pixels.data()+(y+row)*256+x, 128, tile.data()+row*128);
            const auto ink = std::find_if(tile.begin(), tile.end(), [](uint16_t color) { return color != 0; });
            if (ink == tile.end()) continue;
            const size_t index = ink - tile.begin();
            auto texture = renderer.upload(256,256,1024,argb4444,
                std::span(atlas).subspan(2*y*512+2*x));
            tiles_.push_back({std::move(tile), index, std::move(texture)});
        }
    }
}

Texture HudFonts::match(std::span<const uint16_t> pixels) const {
    if (pixels.size() != 128*128) return {};
    for (const auto& tile : tiles_)
        if (pixels[tile.ink] == tile.source[tile.ink] && std::equal(pixels.begin(), pixels.end(), tile.source.begin()))
            return tile.replacement;
    return {};
}
}
