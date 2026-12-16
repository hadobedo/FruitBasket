#include <array>
#include <cassert>
constexpr int HEIGHT = 512;
#include "paint.h"

// Decodes one opaque BC7 mode 6 block as encode() writes it.
static void decodeBlock(const unsigned char *block, unsigned *rgb) {
  uint64_t bits, indices;
  memcpy(&bits, block, 8);
  memcpy(&indices, block + 8, 8);
  assert((bits & 127) == 64);
  static const int weights[] = {0,  4,  9,  13, 17, 21, 26, 30,
                                34, 38, 43, 47, 51, 55, 60, 64};
  int e[2][3];
  for (int c = 0; c < 3; c++) {
    e[0][c] = int((bits >> (7 + 14 * c)) & 127) << 1 | int(bits >> 63);
    e[1][c] = int((bits >> (14 + 14 * c)) & 127) << 1 | int(indices & 1);
  }
  for (int i = 0; i < 16; i++) {
    int w = weights[i ? (indices >> (4 * i)) & 15 : (indices >> 1) & 7];
    rgb[i] = 0;
    for (int c = 0; c < 3; c++)
      rgb[i] |= unsigned(((64 - w) * e[0][c] + w * e[1][c] + 32) >> 6)
                << (16 - 8 * c);
  }
}

// Checks a size x size square at (x, y) decodes to the paint buffer exactly.
static void expectSquare(const unsigned char *out, int x, int y, int size) {
  int blocks = size / 4;
  for (int by = 0; by < blocks; by++)
    for (int bx = 0; bx < blocks; bx++) {
      unsigned rgb[16];
      decodeBlock(out + 16 * (blocks == 64 ? tile : tile128)[by * blocks + bx],
                  rgb);
      for (int i = 0; i < 16; i++)
        assert(rgb[i] == pixels[y + by * 4 + i / 4][x + bx * 4 + i % 4]);
    }
}

// Two colours per block that BC7 mode 6 keeps exactly (odd channels), laid
// out per native pixel so any averaging would show up as grey.
static void checkerboard(unsigned a, unsigned b) {
  for (int y = 0; y < nativeHeight; y++)
    for (int x = 0; x < nativeWidth; x++)
      pixels[y][x] = (x ^ y) & 1 ? a : b;
}

