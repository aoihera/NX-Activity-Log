#include "ui/canvas.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace cmx::ui {

namespace {
int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
} // namespace

Canvas::Canvas(uint8_t *pixels, int strideBytes, int width, int height)
    : pixels_(pixels), stride_(strideBytes), width_(width), height_(height) {
  resetClip();
}

void Canvas::resetClip() {
  clipX0_ = 0;
  clipY0_ = 0;
  clipX1_ = width_;
  clipY1_ = height_;
}

void Canvas::setClip(int x, int y, int w, int h) {
  clipX0_ = clampInt(x, 0, width_);
  clipY0_ = clampInt(y, 0, height_);
  clipX1_ = clampInt(x + w, 0, width_);
  clipY1_ = clampInt(y + h, 0, height_);
}

void Canvas::blendPixel(int x, int y, Rgba color, int coverage) {
  if (x < clipX0_ || y < clipY0_ || x >= clipX1_ || y >= clipY1_)
    return;
  int alpha = (static_cast<int>(color.a) * coverage) / 255;
  if (alpha <= 0)
    return;
  uint8_t *p =
      pixels_ + static_cast<size_t>(y) * stride_ + static_cast<size_t>(x) * 4;
  if (alpha >= 255) {
    p[0] = color.r;
    p[1] = color.g;
    p[2] = color.b;
    p[3] = 255;
    return;
  }
  const int inv = 255 - alpha;
  p[0] = static_cast<uint8_t>((color.r * alpha + p[0] * inv) / 255);
  p[1] = static_cast<uint8_t>((color.g * alpha + p[1] * inv) / 255);
  p[2] = static_cast<uint8_t>((color.b * alpha + p[2] * inv) / 255);
  p[3] = 255;
}

void Canvas::drawMask(int x, int y, int w, int h, const uint8_t *mask,
                      Rgba color) {
  if (!mask || w <= 0 || h <= 0 || color.a == 0)
    return;
  const int x0 = std::max(x, clipX0_), y0 = std::max(y, clipY0_);
  const int x1 = int(std::min<int64_t>(int64_t(x) + w, clipX1_));
  const int y1 = int(std::min<int64_t>(int64_t(y) + h, clipY1_));
  if (x0 >= x1 || y0 >= y1)
    return;
  for (int py = y0; py < y1; ++py) {
    const uint8_t *source = mask + size_t(py - y) * w + (x0 - x);
    uint8_t *dest = pixels_ + size_t(py) * stride_ + size_t(x0) * 4;
    for (int px = x0; px < x1; ++px, ++source, dest += 4) {
      int alpha = color.a == 255 ? *source : (int(color.a) * (*source)) / 255;
      if (!alpha)
        continue;
      if (alpha == 255) {
        dest[0] = color.r;
        dest[1] = color.g;
        dest[2] = color.b;
        dest[3] = 255;
        continue;
      }
      const int inverse = 255 - alpha;
      dest[0] = uint8_t((color.r * alpha + dest[0] * inverse) / 255);
      dest[1] = uint8_t((color.g * alpha + dest[1] * inverse) / 255);
      dest[2] = uint8_t((color.b * alpha + dest[2] * inverse) / 255);
      dest[3] = 255;
    }
  }
}

void Canvas::clear(Rgba color) {
  for (int y = 0; y < height_; ++y) {
    uint8_t *row = pixels_ + static_cast<size_t>(y) * stride_;
    for (int x = 0; x < width_; ++x) {
      row[x * 4 + 0] = color.r;
      row[x * 4 + 1] = color.g;
      row[x * 4 + 2] = color.b;
      row[x * 4 + 3] = 255;
    }
  }
}

