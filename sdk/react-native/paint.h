#pragma once
#include "assets.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

struct Box {
  int x, y, r, b;
};
static Box intersect(Box a, Box b) {
  return {std::max(a.x, b.x), std::max(a.y, b.y), std::min(a.r, b.r),
          std::min(a.b, b.b)};
}
#ifndef RN_SCALE
#define RN_SCALE 1
#endif
constexpr int scale = RN_SCALE;
static unsigned pixels[HEIGHT * scale][256 * scale];

static bool insideRound(Box box, int radius, int x, int y) {
  if (!radius) return true;
  int dx = std::max(0, radius - 1 - std::min(x - box.x, box.r - 1 - x));
  int dy = std::max(0, radius - 1 - std::min(y - box.y, box.b - 1 - y));
  return dx * dx + dy * dy <= radius * radius;
}

static void rect(Box box, Box clip, int radius, unsigned color) {
  Box a = intersect(box, clip);
  radius = std::clamp(radius, 0,
                      std::max(0, std::min(box.r - box.x, box.b - box.y) / 2));
  for (int y = a.y; y < a.b; y++)
    for (int x = a.x; x < a.r; x++) {
      if (insideRound(box, radius, x, y))
        pixels[y][x] = color;
    }
}

static void blend(unsigned &dst, unsigned color, unsigned alpha) {
  unsigned value = 0;
  for (int shift : {0, 8, 16})
    value |= ((((dst >> shift) & 255) * (255 - alpha) +
               ((color >> shift) & 255) * alpha + 127) / 255) << shift;
  dst = value;
}

struct Font {
  int size = 14, height = 18;
  bool bold = false;
  int glyph(unsigned char ch) const {
    return ((bold ? 19 : 0) + size - 10) * 95 +
           ((ch >= 32 && ch < 127) ? ch : '?') - 32;
  }
  int advance(const std::string &s) const {
    int n = 0;
    for (char ch : s)
      n += widths[glyph(ch)];
    return n;
  }
  int width(const std::string &s) const {
    return (advance(s) + scale - 1) / scale;
  }
  std::vector<std::string> lines(const std::string &s, int limit) const {
    std::vector<std::string> out;
    std::string line;
    int w = 0;
    for (char ch : s) {
      if (ch == '\n') {
        out.push_back(line);
        line.clear();
        w = 0;
        continue;
      }
      int advance = widths[glyph(ch)];
      if (w + advance > limit * scale && !line.empty()) {
        auto space = line.rfind(' ');
        if (space == std::string::npos || ch == ' ') {
          out.push_back(line);
          line.clear();
        } else {
          out.push_back(line.substr(0, space));
          line.erase(0, space + 1);
        }
        w = this->advance(line);
        if (ch == ' ')
          continue;
      }
      line += ch;
      w += advance;
    }
    out.push_back(line);
    return out;
  }
  void draw(int x, int y, const std::string &s, Box clip,
            unsigned color) const {
    for (char ch : s) {
      int g = glyph(ch), w = spans[g], left = x + bearings[g];
      Box a = intersect({left, y, left + w, y + (size + 5) * scale}, clip);
      for (int j = a.y; j < a.b; j++)
        for (int i = a.x; i < a.r; i++) {
          unsigned alpha = glyphs[offsets[g] + (j - y) * w + i - left];
          if (!alpha)
            continue;
          blend(pixels[j][i], color, alpha);
        }
      x += widths[g];
    }
  }
};

// The pictures always hold a 256 x 512 page (512 x 1024 at scale 2); the
// paint buffer is 256 x HEIGHT. With HEIGHT 512 (the default) they match and
// the fixed filters below read the buffer directly. RN_ASPECT builds paint
// 256 x 455 instead, the phone screen's 9:16, and every picture area-filters
// those rows down (or up) to its own height so circles stay round.
constexpr int nativeWidth = 256 * scale, nativeHeight = 512 * scale;
constexpr int paintHeight = HEIGHT * scale;
constexpr bool resampled = paintHeight != nativeHeight;