static void testNative() {
  static_assert(nativeWidth == 512 && nativeHeight == 1024);
  static unsigned char fresh[524288], cached[524288], squares[524288];
  static unsigned previous[512 * 1024], smallPrevious[512 * 1024];
  checkerboard(0xffffff, 0x010101);
  assert(encodeNative(fresh) == 512 * 1024 / 16);
  for (int k = 0; k < 8; k++)
    expectSquare(fresh + 65536 * k, k % 2 * 256, k / 2 * 256, 256);

  // 128 squares straight from the buffer, matching the 256 squares' pixels.
  for (int y = 0; y < 1024; y += 128)
    for (int x = 0; x < 512; x += 128) {
      unsigned char *out = squares + 16384 * (y / 128 * 4 + x / 128);
      assert(encodeSquare(out, x, y, 128) == 1024);
      expectSquare(out, x, y, 128);
    }

  // Off-grid and out-of-range squares are refused.
  for (auto [x, y, size] : {std::array{2, 0, 128}, {0, 1, 256}, {384, 0, 256},
                           {0, 1024 - 64, 128}, {-4, 0, 128}, {0, 0, 64},
                           {0, 0, 512}})
    assert(encodeSquare(squares, x, y, size) == -1);

  // Dirty checks: a fresh cache writes everything, then nothing.
  memset(previous, 0xff, sizeof previous);
  memset(smallPrevious, 0xff, sizeof smallPrevious);
  auto updateSmall = [&] {
    int changed = 0;
    for (int y = 0; y < 1024; y += 128)
      for (int x = 0; x < 512; x += 128)
        changed += encodeSquare(squares + 16384 * (y / 128 * 4 + x / 128), x,
                                y, 128, smallPrevious);
    return changed;
  };
  assert(encodeNative(cached, previous) == 32768);
  assert(encodeNative(cached, previous) == 0);
  assert(updateSmall() == 32768);
  assert(updateSmall() == 0);

  // One native pixel on each side of every 128 and 256 edge, odd and even
  // coordinates, marks exactly one block in both layouts.
  int n = 0;
  for (int y : {0, 1, 127, 128, 255, 256, 257, 511, 512, 767, 768, 1022, 1023})
    for (int x : {0, 1, 127, 128, 254, 255, 256, 383, 384, 511}) {
      pixels[y][x] = ++n & 1 ? 0x3344ff : 0xff9901;
      assert(encodeNative(cached, previous) == 1);
      assert(encodeSquare(cached + 65536 * (y / 256 * 2 + x / 256), x / 256 * 256,
                          y / 256 * 256, 256, previous) == 0);
      assert(updateSmall() == 1);
    }
  // A 2 x 2 change that keeps the average still counts at native size.
  checkerboard(0xffffff, 0x010101);
  encodeNative(cached, previous);
  updateSmall();
  std::swap(pixels[600][300], pixels[600][301]);
  std::swap(pixels[601][300], pixels[601][301]);
  assert(encodeNative(cached, previous) == 1);
  assert(updateSmall() == 1);

  // Cached output matches a complete encode of the same buffer.
  for (int i = 0; i < 4000; i++)
    pixels[(i * 7919) % 1024][(i * 104729) % 512] = i * 2654435761u & 0xffffff;
  encodeNative(cached, previous);
  updateSmall();
  encodeNative(fresh);
  assert(!memcmp(cached, fresh, sizeof fresh));
  static unsigned char smallFresh[524288];
  for (int y = 0; y < 1024; y += 128)
    for (int x = 0; x < 512; x += 128)
      encodeSquare(smallFresh + 16384 * (y / 128 * 4 + x / 128), x, y, 128);
  assert(!memcmp(squares, smallFresh, sizeof squares));
  assert(encodeNative(cached, previous) == 0 && updateSmall() == 0);

  // The native cache is separate from the 256 x 512 one: legacy output for
  // the same buffer is unchanged by native encoding.
  static unsigned char before[131072], after[131072];
  encode(before);
  encode(before + 65536, 256);
  encodeNative(fresh);
  encode(after);
  encode(after + 65536, 256);
  assert(!memcmp(before, after, sizeof after));
  memset(pixels, 0, sizeof pixels);
}

int main() {
  static_assert(scale == 2 && sizeof pixels == 512 * 1024 * sizeof(unsigned));
  pixels[0][0] = 0xff0000;
  pixels[0][1] = 0x00ff00;
  pixels[1][0] = 0x0000ff;
  pixels[1][1] = 0xffffff;
  assert(sample(0, 0) == 0x808080);
  Font font;
  assert(font.lines("Test Test", font.width("Test")).size() == 2);
  font.draw(0, 0, "jT", {0, 0, 512, 1024}, 0xffffff);

  static unsigned previous[HEIGHT * 256];
  static unsigned char cached[131072], fresh[131072];
  memset(previous, 0xff, sizeof previous);
  auto update = [&]() {
    int count = encode(cached, 0, previous);
    return count + encode(cached + 65536, 256, previous);
  };
  assert(update() == 8192);
  assert(update() == 0);
  for (int y : {255, 256, 384, 511})
    for (int x : {127, 128, 255}) {
      pixels[y * scale][x * scale] = 0xff9900;
      assert(update() == 1);
    }
  encode(fresh);
  encode(fresh + 65536, 256);
  assert(!memcmp(cached, fresh, sizeof fresh));
  assert(update() == 0);

  memset(pixels, 0, sizeof pixels);
  static unsigned hdPrevious[384 * 640];
  static unsigned char hd[384 * 640], reference[384 * 640];
  memset(hdPrevious, 0xff, sizeof hdPrevious);
  assert(encodeHD(hd, hdPrevious) == 384 * 640 / 16);
  assert(encodeHD(hd, hdPrevious) == 0);
  // Every small picture, including both sides of the large picture's edges.
  for (int y : {0, 128, 256, 384, 512})
    for (int x : {0, 128, 256}) {
      int sx = (x * 4 + 2) / 3, sy = (y * 8 + 4) / 5;
      pixels[sy][sx] = 0x3344ff;
      assert(encodeHD(hd, hdPrevious) == 1);
    }
  pixels[1023][511] = 0xffffff;
  assert(sampleHD(383, 639) == 0x787878);
  assert(encodeHD(hd, hdPrevious) == 1);
  encodeHD(reference, nullptr);
  assert(!memcmp(hd, reference, sizeof hd));

  testNative();
}