void Canvas::fillRect(int x, int y, int w, int h, Rgba color) {
  const int x0 = std::max(x, clipX0_);
  const int y0 = std::max(y, clipY0_);
  const int x1 = std::min(x + w, clipX1_);
  const int y1 = std::min(y + h, clipY1_);
  for (int py = y0; py < y1; ++py) {
    uint8_t *row = pixels_ + static_cast<size_t>(py) * stride_;
    if (color.a >= 255) {
      for (int px = x0; px < x1; ++px) {
        uint8_t *p = row + px * 4;
        p[0] = color.r;
        p[1] = color.g;
        p[2] = color.b;
        p[3] = 255;
      }
    } else {
      for (int px = x0; px < x1; ++px)
        blendPixel(px, py, color, 255);
    }
  }
}

// Coverage of a rounded rectangle at pixel centre (px, py), with 1px
// anti-aliasing.
static int roundRectCoverage(float px, float py, float x0, float y0, float x1,
                             float y1, float r) {
  // The two straight bands are fully covered; only the corners need the
  // distance test.
  if (px >= x0 + r && px <= x1 - r && py >= y0 && py <= y1)
    return 255;
  if (py >= y0 + r && py <= y1 - r && px >= x0 && px <= x1)
    return 255;
  const float cx = std::min(std::max(px, x0 + r), x1 - r);
  const float cy = std::min(std::max(py, y0 + r), y1 - r);
  const float dx = px - cx;
  const float dy = py - cy;
  const float dist = std::sqrt(dx * dx + dy * dy);
  const float coverage = std::min(std::max(r - dist + 0.5f, 0.0f), 1.0f);
  return static_cast<int>(coverage * 255.0f + 0.5f);
}

void Canvas::fillRoundRect(float x, float y, float w, float h, float radius,
                           Rgba color) {
  if (w <= 0 || h <= 0)
    return;
  radius = std::min(radius, std::min(w, h) * 0.5f);
  const int bx0 = std::max(static_cast<int>(std::floor(x)), clipX0_);
  const int by0 = std::max(static_cast<int>(std::floor(y)), clipY0_);
  const int bx1 = std::min(static_cast<int>(std::ceil(x + w)), clipX1_);
  const int by1 = std::min(static_cast<int>(std::ceil(y + h)), clipY1_);
  for (int py = by0; py < by1; ++py) {
    const float cy = py + 0.5f;
    for (int px = bx0; px < bx1; ++px) {
      const float cx = px + 0.5f;
      int coverage = roundRectCoverage(cx, cy, x, y, x + w, y + h, radius);
      if (coverage > 0)
        blendPixel(px, py, color, coverage);
    }
  }
}

void Canvas::strokeRoundRect(float x, float y, float w, float h, float radius,
                             float thickness, Rgba color) {
  if (w <= 0 || h <= 0 || thickness <= 0)
    return;
  // Outer shape minus inner shape: coverage = outer - inner.
  radius = std::min(radius, std::min(w, h) * 0.5f);
  const float ix = x + thickness;
  const float iy = y + thickness;
  const float iw = w - 2 * thickness;
  const float ih = h - 2 * thickness;
  const float ir =
      std::max(0.0f, std::min(radius - thickness, std::min(iw, ih) * 0.5f));
  const int bx0 = std::max(static_cast<int>(std::floor(x)), clipX0_);
  const int by0 = std::max(static_cast<int>(std::floor(y)), clipY0_);
  const int bx1 = std::min(static_cast<int>(std::ceil(x + w)), clipX1_);
  const int by1 = std::min(static_cast<int>(std::ceil(y + h)), clipY1_);
  for (int py = by0; py < by1; ++py) {
    const float cy = py + 0.5f;
    for (int px = bx0; px < bx1; ++px) {
      const float cx = px + 0.5f;
      int outer = roundRectCoverage(cx, cy, x, y, x + w, y + h, radius);
      int inner = (iw > 0 && ih > 0)
                      ? roundRectCoverage(cx, cy, ix, iy, ix + iw, iy + ih, ir)
                      : 0;
      int coverage = outer - inner;
      if (coverage > 0)
        blendPixel(px, py, color, coverage);
    }
  }
}