// Calls f(i, weight) for each source cell i that output cell j of dst covers,
// with src source cells spread over dst output cells. Weights add up to src.
template <class F> static void covers(int src, int dst, int j, F f) {
  int lo = j * src, hi = lo + src;
  for (int i = lo / dst; i * dst < hi; i++) {
    int w = std::min(hi, (i + 1) * dst) - std::max(lo, i * dst);
    if (w > 0)
      f(i, w);
  }
}

// Output pixel (x, y) of a dw x dh picture, area-filtered from the whole
// paint buffer.
static unsigned area(int x, int y, int dw, int dh) {
  unsigned sum[3] = {};
  covers(paintHeight, dh, y, [&](int row, int wy) {
    covers(nativeWidth, dw, x, [&](int col, int wx) {
      unsigned p = pixels[row][col], w = unsigned(wx * wy);
      for (int c = 0; c < 3; c++)
        sum[c] += ((p >> (8 * c)) & 255) * w;
    });
  });
  constexpr unsigned total = unsigned(nativeWidth) * paintHeight;
  unsigned value = 0;
  for (int c = 0; c < 3; c++)
    value |= ((sum[c] + total / 2) / total) << (8 * c);
  return value;
}

static unsigned sample(int x, int y) {
  if constexpr (resampled) return area(x, y, 256, 512);
  if constexpr (scale == 1) return pixels[y][x];
  // Average four samples using separate lanes so channels cannot carry.
  auto a = &pixels[y*2][x*2], b = &pixels[y*2+1][x*2];
  auto avg = [&](unsigned mask) {
    return (((a[0]&mask)+(a[1]&mask)+(b[0]&mask)+(b[1]&mask)+
             (0x020202u & mask)) >> 2) & mask;
  };
  return avg(0xff00ff) | avg(0xff00);
}

// Area filter from 512 x 1024 to 384 x 640. Each output pixel spans
// four thirds of a source column and eight fifths of a source row.
static unsigned sampleHD(int x, int y) {
  if constexpr (resampled) return area(x, y, 384, 640);
  int sx = x * 4 / 3, sy = y * 8 / 5;
  int left = 3 - x % 3, first = 5 - (y * 8) % 5;
  int last = std::max(0, 8 - first - 5);
  auto channel = [&](unsigned mask) {
    auto row = [&](int j) {
      return (pixels[j][sx] & mask) * left + (pixels[j][sx+1] & mask) * (4-left);
    };
    unsigned sum = row(sy)*first + row(sy+1)*(8-first-last);
    if (last) sum += row(sy+2)*last;
    return ((sum + (mask & 0x101010u)) >> 5) & mask;
  };
  return channel(0xff00ff) | channel(0xff00);
}

// Which picture encode() reads: Low averages 2 x 2 samples into 256 wide,
// HD area-filters to 384 x 640, Native copies the paint buffer's own pixels
// (all three resample the paint rows first when resampled is true).
enum Sampling { Low = 0, HD = 1, Native = 2 };

