#include <cstdio>
#include <hermes/hermes.h>
#include <jsi/jsi.h>
#include <memory>
extern "C" const unsigned char app_hbc[];
extern "C" const unsigned int app_hbc_len;
using namespace facebook;
int main() {
  auto rt = facebook::hermes::makeHermesRuntime(
      ::hermes::vm::RuntimeConfig::Builder().withMicrotaskQueue(true).build());
  auto buf = std::make_shared<jsi::StringBuffer>(
      std::string((const char *)app_hbc, app_hbc_len));
  try {
    jsi::Value v = rt->evaluateJavaScript(buf, "app.hbc");
    rt->drainMicrotasks();
    std::printf("%s answer=%d\n", v.asString(*rt).utf8(*rt).c_str(),
                (int)rt->global().getProperty(*rt, "answer").asNumber());
  } catch (const jsi::JSError &e) {
    std::printf("JSError %s\n", e.what());
    return 1;
  }
  return 0;
}
