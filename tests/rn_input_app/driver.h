// RN_TEST_DRIVER for tests/rn_input_test.py: each argument is a key for rn_render; prints its result and a hash of
// the picture after it.
int main(int argc, char **argv) {
  static unsigned char frame[frameBytes];
  char message[1024];
  for (int i = 1; i < argc; i++) {
    int r = rn_render(argv[i], "", frame, message, sizeof message);
    if (r < 0) {
      fprintf(stderr, "%s\n", message);
      return 1;
    }
    unsigned long long h = 1469598103934665603ull;
    for (unsigned j = 0; j < sizeof frame; j++)
      h = (h ^ frame[j]) * 1099511628211ull;
    printf("%s %d %016llx\n", argv[i], r, h);
  }
}
