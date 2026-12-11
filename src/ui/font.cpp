#include "ui/font.h"
#include <algorithm>
#include <cmath>
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
namespace lean {
struct Font::Face {
    stbtt_fontinfo info;
};
static uint32_t next(const std::string &s, size_t &i) {
    unsigned c = (unsigned char)s[i++];
    if (c < 128)
        return c;
    int n = c < 224 ? 1 : c < 240 ? 2 : 3;
    uint32_t cp = c & ((1 << (6 - n)) - 1);
    while (n-- && i < s.size()) {
        unsigned t = (unsigned char)s[i];
        if ((t & 192) != 128)
            return '?';
        cp = (cp << 6) | (t & 63);
        ++i;
    }
    return cp;
}
Font::~Font() {
    for (auto *f : faces)
        delete f;
}
bool Font::add(const void *data) {
    if (!data)
        return false;
    auto *f = new Face{};
    const auto *p = (const unsigned char *)data;
    if (!stbtt_InitFont(&f->info, p, stbtt_GetFontOffsetForIndex(p, 0))) {
        delete f;
        return false;
    }
    faces.push_back(f);
    return true;
}
const Font::Glyph &Font::glyph(uint32_t cp, int px) {
    uint64_t key = (uint64_t(px) << 32) | cp;
    auto it = cache.find(key);
    if (it != cache.end())
        return it->second;
    if (cache.size() > 4096)
        cache.clear();
    Glyph g;
    for (size_t face = 0;;) {
        if (face == faces.size()) {
            if (!fallbackLoader)
                break;
            const void *data = fallbackLoader();
            if (!data)
                break;
            if (!add(data))
                continue;
        }
        auto *f = faces[face++];
        int idx = stbtt_FindGlyphIndex(&f->info, cp);
        if (!idx)
            continue;
        float scale = stbtt_ScaleForMappingEmToPixels(&f->info, px);
        auto *b = stbtt_GetGlyphBitmap(&f->info, scale, scale, idx, &g.w, &g.h, &g.x, &g.y);
        if (b) {
            g.alpha.assign(b, b + g.w * g.h);
            stbtt_FreeBitmap(b, nullptr);
        }
        int adv, lsb;
        stbtt_GetGlyphHMetrics(&f->info, idx, &adv, &lsb);
        g.advance = adv * scale;
        break;
    }
    if (!g.advance)
        g.advance = px / 2.f;
    return cache.emplace(key, std::move(g)).first->second;
}
// Center the actual reference ink rather than assuming a baseline offset.
// A shared baseline for a size keeps labels stable when their text changes.
int Font::baselineAt(int centerY, int px) {
    int top = px, bottom = -px;
    for (auto cp : {uint32_t('A'), uint32_t('g')}) {
        auto &g = glyph(cp, px);
        top = std::min(top, g.y);
        bottom = std::max(bottom, g.y + g.h);
    }
    return centerY - int(std::lround((top + bottom) * .5f));
}
float Font::width(const std::string &s, int px) {
    float w = 0;
    size_t i = 0;
    while (i < s.size())
        w += glyph(next(s, i), px).advance;
    return w;
}
std::vector<std::string> Font::wrap(const std::string &s, int px, int max) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start < s.size()) {
        size_t i = start, end = start, space = std::string::npos;
        float w = 0;
        while (i < s.size()) {
            size_t before = i;
            auto cp = next(s, i);
            if (cp == '\n') {
                end = before;
                break;
            }
            float advance = glyph(cp, px).advance;
            if (w + advance > max && before > start) {
                end = space != std::string::npos ? space : before;
                i = end;
                break;
            }
            w += advance;
            end = i;
            if (cp == ' ')
                space = before;
        }
        out.push_back(s.substr(start, end - start));
        start = end;
        while (start < s.size() && (s[start] == ' ' || s[start] == '\n'))
            ++start;
    }
    return out;
}
std::string Font::fit(const std::string &s, int px, int max) {
    if (width(s, px) <= max)
        return s;
    float w = width("…", px);
    size_t i = 0, last = 0;
    while (i < s.size()) {
        size_t start = i;
        w += glyph(next(s, i), px).advance;
        if (w > max) {
            last = start;
            break;
        }
        last = i;
    }
    return s.substr(0, last) + "…";
}
void Font::draw(Canvas &c, const std::string &s, int x, int baseline, int px, Rgba col) {
    float pen = x;
    size_t i = 0;
    while (i < s.size()) {
        const auto &g = glyph(next(s, i), px);
        int gx = std::lround(pen) + g.x, gy = baseline + g.y;
        for (int y = 0; y < g.h; ++y)
            for (int x = 0; x < g.w; ++x) {
                auto a = g.alpha[y * g.w + x];
                if (a)
                    c.blendPixel(gx + x, gy + y, col, a);
            }
        pen += g.advance;
    }
}
} // namespace lean
