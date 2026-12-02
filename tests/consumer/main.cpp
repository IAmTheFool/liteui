// Smoke test for programs that use the installed / vendored liteui library.
#include <liteui/liteui.hpp>

#include <cstdio>
#include <string>
#include <vector>

int main() {
  std::printf("liteui %d.%d\n", LITEUI_VERSION_MAJOR, LITEUI_VERSION_MINOR);

  // Image codec: encode a small buffer to PNG in memory and decode it again.
  auto img = ImageBuffer::create(4, 4, PixelFormat::RGBA8_UNORM);
  if (!img) {
    std::puts("FAIL: ImageBuffer::create");
    return 1;
  }
  for (uint32_t y = 0; y < img->height; ++y)
    for (uint32_t x = 0; x < img->width; ++x) {
      std::byte *p = img->row(y) + x * 4;
      p[0] = std::byte(x * 60);
      p[1] = std::byte(y * 60);
      p[2] = std::byte(128);
      p[3] = std::byte(255);
    }
  std::vector<uint8_t> png;
  std::string err;
  if (!liteui_image::encodePngMemory(png, *img, &err)) {
    std::printf("FAIL: encodePngMemory: %s\n", err.c_str());
    return 1;
  }
  auto back = liteui_image::decodeMemoryBuffer(png.data(), png.size(), &err);
  if (!back || back->width != 4 || back->height != 4) {
    std::printf("FAIL: decodeMemoryBuffer: %s\n", err.c_str());
    return 1;
  }

  // Window class: no window exists, but this links the window backend.
  if (LiteUI::current() != nullptr) {
    std::puts("FAIL: unexpected LiteUI instance");
    return 1;
  }
  std::puts("ok");
  return 0;
}
