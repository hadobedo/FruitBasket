#include <atomic>
#include <cstdio>
#include <cstring>
#include <hermes/hermes.h>
#include <jsi/instrumentation.h>
#include <memory>
#include <pthread.h>
using namespace facebook;
// The page JS and Yoga lay out: 256 x 512 by default. RN_ASPECT=1 (app.mk)
// builds with RN_HEIGHT 455, the phone screen's 9:16, and paint.h resamples
// it into the same pictures.
#ifdef RN_HEIGHT
constexpr int HEIGHT = RN_HEIGHT;
#else
constexpr int HEIGHT = 512;
#endif
#define RN_THUMBNAILS
#include "app_gen.h"
#ifdef RN_NATIVE
// Desktop preview only: the 512 x 1024 paint buffer as eight 256 x 256 BC7
// squares, rows from the top, left first. No console picture layout uses it.
#ifndef RN_TEST
#error "RN_NATIVE is a desktop test mode"
#endif
constexpr int frameBytes = 512 * 1024;
#elif defined(PIC_HD0)
constexpr int frameBytes = 384 * 640;
#else
constexpr int frameBytes = 256 * 512;
#endif
#include "bytecode.h"
#include "keys.h"
#include "network.h"
#include "tree.h"
// BC7 stores one byte per pixel, so every mode's change cache has one entry
// per output byte.
#ifdef RN_NATIVE
static_assert(scale == 2 && nativeWidth * nativeHeight == frameBytes);
#endif
#ifdef RN_ADAPTER
#include RN_ADAPTER
#endif

// Only the rendering thread touches JSI and image slots. A detached transfer
// holds its own reference until completion, including during app shutdown.
struct Transfer {
  std::string url, method, headers, body;
  rn::Response reply;
  std::atomic<bool> ready{false};
  static void *run(void *arg) {
    std::unique_ptr<std::shared_ptr<Transfer>> owner(
        static_cast<std::shared_ptr<Transfer> *>(arg));
    auto &t = **owner;
    try {
      t.reply = rn::fetch(t.url, t.method, t.headers, t.body);
    } catch (...) {
      t.reply = {};
    }
    t.ready.store(true);
    return nullptr;
  }
  static bool start(std::shared_ptr<Transfer> task) {
    pthread_attr_t attr;
    if (pthread_attr_init(&attr))
      return false;
    pthread_t thread;
    auto owner = new std::shared_ptr<Transfer>(task);
    int failed = pthread_attr_setstacksize(&attr, 1024 * 1024) ||
                 pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) ||
                 pthread_create(&thread, &attr, run, owner);
    pthread_attr_destroy(&attr);
    if (failed)
      delete owner;
    return !failed;
  }
};
static std::shared_ptr<Transfer> active;
// The app's `circleBack` after the last render (circle.h; only layouts with screen(app, circle=True) ask).
static int circleBack;
extern "C" int rn_circle_back(void) { return circleBack; }
// The app's `frameSoon` after the last render: client.c starts the next frame
// on the next tick instead of after its idle wait (a render that ran no JS
// leaves it false).
static int frameSoon;
extern "C" int rn_frame_soon(void) { return frameSoon; }
// Embedded in a C app (client.c RN_EMBED): the state its C side published, set as the global nativeState before each
// frame, and what JS sent back (NativeModules.FruitBasket.send, the global nativeOutbox: one message per line), kept
// for client.c until the next render. Standalone apps never call rn_host_state, so nothing here runs for them.
static std::string hostState, outbox;
static bool hosted;
extern "C" void rn_host_state(const char *json) {
  hosted = true;
  hostState = json ? json : "";
}
extern "C" const char *rn_outbox(void) { return outbox.c_str(); }
static void hostIn(jsi::Runtime &rt) {
  outbox.clear();
  if (hosted)
    rt.global().setProperty(rt, "nativeState", jsi::String::createFromUtf8(rt, hostState));
}
static void hostOut(jsi::Runtime &rt) {
  if (!hosted)
    return;
  auto sent = rt.global().getProperty(rt, "nativeOutbox");
  if (!sent.isString())
    return;
  outbox += sent.asString(rt).utf8(rt);
  rt.global().setProperty(rt, "nativeOutbox", jsi::String::createFromAscii(rt, ""));
}

