#include "archive.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace an2 {
namespace {
uint32_t little(const uint8_t* src) {
    return src[0] | (uint32_t(src[1]) << 8) | (uint32_t(src[2]) << 16) | (uint32_t(src[3]) << 24);
}

void readBytes(std::ifstream& file, std::span<uint8_t> dst) {
    if (!file.read(reinterpret_cast<char*>(dst.data()), dst.size()))
        throw std::runtime_error("Niepełny odczyt archiwum");
}
}

Archive::Archive(const std::filesystem::path& path) : file_(path, std::ios::binary) {
    if (!file_) throw std::runtime_error("Nie można otworzyć DV2.ca");
    std::array<uint8_t, 64> record;
    readBytes(file_, record);
    const auto start = little(record.data() + 24);
    file_.seekg(0, std::ios::end);
    const std::streamoff length = file_.tellg();
    if (std::memcmp(record.data(), "binary.archive00", 16) != 0 || start < 64 ||
        length < start || (length - start) % 64 || (length - start) / 64 > 100000)
        throw std::runtime_error("Nieprawidłowy katalog DV2.ca");
    file_.seekg(start);
    for (auto pos = std::streamoff(start); pos < length; pos += 64) {
        readBytes(file_, record);
        const auto size = little(record.data() + 20);
        const bool page = std::memcmp(record.data() + 16, "enon", 4) == 0 && size == 256*256*2;
        const bool layout = std::memcmp(record.data() + 16, "enon", 4) == 0 && size == 8+224*21;
        if (!page && !layout) continue;
        const auto offset = little(record.data() + 24);
        if (offset < 64 || offset > start || size < 20 || size > start-offset || size > 16*1024*1024)
            throw std::runtime_error("Nieprawidłowy zakres grafiki");
        const auto end = std::find(record.begin(), record.begin() + 16, 0);
        auto& list = page ? fontPages_ : fontLayouts_;
        list.push_back({std::string(record.begin(), end), offset, size});
    }
}

Image Archive::readFontPage(const std::string& name) {
    for (const auto& entry : fontPages_) {
        // DV2.ca stores only the first 16 bytes of long page names.
        if (entry.name != std::string_view(name).substr(0,16)) continue;
        Image page{256, 256, std::vector<uint16_t>(256*256)};
        file_.seekg(entry.offset);
        readBytes(file_, {reinterpret_cast<uint8_t*>(page.pixels.data()), entry.size});
        return page;
    }
    throw std::runtime_error("Brak strony czcionki w DV2.ca");
}

std::vector<Glyph> Archive::readGlyphs(const std::string& name) {
    for (const auto& entry : fontLayouts_) {
        if (entry.name != std::string_view(name).substr(0,16)) continue;
        std::array<uint8_t, 8+224*21> data;
        file_.seekg(entry.offset);
        readBytes(file_, data);
        if (std::memcmp(data.data(), "FIF", 3) || little(data.data()+3) != 224 || data[7] != 1) return {};
        std::vector<Glyph> glyphs;
        for (size_t i = 8; i < data.size(); i += 21) {
            const auto* p = data.data()+i;
            Glyph g{little(p), little(p+5), little(p+9), little(p+13), little(p+17)};
            if (p[4] || g.code > 255 || g.right > 256 || g.bottom > 256 ||
                g.left > g.right || g.top > g.bottom) return {};
            glyphs.push_back(g);
        }
        return glyphs;
    }
    return {};
}

}
