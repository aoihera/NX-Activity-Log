// A software canvas over a linear RGBA8888 buffer (the Switch framebuffer
// layout).
#pragma once

#include <cstdint>

namespace cmx::ui {

struct Rgba {
  uint8_t r, g, b, a;
};

constexpr Rgba rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
  return Rgba{r, g, b, a};
}

class Canvas {
public:
  // stride is in bytes per row.
  Canvas(uint8_t *pixels, int strideBytes, int width, int height);

  int width() const { return width_; }
  int height() const { return height_; }

  void clear(Rgba color);
  // Clipping applies to every primitive below until resetClip().
  void setClip(int x, int y, int w, int h);
  void resetClip();

  void fillRect(int x, int y, int w, int h, Rgba color);
  void fillRoundRect(float x, float y, float w, float h, float radius,
                     Rgba color);
  void strokeRoundRect(float x, float y, float w, float h, float radius,
                       float thickness, Rgba color);
  // A tiny fixed-radius focus shape: straight spans plus at most 100 corner
  // pixels.
  void focusRect(int x, int y, int w, int h, Rgba fill, Rgba border);
  void fillCircle(float cx, float cy, float radius, Rgba color);
  void thickLine(float x0, float y0, float x1, float y1, float thickness,
                 Rgba color);
  // Draws a size x size RGB565 image 1:1 at (x, y), with its corners rounded by
  // `radius`.
  void drawThumbnail(int x, int y, int size, float radius,
                     const uint16_t *rgb565);
  // Source-over blend of one pixel; coverage scales the colour's alpha
  // (0..255).
  void blendPixel(int x, int y, Rgba color, int coverage);
  // Source-over a tightly packed 8-bit glyph mask; same arithmetic as
  // blendPixel.
  void drawMask(int x, int y, int w, int h, const uint8_t *mask, Rgba color);

private:
  uint8_t *pixels_;
  int stride_;
  int width_;
  int height_;
  int clipX0_, clipY0_, clipX1_, clipY1_;
};

} // namespace cmx::ui