static void install(jsi::Runtime &rt) {
  auto bind = [&](const char *name, unsigned count, jsi::HostFunctionType fn) {
    rt.global().setProperty(
        rt, name,
        jsi::Function::createFromHostFunction(
            rt, jsi::PropNameID::forAscii(rt, name), count, std::move(fn)));
  };
  bind("nativeHttp", 4,
       [](jsi::Runtime &rt, const jsi::Value &, const jsi::Value *args,
          size_t n) -> jsi::Value {
         if (n != 4 ||
             !std::all_of(args, args + n, [](auto &a) { return a.isString(); }))
           return false;
         auto arg = [&](int i) { return args[i].asString(rt).utf8(rt); };
         if (active)
           return false;
         auto t = std::make_shared<Transfer>();
         t->url = arg(0);
         t->method = arg(1);
         t->headers = arg(2);
         t->body = arg(3);
         if (!Transfer::start(t))
           return false;
         active = t;
         return true;
       });
  bind("pollHttp", 1,
       [](jsi::Runtime &rt, const jsi::Value &, const jsi::Value *args,
          size_t n) -> jsi::Value {
         if (!active || !active->ready.load())
           return jsi::Value::undefined();
         auto reply = std::move(active->reply);
         active.reset();
         if (!reply.status)
           return false;
         if (n && args[0].isNumber()) {
           auto slot = args[0].getNumber();
           if (!(slot >= 0 && slot < std::size(thumbnails)) ||
               reply.status != 200)
             return false;
           auto &thumb = thumbnails[size_t(slot)];
           if (!thumb.load(reply.text))
             return false;
           return double(thumb.width) / thumb.height;
         }
         jsi::Object response(rt);
         response.setProperty(rt, "status", reply.status);
         response.setProperty(rt, "text",
                              jsi::String::createFromUtf8(rt, reply.text));
         return response;
       });
  bind("nativeImage", 2,
       [](jsi::Runtime &rt, const jsi::Value &, const jsi::Value *args,
          size_t n) -> jsi::Value {
         if (n != 2 || !args[0].isString() || !args[1].isNumber())
           return false;
         auto slot = args[1].getNumber();
         if (!(slot >= 0 && slot < std::size(thumbnails)))
           return false;
         auto &thumb = thumbnails[size_t(slot)];
         if (!thumb.load(rn::imageBytes(args[0].asString(rt).utf8(rt))))
           return false;
         return double(thumb.width) / thumb.height;
       });
#ifdef RN_TEST
  rt.global().setProperty(rt, "desktopTest", true);
#endif
}

