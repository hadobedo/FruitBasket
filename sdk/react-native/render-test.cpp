// Run a synthetic screen in the lean VM. There is no network or app bridge.
#include <cstdio>
#include <hermes/hermes.h>
#include <memory>
using namespace facebook;
constexpr int HEIGHT = 512;
#include "tree.h"

static unsigned char bytes[131072];

static auto runtime(std::string code) {
  auto rt = facebook::hermes::makeHermesRuntime(
      ::hermes::vm::RuntimeConfig::Builder()
          .withGCConfig(::hermes::vm::GCConfig::Builder()
                            .withInitHeapSize(4u << 20)
                            .withMaxHeapSize(64u << 20)
                            .build())
          .withMicrotaskQueue(true)
          .build());
  rt->evaluateJavaScript(std::make_shared<jsi::StringBuffer>(std::move(code)),
                         "screen.hbc");
  return rt;
}

static unsigned render(jsi::Runtime &rt, const char *key) {
  auto frame = rt.global().getPropertyAsFunction(rt, "frame");
  auto view =
      layoutFrame(rt, frame.call(rt, jsi::String::createFromAscii(rt, key))
                          .asObject(rt)
                          .asArray(rt));
  int offset = 0;
  memset(pixels, 0, sizeof pixels);
  view->paint(0, 0, {0, 0, 256, HEIGHT}, offset);
  encode(bytes);
  encode(bytes + 65536, 256);
  unsigned hash = 2166136261u;
  for (auto b : bytes)
    hash = (hash ^ b) * 16777619u;
  return hash;
}

#ifdef SCREEN_SEQUENCE
#include "engine.h"
extern "C" const unsigned char screen_code[];
extern "C" const unsigned int screen_code_len;
int trial_run(char *summary, size_t capacity) {
  try {
    auto rt = runtime(std::string(reinterpret_cast<const char *>(screen_code),
                                  screen_code_len));
    rt->global().setProperty(*rt, "inputText",
                             jsi::String::createFromAscii(*rt, "Local draft"));
    unsigned hashes[4];
    int i = 0;
    for (const char *key : {"open", "right", "draft", "left"}) {
      hashes[i++] = render(*rt, key);
#ifndef __PROSPERO__
      std::string path = std::string("mobile-") + key + ".bc7";
      auto file = fopen(path.c_str(), "wb");
      if (!file)
        throw std::runtime_error("Frame open failed");
      auto count = fwrite(bytes, 1, sizeof bytes, file);
      if (fclose(file) || count != sizeof bytes)
        throw std::runtime_error("Frame write failed");
#endif
    }
    snprintf(summary, capacity, "mobile %08x %08x %08x %08x", hashes[0],
             hashes[1], hashes[2], hashes[3]);
    return hashes[0] != hashes[1] && hashes[1] != hashes[2] &&
                   hashes[0] == hashes[3]
               ? TRIAL_OK
               : TRIAL_E_RESULT;
  } catch (const std::exception &e) {
    snprintf(summary, capacity, "mobile %s", e.what());
    return TRIAL_E_JS;
  }
}
#else
#include <fstream>
int main(int argc, char **argv) {
  if (argc != 3)
    return 2;
  try {
    std::ifstream in(argv[1], std::ios::binary);
    if (!in)
      return 2;
    auto rt = runtime(std::string(std::istreambuf_iterator<char>(in), {}));
    render(*rt, "open");
    std::ofstream out(argv[2], std::ios::binary);
    out.write(reinterpret_cast<const char *>(bytes), sizeof bytes);
    return out ? 0 : 2;
  } catch (const std::exception &e) {
    fprintf(stderr, "%s\n", e.what());
    return 1;
  }
}
#endif