// Opaque BC7 mode 6. Pick the widest channel for endpoints, then project each
// pixel onto the endpoint segment. The first index has only three bits.
// The standalone runtime retains its output buffer between renders. Other
// callers pass no cache and always receive a complete image.
template<int mode = Low>
static int encode(unsigned char *out, int top = 0, unsigned *previous = nullptr,
                  int left = 0, int blocks = 64) {
  constexpr int stride = mode == Native ? nativeWidth : mode == HD ? 384 : 256;
  int changed = 0;
  for (int by = 0; by < blocks; by++)
    for (int bx = 0; bx < blocks; bx++) {
      unsigned blockPixels[16];
      bool dirty = !previous;
      for (int i = 0; i < 16; i++) {
        int x = left + bx*4 + i%4, y = top + by*4 + i/4;
        if constexpr (mode == Native)
          blockPixels[i] = resampled ? area(x, y, nativeWidth, nativeHeight) : pixels[y][x];
        else blockPixels[i] = mode == HD ? sampleHD(x, y) : sample(x, y);
        if (previous) {
          auto &old = previous[y*stride+x];
          dirty |= old != blockPixels[i];
          old = blockPixels[i];
        }
      }
      if (!dirty) continue;
      ++changed;
      int rgb[16][3], lo = 0, hi = 0, range = -1;
      for (int c = 0; c < 3; c++) {
        int a = 0, b = 0;
        for (int i = 0; i < 16; i++) {
          rgb[i][c] =
              (blockPixels[i] >> (16 - 8 * c)) & 255;
          if (rgb[i][c] < rgb[a][c])
            a = i;
          if (rgb[i][c] > rgb[b][c])
            b = i;
        }
        if (rgb[b][c] - rgb[a][c] > range) {
          lo = a;
          hi = b;
          range = rgb[b][c] - rgb[a][c];
        }
      }
      int idx[16], den = 0;
      for (int c = 0; c < 3; c++) {
        int d = rgb[hi][c] - rgb[lo][c];
        den += d * d;
      }
      for (int i = 0; i < 16; i++) {
        int dot = 0;
        for (int c = 0; c < 3; c++)
          dot += (rgb[i][c] - rgb[lo][c]) * (rgb[hi][c] - rgb[lo][c]);
        idx[i] = den ? std::clamp((15 * dot + den / 2) / den, 0, 15) : 0;
      }
      if (idx[0] >= 8) {
        std::swap(lo, hi);
        for (auto &v : idx)
          v = 15 - v;
      }
      uint64_t bits = 64, indices = 1;
      for (int c = 0; c < 3; c++) {
        bits |= uint64_t(rgb[lo][c] >> 1) << (7 + 14 * c);
        bits |= uint64_t(rgb[hi][c] >> 1) << (14 + 14 * c);
      }
      bits |= uint64_t(0x7fff) << 49;
      indices |= uint64_t(idx[0]) << 1;
      for (int i = 1; i < 16; i++)
        indices |= uint64_t(idx[i]) << (4 * i);
      auto block = out + 16 * (blocks == 64 ? tile : tile128)[by * blocks + bx];
      memcpy(block, &bits, 8);
      memcpy(block + 8, &indices, 8);
    }
  return changed;
}

static int encodeHD(unsigned char *out, unsigned *previous) {
  int changed = encode<HD>(out, 0, previous);
  out += 65536;
  for (int y = 0; y < 640; y += 128)
    for (int x = y < 256 ? 256 : 0; x < 384; x += 128) {
      changed += encode<HD>(out, y, previous, x, 32);
      out += 16384;
    }
  return changed;
}

// One square of the paint buffer (512 x 1024 when RN_SCALE is 2) at its own resolution, with no
// averaging (RN_ASPECT: of the buffer resampled to 512 x 1024). x and y are native pixels, size is 128 or 256 and the square must
// lie inside the buffer. out takes size * size bytes in the matching tile
// order (tile128 or tile). previous is null for a complete image, or a
// nativeWidth * nativeHeight cache shared by every square, filled with 0xff bytes at first.
// Returns the number of 4 x 4 blocks written.
static int encodeSquare(unsigned char *out, int x, int y, int size,
                        unsigned *previous = nullptr) {
  if ((size != 128 && size != 256) || x < 0 || y < 0 || x % 4 || y % 4 ||
      x + size > nativeWidth || y + size > nativeHeight)
    return -1;
  return encode<Native>(out, y, previous, x, size / 4);
}

// The whole buffer as squares of 256 (8 of them at 512 x 1024): rows from the
// top, left first, each 65536 bytes, so out takes 524288 bytes at scale 2.
static int encodeNative(unsigned char *out, unsigned *previous = nullptr) {
  int changed = 0;
  for (int y = 0; y < nativeHeight; y += 256)
    for (int x = 0; x < nativeWidth; x += 256) {
      changed += encodeSquare(out, x, y, 256, previous);
      out += 65536;
    }
  return changed;
}
