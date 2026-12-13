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
// Month and Year share one minimum/auto-scale rule on every activity source
// and screen. Keep the screen argument for existing callers; Day is unchanged.
inline GraphScale activityGraphScale(int period, bool /*details*/,
                                     uint64_t peakSeconds,
                                     int minimumHours = 8) {
  if (period == 0)
    return {60., 6, 14, 0};
  const uint64_t hours = peakSeconds / 3600;
  const int minimum =
      minimumHours == 4 || minimumHours == 12 ? minimumHours : 8;
  // Strictly higher multiple of four at/above the selected minimum, including
  // exact boundaries: a peak of 8h gets a 12h ceiling when the minimum is 8h.
  return {double(hours < uint64_t(minimum) ? minimum : hours + 4 - hours % 4),
          4, period == 1 ? 13 : 16, 1};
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
