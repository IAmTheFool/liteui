#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

class CanvasContext;
class CanvasTexture;

// A simple RGBA8, straight- (non-premultiplied) alpha bitmap. The app is
// responsible for populating `pixels` (e.g. from a decoded image file or
// generated procedurally, or decoded with liteui_image::decodeFile /
// decodeMemory).
struct CanvasImage {
  int width = 0, height = 0;
  std::vector<uint8_t> pixels; // width*height*4 bytes, row-major, RGBA8

  CanvasImage() = default;
  CanvasImage(int w, int h)
      : width(w), height(h),
        pixels(static_cast<size_t>(std::max(0, w)) * std::max(0, h) * 4, 0) {}
};
