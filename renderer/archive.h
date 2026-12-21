#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace an2 {
struct Image {
    uint16_t width, height;
    std::vector<uint16_t> pixels;
};

struct Glyph {
    uint32_t code, left, top, right, bottom;
};

class Archive {
public:
    explicit Archive(const std::filesystem::path& path);
    Image readFontPage(const std::string& name);
    std::vector<Glyph> readGlyphs(const std::string& name);

private:
    struct Entry {
        std::string name;
        uint32_t offset, size;
    };
    std::ifstream file_;
    std::vector<Entry> fontPages_;
    std::vector<Entry> fontLayouts_;
};
}
