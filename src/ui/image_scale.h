#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
namespace lean {
// Area-weighted reduction; a one-source-pixel footprint gives linear enlargement.
// Filtering is performed before RGB565 quantization. No additional image library.
template <class Sample> std::vector<uint16_t> filterIcon(int width, int height, int target, Sample sample) {
    if (width <= 0 || height <= 0 || target <= 0 || target > 512)
        return {};
    std::vector<uint16_t> out(size_t(target) * target);
    const float sx = float(width) / target, sy = float(height) / target;
    const float fx = std::max(1.f, sx), fy = std::max(1.f, sy);
    for (int y = 0; y < target; ++y) {
        float top = (y + .5f) * sy - fy * .5f, bottom = top + fy;
        for (int x = 0; x < target; ++x) {
            float left = (x + .5f) * sx - fx * .5f, right = left + fx;
            float sum[3] = {}, weight = 0;
            for (int yy = int(std::floor(top)); yy < int(std::ceil(bottom)); ++yy) {
                float wy = std::max(0.f, std::min(bottom, float(yy + 1)) - std::max(top, float(yy)));
                for (int xx = int(std::floor(left)); xx < int(std::ceil(right)); ++xx) {
                    float w = wy * std::max(0.f, std::min(right, float(xx + 1)) - std::max(left, float(xx)));
                    auto rgb = sample(std::clamp(xx, 0, width - 1), std::clamp(yy, 0, height - 1));
                    for (int c = 0; c < 3; ++c)
                        sum[c] += rgb[c] * w;
                    weight += w;
                }
            }
            int r = std::clamp(int(sum[0] / weight + .5f), 0, 255),
                g = std::clamp(int(sum[1] / weight + .5f), 0, 255),
                b = std::clamp(int(sum[2] / weight + .5f), 0, 255);
            out[size_t(y) * target + x] = uint16_t((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        }
    }
    return out;
}
} // namespace lean
