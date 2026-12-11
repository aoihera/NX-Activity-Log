#pragma once
#include "ui/canvas.h"
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>
namespace lean {
using cmx::ui::Canvas;
using cmx::ui::Rgba;
class Font {
    struct Face;
    std::vector<Face *> faces;
    struct Glyph {
        int w = 0, h = 0, x = 0, y = 0;
        float advance = 0;
        std::vector<uint8_t> alpha;
    };
    std::map<uint64_t, Glyph> cache;
    const Glyph &glyph(uint32_t cp, int px);
    std::function<const void *()> fallbackLoader;

  public:
    ~Font();
    bool add(const void *data);
    void setFallbackLoader(std::function<const void *()> loader) {
        fallbackLoader = std::move(loader);
    }
    float width(const std::string &s, int px);
    int baselineAt(int centerY, int px);
    std::vector<std::string> wrap(const std::string &s, int px, int max);
    std::string fit(const std::string &s, int px, int max);
    void draw(Canvas &c, const std::string &s, int x, int baseline, int px, Rgba col);
};
} // namespace lean
