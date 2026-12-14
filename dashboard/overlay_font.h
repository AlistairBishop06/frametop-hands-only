#pragma once

#include "assets/stb_truetype.h"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <vector>

class OverlayFont {
public:
    bool Load(const std::filesystem::path &path) {
        std::ifstream file(path, std::ios::binary);
        bytes_.assign(std::istreambuf_iterator<char>(file), {});
        return ready_ = !bytes_.empty() && stbtt_InitFont(&font_, bytes_.data(), 0);
    }

    template <typename PaintPixel>
    bool Draw(int x, int y, std::string_view text, int size, PaintPixel paint) const {
        if (!ready_) return false;
        const float scale = stbtt_ScaleForPixelHeight(&font_, float(size));
        int ascent = 0;
        stbtt_GetFontVMetrics(&font_, &ascent, nullptr, nullptr);
        const int baseline = y + int(std::lround(ascent * scale));
        float pen = float(x);
        for (unsigned char ch : text) {
            int w, h, ox, oy;
            auto *bitmap = stbtt_GetCodepointBitmap(&font_, 0, scale, ch, &w, &h, &ox, &oy);
            if (bitmap) {
                for (int row = 0; row < h; ++row)
                    for (int col = 0; col < w; ++col)
                        paint(int(std::lround(pen)) + ox + col, baseline + oy + row, bitmap[row * w + col]);
                stbtt_FreeBitmap(bitmap, nullptr);
            }
            int advance = 0;
            stbtt_GetCodepointHMetrics(&font_, ch, &advance, nullptr);
            pen += advance * scale;
        }
        return true;
    }

private:
    std::vector<uint8_t> bytes_;
    stbtt_fontinfo font_{};
    bool ready_ = false;
};
