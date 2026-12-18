// A picture's smaller copies (mipmaps), made here rather than by the graphics driver. X-Plane 12 draws with Vulkan and hands plugins
// an OpenGL bridge, where the old automatic switch (GL_GENERATE_MIPMAP) is not to be relied on: a texture whose smaller copies were
// never filled shows whatever was in that memory once it is drawn smaller than it is (the Map zoomed far out showed blue blotches
// like cloud cover across land and sea, 2026-12-17). No OpenGL here: plain RGBA in, RGBA out.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace xpt {

// The next smaller copy of an RGBA picture (w x h): half each way (rounded down, at least 1), each pixel the average of the 2 x 2
// it covers (an odd last row or column is taken twice). Colours weighted by their alpha, so see-through pixels do not darken edges.
inline void halveRgba(const uint8_t* src, int w, int h, std::vector<uint8_t>& out, int& ow, int& oh) {
    ow = w > 1 ? w / 2 : 1;
    oh = h > 1 ? h / 2 : 1;
    out.resize((size_t)ow * oh * 4);
    for (int y = 0; y < oh; ++y) {
        const int y0 = std::min(2 * y, h - 1), y1 = std::min(2 * y + 1, h - 1);
        for (int x = 0; x < ow; ++x) {
            const int x0 = std::min(2 * x, w - 1), x1 = std::min(2 * x + 1, w - 1);
            const uint8_t* p[4] = {src + ((size_t)y0 * w + x0) * 4, src + ((size_t)y0 * w + x1) * 4, src + ((size_t)y1 * w + x0) * 4, src + ((size_t)y1 * w + x1) * 4};
            unsigned a = 0, r = 0, g = 0, b = 0;
            for (const uint8_t* q : p) { a += q[3]; r += q[0] * q[3]; g += q[1] * q[3]; b += q[2] * q[3]; }
            uint8_t* d = &out[((size_t)y * ow + x) * 4];
            if (a) { d[0] = (uint8_t)((r + a / 2) / a); d[1] = (uint8_t)((g + a / 2) / a); d[2] = (uint8_t)((b + a / 2) / a); }
            else { d[0] = d[1] = d[2] = 0; }
            d[3] = (uint8_t)((a + 2) / 4);
        }
    }
}

// Every smaller copy of an RGBA picture, down to 1 x 1, through level(levelNumber, w, h, pixels) (level 0 is the picture itself).
// Returns the last level's number.
template <class Level>
int eachMipLevel(const uint8_t* rgba, int w, int h, Level level) {
    level(0, w, h, rgba);
    std::vector<uint8_t> a, b;
    const uint8_t* cur = rgba;
    int n = 0;
    while (w > 1 || h > 1) {
        int nw = 0, nh = 0;
        halveRgba(cur, w, h, a, nw, nh);
        a.swap(b);
        cur = b.data(); w = nw; h = nh;
        level(++n, w, h, cur);
    }
    return n;
}

} // namespace xpt
