#include <fstream>
#include <hermes/hermes.h>
#include <iostream>
using namespace facebook;
int main(int argc, char **argv) {
  if (argc != 2)
    return 2;
  std::ifstream f(argv[1], std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(f)), {});
  if (bytes.empty())
    return 2;
  for (int i = 0; i < 20; i++) {
    auto rt = facebook::hermes::makeHermesRuntime(
        ::hermes::vm::RuntimeConfig::Builder()
            .withMicrotaskQueue(true)
            .build());
    try {
      auto v = rt->evaluateJavaScript(
          std::make_shared<jsi::StringBuffer>(bytes), "render.hbc");
      rt->drainMicrotasks();
      if (!v.isString() || v.asString(*rt).utf8(*rt) != "PASS")
        return 3;
    } catch (const std::exception &e) {
      std::cerr << e.what() << std::endl;
      return 1;
    }
  }
  std::cout << "20 embedded lean VM runs passed\n";
}
