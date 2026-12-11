#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
namespace lean {
struct GraphScale {
    double maximum;
    int steps;
    int labelPixels;
    int precision;
};
// Preserve the supplied screen code's boundary behavior, including exact 8/12-hour values.
inline GraphScale activityGraphScale(int period, bool details, uint64_t peakSeconds, int monthMinimum = 8) {
    if (period == 0)
        return {60., 6, 14, 0};
    uint64_t hours = peakSeconds / 3600;
    if (period == 1 || details) {
        int minimum = period == 1 && (monthMinimum == 4 || monthMinimum == 12) ? monthMinimum : 8;
        return {double(hours < uint64_t(minimum) ? minimum : hours + 4 - hours % 4), 4, period == 1 ? 13 : 16,
                1};
    }
    return hours <= 2 ? GraphScale{double(hours + 2 - hours % 2), 2, 16, 1}
                      : GraphScale{double(hours + 5 - hours % 5), 5, 16, 1};
}
inline std::string activityGraphValue(double value, const GraphScale &scale) {
    bool clipped = value > scale.maximum;
    value = std::clamp(value, 0., scale.maximum);
    // The original truncates rather than rounds the final decimal place.
    uint64_t tenths = static_cast<uint64_t>(value * (scale.precision ? 10. : 1.));
    std::string out = std::to_string(scale.precision ? tenths / 10 : tenths);
    if (scale.precision && tenths % 10)
        out += "." + std::to_string(tenths % 10);
    return out + (clipped ? "+" : "");
}
} // namespace lean
