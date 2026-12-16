// One paint through sdk/react-native/paint.h at the page height it's built with (-DPAGE_HEIGHT=512 default, 455 for
// RN_ASPECT), saved as the live 384 x 640 frame, the owned 512 x 1024 frame and the raw paint buffer.
// Built and run by tests/rn_aspect_test.py. argv[1]: output folder.
#include <cstdio>
#include <string>
constexpr int HEIGHT = PAGE_HEIGHT;
#include "paint.h"

static_assert(RN_SCALE == 2, "assets.h needs --supersample");
static_assert(nativeWidth == 512 && nativeHeight == 1024, "the pictures don't change with the page height");
static_assert(resampled == (HEIGHT != 512));

static void save(const std::string &path, const void *data, size_t n) {
  FILE *f = fopen(path.c_str(), "wb");
  if (!f || fwrite(data, 1, n, f) != n) { perror(path.c_str()); std::exit(1); }
  fclose(f);
}

int main(int argc, char **argv) {
  if (argc != 2) return 2;
  std::string dir = argv[1];
  Box all{0, 0, nativeWidth, paintHeight};
  rect(all, all, 0, 0x10182a);
  // full bleed markers: the first and last page unit rows
  rect({0, 0, nativeWidth, scale}, all, 0, 0xf00000);
  rect({0, paintHeight - scale, nativeWidth, paintHeight}, all, 0, 0xf00000);
  // a 100 unit circle (borderRadius 50) and a line of 28 px text, in page units like tree.h
  int s = scale;
  rect({78 * s, 120 * s, 178 * s, 220 * s}, all, 50 * s, 0xf0c020);
  Font font;
  font.size = 28;
  font.height = 34;
  font.draw(40 * s, 300 * s, "HOHO", all, 0xffffff);
  static unsigned char hd[384 * 640], native[512 * 1024];
  encodeHD(hd, nullptr);
  encodeNative(native);
  save(dir + "/hd.bc7", hd, sizeof hd);
  save(dir + "/native.bc7", native, sizeof native);
  save(dir + "/paint.rgb", pixels, sizeof pixels);
  printf("page 256 x %d, paint %d x %d\n", HEIGHT, nativeWidth, paintHeight);
}
