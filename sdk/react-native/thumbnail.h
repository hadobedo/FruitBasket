#pragma once
#include "paint.h"

// Optional in-memory thumbnails. Keep the full-size decoder out of other apps.
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS 4096
#define STBI_MALLOC(n) ((n) <= 20u * 1024 * 1024 ? malloc(n) : nullptr)
#define STBI_REALLOC(p, n) ((n) <= 20u * 1024 * 1024 ? realloc(p, n) : nullptr)
#define STBI_FREE(p) free(p)
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

struct Thumbnail {
  static constexpr int edge = 224;
  unsigned char rgba[edge * edge * 4];
  int width, height;
  bool load(const std::string &bytes) {
    width = height = 0;
    int w, h, channels;
    const auto *src = reinterpret_cast<const unsigned char *>(bytes.data());
    if (bytes.empty() || bytes.size() > 2 * 1024 * 1024 ||
        !stbi_info_from_memory(src, bytes.size(), &w, &h, &channels) ||
        w <= 0 || h <= 0 || w > 4096 || h > 4096 || w * h > 4 * 1024 * 1024)
      return false;
    auto *data = stbi_load_from_memory(src, bytes.size(), &w, &h, &channels, 4);
    if (!data)
      return false;
    int scale = std::max({edge, w, h});
    width = std::max(1, w * edge / scale);
    height = std::max(1, h * edge / scale);
    for (int y = 0; y < height; y++)
      for (int x = 0; x < width; x++) {
        int u = (2 * x + 1) * w / (2 * width),
            v = (2 * y + 1) * h / (2 * height);
        memcpy(rgba + 4 * (y * width + x), data + 4 * (v * w + u), 4);
      }
    stbi_image_free(data);
    return true;
  }
  void paint(Box box, Box clip, const std::string &mode) const {
    int w = box.r - box.x, h = box.b - box.y;
    if (!width || !height || w <= 0 || h <= 0)
      return;
    double scale = mode == "cover"
                       ? std::max(double(w) / width, double(h) / height)
                       : std::min(double(w) / width, double(h) / height);
    int dw = std::max(1, int(width * scale)),
        dh = std::max(1, int(height * scale));
    if (mode == "stretch") {
      dw = w;
      dh = h;
    }
    clip = intersect(box, clip);
    int x = box.x + (w - dw) / 2, y = box.y + (h - dh) / 2;
    auto area = intersect({x, y, x + dw, y + dh}, clip);
    for (int j = area.y; j < area.b; j++)
      for (int i = area.x; i < area.r; i++) {
        int u = (i - x) * width / dw, v = (j - y) * height / dh;
        const auto *p = rgba + 4 * (v * width + u);
        blend(pixels[j][i], (p[0] << 16) | (p[1] << 8) | p[2], p[3]);
      }
  }
};
static Thumbnail thumbnails[8];
