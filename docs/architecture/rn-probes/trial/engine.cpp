// Hermes smoke test behind a C API (engine.h). Each trial_run makes its own VM, runs the embedded bytecode of
// ../app.js, checks the result, does one explicit GC and frees the VM before returning. Every C++ exception stays in
// here. Hermes fatal errors (a failed reservation of its heap, say) still abort the process: Hermes has no way to
// report those.
#include "engine.h"

#include <hermes/hermes.h>
#include <jsi/instrumentation.h>
#include <jsi/jsi.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <unordered_map>

extern "C" const unsigned char trial_app_hbc[];
extern "C" const unsigned int trial_app_hbc_len;

using namespace facebook;

namespace {

// what ../app.js returns; its promise sets globalThis.answer = 42 from a microtask
const char kExpected[] = "{\"sum\":499500,\"len\":1000,\"last\":\"row 999\",\"mapLen\":1}";
const int kAnswer = 42;

// bounded VM: the script needs well under 1 MiB; a runaway script hits a JS out-of-memory error instead of growing
constexpr unsigned kInitHeap = 4u << 20;
constexpr unsigned kMaxHeap = 64u << 20;

std::atomic_flag g_busy = ATOMIC_FLAG_INIT;

double now_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

int report(char *out, size_t cap, int code, const char *fmt, ...) {
  size_t n = cap < TRIAL_SUMMARY_MAX + 1 ? cap : TRIAL_SUMMARY_MAX + 1;
  va_list ap;
  va_start(ap, fmt);
  int w = std::vsnprintf(out, n, fmt, ap);
  va_end(ap);
  if (w < 0) out[0] = 0;
  return code;
}

// a JS message squeezed onto one short line for the summary
std::string short_msg(const char *s) {
  std::string m;
  for (; *s && m.size() < 120; s++) m += (*s == '\n' || *s == '\r' || *s == '\t') ? ' ' : *s;
  return m;
}

long kib(const std::unordered_map<std::string, int64_t> &info, const char *key) {
  auto it = info.find(key);
  return it == info.end() ? -1 : (long)(it->second / 1024);
}

long num(const std::unordered_map<std::string, int64_t> &info, const char *key) {
  auto it = info.find(key);
  return it == info.end() ? -1 : (long)it->second;
}

int run(char *out, size_t cap) {
  double t0 = now_ms();
  std::unique_ptr<facebook::hermes::HermesRuntime> rt = facebook::hermes::makeHermesRuntime(
      ::hermes::vm::RuntimeConfig::Builder()
          .withGCConfig(::hermes::vm::GCConfig::Builder()
                            .withInitHeapSize(kInitHeap)
                            .withMaxHeapSize(kMaxHeap)
                            .withName("trial")
                            .build())
          .withMicrotaskQueue(true)
          .build());
  if (!rt) return report(out, cap, TRIAL_E_VM, "hermes: no VM");
  double t1 = now_ms();

  int code = TRIAL_OK;
  double t2 = t1, gc_ms = 0;
  long used = -1, size = -1, left = -1, gcs = -1;
  try {
    // the bytecode lives in the ELF for the whole run: no copy
    class Static final : public jsi::Buffer {
     public:
      size_t size() const override { return trial_app_hbc_len; }
      const uint8_t *data() const override { return trial_app_hbc; }
    };
    auto *root = static_cast<facebook::hermes::IHermesRootAPI *>(
        facebook::hermes::makeHermesRootAPI()->castInterface(facebook::hermes::IHermesRootAPI::uuid));
    std::string why;
    if (!root) {
      code = report(out, cap, TRIAL_E_INTERNAL, "hermes: no root API");
    } else if (!root->hermesBytecodeSanityCheck(trial_app_hbc, trial_app_hbc_len, &why)) {
      // (a hermesc from another Hermes revision lands here: the bytecode version must match the VM)
      code = report(out, cap, TRIAL_E_INTERNAL, "hermes: bad bytecode (VM wants v%u): %s",
                    (unsigned)root->getBytecodeVersion(), short_msg(why.c_str()).c_str());
    } else {
      jsi::Value v = rt->evaluateJavaScript(std::make_shared<Static>(), "app.hbc");
      bool early = !rt->global().getProperty(*rt, "answer").isUndefined();
      rt->drainMicrotasks();
      t2 = now_ms();
      jsi::Value a = rt->global().getProperty(*rt, "answer");
      if (!v.isString()) {
        code = report(out, cap, TRIAL_E_RESULT, "hermes: result is not a string");
      } else if (std::string s = v.getString(*rt).utf8(*rt); s != kExpected) {
        code = report(out, cap, TRIAL_E_RESULT, "hermes: wrong result %.160s", s.c_str());
      } else if (early) {
        code = report(out, cap, TRIAL_E_PROMISE, "hermes: promise callback ran before the microtask drain");
      } else if (!a.isNumber() || a.getNumber() != kAnswer) {
        code = report(out, cap, TRIAL_E_PROMISE, "hermes: promise callback did not set answer=42");
      }
      if (code == TRIAL_OK) {
        auto &ins = rt->instrumentation();
        auto before = ins.getHeapInfo(false);
        double g0 = now_ms();
        ins.collectGarbage("trial");
        gc_ms = now_ms() - g0;
        auto after = ins.getHeapInfo(false);
        used = kib(before, "hermes_allocatedBytes");
        size = kib(before, "hermes_heapSize");
        left = kib(after, "hermes_allocatedBytes");
        gcs = num(after, "hermes_numCollections");
      }
    }
  } catch (const jsi::JSError &e) {
    code = report(out, cap, TRIAL_E_JS, "hermes: JS error %s", short_msg(e.getMessage().c_str()).c_str());
  } catch (const std::exception &e) {
    code = report(out, cap, TRIAL_E_INTERNAL, "hermes: %s", short_msg(e.what()).c_str());
  } catch (...) {
    code = report(out, cap, TRIAL_E_INTERNAL, "hermes: unknown exception");
  }

  double f0 = now_ms();
  rt.reset();   // frees the heap and joins the GC's background thread
  double f1 = now_ms();
  if (code != TRIAL_OK) return code;
  return report(out, cap, TRIAL_OK,
                "hermes ok vm=%.1fms run=%.1fms gc=%.1fms free=%.1fms heap=%ldK/%ldK gc_left=%ldK "
                "gcs=%ld hbc=%uB",
                t1 - t0, t2 - t1, gc_ms, f1 - f0, used, size, left, gcs, trial_app_hbc_len);
}

}  // namespace

extern "C" int trial_run(char *summary, size_t capacity) {
  if (!summary || !capacity) return TRIAL_E_ARGS;
  if (g_busy.test_and_set(std::memory_order_acquire))
    return report(summary, capacity, TRIAL_E_BUSY, "hermes: busy (another trial is running)");
  int code;
  try {
    code = run(summary, capacity);
  } catch (...) {   // e.g. std::bad_alloc while making the VM
    code = report(summary, capacity, TRIAL_E_INTERNAL, "hermes: exception while making or freeing the VM");
  }
  g_busy.clear(std::memory_order_release);
  return code;
}
