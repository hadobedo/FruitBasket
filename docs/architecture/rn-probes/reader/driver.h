// Feed the same fixture actions through the standalone app without a UDP
// renderer.
int main() {
  static unsigned char frame[131072];
  char key[16], text[768], message[1024];
  while (fread(key, sizeof key, 1, stdin) &&
         fread(text, sizeof text, 1, stdin)) {
    if (rn_render(key, text, frame, message, sizeof message) < 0) {
      fprintf(stderr, "%s\n", message);
      return 1;
    }
    fwrite(frame, 1, sizeof frame, stdout);
    fflush(stdout);
  }
}
