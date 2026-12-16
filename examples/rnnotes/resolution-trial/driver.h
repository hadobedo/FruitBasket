// Desktop driver (scratch only): for open/down/right/left, render until idle, then write the 384 x 640 fallback
// frame (build/<key>.bc7) and the eight 256 x 256 owned squares from rn_snapshot_square (build/<key>-owned.bc7,
// 8 x 65536 bytes, rows from the top, left first) -- the same call settle.h makes before owned_link sends them.
int main() {
  static unsigned char frame[frameBytes];
  static unsigned char squares[8 * 65536];
  char message[1024];
  for (auto key : {"open", "down", "right", "left"}) {
    if (rn_render(key, "", frame, message, sizeof message) < 0) { fprintf(stderr, "%s\n", message); return 1; }
    for (int tick = 0; active && tick < 500; tick++) {
      usleep(10000);
      if (rn_render("", "", frame, message, sizeof message) < 0) { fprintf(stderr, "%s\n", message); return 1; }
    }
    if (active) return 3;
    for (int k = 0; k < 8; k++) rn_snapshot_square(squares + k * 65536, k);
    for (int owned = 0; owned < 2; owned++) {
      auto file = fopen((std::string("build/") + key + (owned ? "-owned" : "") + ".bc7").c_str(), "wb");
      if (!file) return 2;
      if (owned) fwrite(squares, 1, sizeof squares, file); else fwrite(frame, 1, sizeof frame, file);
      fclose(file);
    }
  }
}