void Canvas::focusRect(int x, int y, int w, int h, Rgba fill, Rgba border) {
  if (w <= 0 || h <= 0)
    return;
  int r = std::min(5, std::min(w, h) / 2), t = std::min(4, r);
  fillRect(x + r, y, w - 2 * r, h, fill);
  fillRect(x, y + r, r, h - 2 * r, fill);
  fillRect(x + w - r, y + r, r, h - 2 * r, fill);
  fillRect(x + r, y, w - 2 * r, t, border);
  fillRect(x + r, y + h - t, w - 2 * r, t, border);
  fillRect(x, y + r, t, h - 2 * r, border);
  fillRect(x + w - t, y + r, t, h - 2 * r, border);
  for (int cy = 0; cy < 2; ++cy)
    for (int cx = 0; cx < 2; ++cx)
      for (int yy = 0; yy < r; ++yy)
        for (int xx = 0; xx < r; ++xx) {
          int px = x + (cx ? w - r : 0) + xx, py = y + (cy ? h - r : 0) + yy;
          int outer =
              roundRectCoverage(px + .5f, py + .5f, x, y, x + w, y + h, r);
          int inner =
              roundRectCoverage(px + .5f, py + .5f, x + t, y + t, x + w - t,
                                y + h - t, std::max(0, r - t));
          blendPixel(px, py, fill, outer);
          if (outer > inner)
            blendPixel(px, py, border, outer - inner);
        }
}

void Canvas::fillCircle(float cx, float cy, float radius, Rgba color) {
  const int bx0 =
      std::max(static_cast<int>(std::floor(cx - radius - 1)), clipX0_);
  const int by0 =
      std::max(static_cast<int>(std::floor(cy - radius - 1)), clipY0_);
  const int bx1 =
      std::min(static_cast<int>(std::ceil(cx + radius + 1)), clipX1_);
  const int by1 =
      std::min(static_cast<int>(std::ceil(cy + radius + 1)), clipY1_);
  for (int py = by0; py < by1; ++py) {
    for (int px = bx0; px < bx1; ++px) {
      const float dx = px + 0.5f - cx;
      const float dy = py + 0.5f - cy;
      const float coverage = std::min(
          std::max(radius - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.0f), 1.0f);
      if (coverage > 0.0f)
        blendPixel(px, py, color, static_cast<int>(coverage * 255.0f + 0.5f));
    }
  }
}

void Canvas::drawThumbnail(int x, int y, int size, float radius,
                           const uint16_t *rgb565) {
  const int x0 = std::max(x, clipX0_);
  const int y0 = std::max(y, clipY0_);
  const int x1 = std::min(x + size, clipX1_);
  const int y1 = std::min(y + size, clipY1_);
  for (int py = y0; py < y1; ++py) {
    const uint16_t *source = rgb565 + static_cast<ptrdiff_t>(py - y) * size;
    for (int px = x0; px < x1; ++px) {
      const int coverage = roundRectCoverage(
          px + 0.5f, py + 0.5f, static_cast<float>(x), static_cast<float>(y),
          static_cast<float>(x + size), static_cast<float>(y + size), radius);
      if (coverage <= 0)
        continue;
      const uint16_t value = source[px - x];
      const uint32_t r5 = (value >> 11) & 31u;
      const uint32_t g6 = (value >> 5) & 63u;
      const uint32_t b5 = value & 31u;
      const Rgba color = rgba(static_cast<uint8_t>((r5 << 3) | (r5 >> 2)),
                              static_cast<uint8_t>((g6 << 2) | (g6 >> 4)),
                              static_cast<uint8_t>((b5 << 3) | (b5 >> 2)));
      blendPixel(px, py, color, coverage);
    }
  }
}

void Canvas::thickLine(float x0, float y0, float x1, float y1, float thickness,
                       Rgba color) {
  // Stamps discs along the segment; good enough for the small check-mark icons.
  const float dx = x1 - x0;
  const float dy = y1 - y0;
  const float length = std::sqrt(dx * dx + dy * dy);
  const int steps = std::max(1, static_cast<int>(length * 2));
  for (int i = 0; i <= steps; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(steps);
    fillCircle(x0 + dx * t, y0 + dy * t, thickness * 0.5f, color);
  }
}

} // namespace cmx::ui