// Hades (the GC) collects the old generation alongside the app and frees only
// what was garbage when that collection began. With an app that keeps half of
// this heap alive, each frame's promoted garbage can fill the rest before a
// collection ends, and Hades aborts ("Max heap size was exceeded") instead of
// compacting. So before a frame, with no JS running, a heap with less than a
// quarter left gets one full compacting collection (about 10 ms on a desktop
// for 35 MB alive).
constexpr unsigned maxHeap = 64u << 20, heapReserve = maxHeap / 4;
struct App {
  std::unique_ptr<facebook::hermes::HermesRuntime> vm;
  int offset = 0;
  unsigned lastPixels[frameBytes];
  unsigned char *lastOutput = nullptr;
  jsi::Value previous;
#ifdef RN_ADAPTER
  Adapter adapter;
  std::unique_ptr<Node> root;
#endif
  App() {
    vm = facebook::hermes::makeHermesRuntime(
        ::hermes::vm::RuntimeConfig::Builder()
            .withGCConfig(::hermes::vm::GCConfig::Builder()
                              .withInitHeapSize(4u << 20)
                              .withMaxHeapSize(maxHeap)
                              .build())
            .withMicrotaskQueue(true)
            .build());
    install(*vm);
#ifdef RN_ADAPTER
    adapter.install(*vm);
#endif
    hostIn(*vm);   // (the first mount already sees the app's state)
    vm->evaluateJavaScript(std::make_shared<jsi::StringBuffer>(
                               std::string((const char *)app_hbc, app_hbc_len)),
                           "app.hbc");
  }
  int render(const char *key, const char *text, unsigned char *out,
             char *message, int size) {
    auto &rt = *vm;
    auto heap = rt.instrumentation().getHeapInfo(false);
    if (heap["hermes_allocatedBytes"] + heap["hermes_externalBytes"] > maxHeap - heapReserve)
      rt.instrumentation().collectGarbage("frame");
    auto global = rt.global();
    frameSoon = 0;
    // Buttons the app didn't opt in to (keys.h): Cross works as Right (unless padCross), the others change nothing.
    auto opted = [&](const char *name) {
      auto value = global.getProperty(rt, name);
      return value.isBool() && value.getBool();
    };
    int pad = opted("padButtons") ? RN_PAD_ALL
              : opted("padCross") ? RN_PAD_CROSS
                                  : 0;
    key = rn_app_key(key, pad);
    if (!key)
      return 2;
    global.setProperty(rt, "inputText", jsi::String::createFromUtf8(rt, text));
    hostIn(rt);
    auto frame = global.getPropertyAsFunction(rt, "frame");
#ifdef RN_ADAPTER
    auto action = adapter.action(rt, key, offset);
    if (!action)
      return 2;
    if (*action || !root) {
      auto list = frame.call(rt, jsi::String::createFromAscii(rt, action));
      rt.drainMicrotasks();
      root = layoutFrame(rt, list.asObject(rt).asArray(rt));
      offset = adapter.position(rt);
    }
    hostOut(rt);
#else
    auto list = frame.call(rt, jsi::String::createFromAscii(rt, key));
    rt.drainMicrotasks();
    list = frame.call(rt, jsi::String::createFromAscii(rt, ""));
    hostOut(rt);   // (before the unchanged-frame return: a press can send without changing the view)
    if (!*key && jsi::Value::strictEquals(rt, previous, list))
      return 2;
    previous = jsi::Value(rt, list);
    auto root = layoutFrame(rt, list.asObject(rt).asArray(rt));
    if (!strcmp(key, "up"))
      offset -= 36;
    else if (!strcmp(key, "down"))
      offset += 36;
    else if (*key)
      offset = 0;
#endif
    auto back = global.getProperty(rt, "circleBack");
    circleBack = back.isBool() && back.getBool();
    auto soon = global.getProperty(rt, "frameSoon");
    frameSoon = soon.isBool() && soon.getBool();
    memset(pixels, 0, sizeof pixels);
    root->paint(0, 0, {0, 0, 256 * scale, HEIGHT * scale}, offset);
    if (out != lastOutput) {
      memset(lastPixels, 0xff, sizeof lastPixels);
      lastOutput = out;
    }
#if defined(RN_NATIVE)
    int dirty = encodeNative(out, lastPixels);
#elif defined(PIC_HD0)
    int dirty = encodeHD(out, lastPixels);
#else
    int dirty = encode(out, 0, lastPixels);
    dirty += encode(out + 65536, 256, lastPixels);
#endif
    // Reopening must republish the pictures even if the view is unchanged.
    int result = dirty || !strcmp(key, "open") ? 0 : 2;
#ifdef RN_ADAPTER
    // The keyboard opens on the key that runs the selected Pressable (mount.js): Right or Cross, Cross alone with
    // padCross, where Right only moves (say to a tab whose input asks for the keyboard).
    if (strcmp(key, "cross") && (pad == RN_PAD_CROSS || strcmp(key, "right")))
      return result;
#endif
    auto initial = global.getProperty(rt, "nativeInitial");
    if (!initial.isString())
      return result;
    snprintf(message, size, "%s", initial.asString(rt).utf8(rt).c_str());
    return 1;
  }
};
extern "C" int rn_render(const char *key, const char *text, unsigned char *out,
                         char *message, int size) {
  try {
    static App app;
    return app.render(key, text, out, message, size);
  } catch (const std::exception &e) {
    snprintf(message, size, "%s", e.what());
    return -1;
  }
}
#ifdef RN_SETTLE
// settle.h's snapshot (client.c, opt-in): square k (rows from the top, left
// first) of the paint the last render left, at full resolution. Called from a
// job on the one SDK worker, so no render runs at the same time.
#if defined(RN_NATIVE) || !defined(PIC_HD0)
#error "RN_SETTLE needs the 384 x 640 layout and no RN_NATIVE"
#endif
static_assert(scale == 2 && nativeWidth == 512 && nativeHeight == 1024,
              "RN_SETTLE needs assets.py --supersample");
extern "C" void rn_snapshot_square(unsigned char *out, int k) {
  encodeSquare(out, k % 2 * 256, k / 2 * 256, 256);
}
#endif
#ifdef RN_TEST_DRIVER
#include RN_TEST_DRIVER
#elif defined(RN_TEST)
int main() {
  static unsigned char frame[frameBytes];
  char message[1024];
  for (auto key : {"open", "down", "right", "left"}) {
    if (rn_render(key, "", frame, message, sizeof message) < 0) {
      fprintf(stderr, "%s\n", message);
      return 1;
    }
    for (int tick = 0; active && tick < 500; tick++) {
      usleep(10000);
      if (rn_render("", "", frame, message, sizeof message) < 0) {
        fprintf(stderr, "%s\n", message);
        return 1;
      }
    }
    if (active)
      return 3;
    auto file = fopen((std::string("build/") + key + ".bc7").c_str(), "wb");
    if (!file)
      return 2;
    fwrite(frame, 1, sizeof frame, file);
    fclose(file);
  }
}
#endif
