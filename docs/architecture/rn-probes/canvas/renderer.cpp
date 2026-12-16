#include "../trial/engine.h"
#include "wire.h"
#include <cstdio>
#include <cstring>
#include <hermes/hermes.h>
#include <memory>
#include <poll.h>
#include <string>

extern "C" const unsigned char trial_app_hbc[];
extern "C" const unsigned int trial_app_hbc_len;
using namespace facebook;

#include "tree.h"
#ifdef T3_READER
#include "../reader/bridge.h"
#endif

static unsigned char frameBytes[size_t(CHUNK) * PARTS];
static void serve(int fd) {
  auto rt = facebook::hermes::makeHermesRuntime(
      ::hermes::vm::RuntimeConfig::Builder()
          .withGCConfig(::hermes::vm::GCConfig::Builder()
                            .withInitHeapSize(4u << 20)
                            .withMaxHeapSize(64u << 20)
                            .build())
          .withMicrotaskQueue(true)
          .build());
#ifdef T3_READER
  installReader(*rt);
#endif
  rt->evaluateJavaScript(std::make_shared<jsi::StringBuffer>(std::string(
                             (const char *)trial_app_hbc, trial_app_hbc_len)),
                         "canvas.hbc");
  auto frame = rt->global().getPropertyAsFunction(*rt, "frame");
  std::unique_ptr<Node> root;
  int offset = 0;
  unsigned last = 0;
#ifdef T3_READER
  bool follow = false;
  unsigned keyboard = 0;
  uint16_t client = 0;
#endif
  struct pollfd wait = {fd, POLLIN, 0};
  while (poll(&wait, 1, 900000) > 0 && (wait.revents & POLLIN)) {
    sockaddr_in peer{};
    socklen_t size = sizeof peer;
    request req{};
    if (recvfrom(fd, &req, sizeof req, 0, (sockaddr *)&peer, &size) !=
            sizeof req ||
#ifdef T3_READER
        req.action > EDIT_FAILED || (client && client != peer.sin_port))
#else
        req.action > REFRESH)
#endif
      continue;
#ifdef T3_READER
    if (!client && req.action != OPEN)
      continue;
    client = peer.sin_port;
    if (root && int32_t(req.seq - last) < 0)
      continue;
#endif
    if (!root || req.seq != last) {
      bool layout = req.action == OPEN || !root || req.action == LEFT ||
                    req.action == RIGHT;
#ifdef T3_READER
      auto flag = [&](const char *key) {
        return rt->global().getProperty(*rt, key).getBool();
      };
      bool chat = flag("readerScroll");
      bool detail = flag("readerDetail");
      bool earlier = chat && req.action == UP && !offset && flag("readerOlder");
      if (req.action == UP && chat)
        follow = false;
      if (req.action == REFRESH)
        layout = follow && flag("readerLive");
      else
        layout = layout || (!chat && !detail) || earlier || req.action >= DRAFT;
      keyboard = false;
#endif
      if (layout) {
#ifdef T3_READER
        static const char *keys[] = {"open",  "up",     "down",
                                     "left",  "right",  "poll",
                                     "draft", "cancel", "failed"};
        auto key = chat && !follow && req.action == RIGHT ? "latest"
                                                          : keys[req.action];
        // At the top of a transcript, UP still needs to fetch older messages.
        if (!chat && req.scroll == SCROLL_PAGE) {
          if (req.action == UP)
            key = "pageUp";
          if (req.action == DOWN)
            key = "pageDown";
        }
        req.text[sizeof req.text - 1] = 0;
        rt->global().setProperty(*rt, "inputText",
                                 jsi::String::createFromUtf8(
                                     *rt, req.action == DRAFT ? req.text : ""));
#else
        auto key = req.action == LEFT    ? "left"
                   : req.action == RIGHT ? "right"
                                         : "";
#endif
        auto list = frame.call(*rt, jsi::String::createFromAscii(*rt, key))
                        .asObject(*rt)
                        .asArray(*rt);
        root = layoutFrame(*rt, std::move(list));
        offset = 0;
#ifdef T3_READER
        keyboard = rt->global().getProperty(*rt, "nativeKeyboard").getNumber();
        follow = flag("readerLive");
        if (flag("readerScroll"))
          offset = 10000000;
#endif
      }
      if (!layout) {
        int step = 36;
#ifdef T3_READER
        // Leave some overlap between pages so a wrapped line stays readable.
        if (req.scroll == SCROLL_PAGE)
          step *= 9;
        else if (req.scroll == SCROLL_FAST)
          step *= 3;
#endif
        offset += req.action == UP ? -step : req.action == DOWN ? step : 0;
      }
      memset(pixels, 0, sizeof pixels);
      root->paint(0, 0, {0, 0, 256, HEIGHT}, offset);
      encode(frameBytes);
#ifdef T3_READER
      encode(frameBytes + 65536, 256);
#endif
      last = req.seq;
    }
    for (unsigned i = 0; i < PARTS; i++)
      if (req.missing & (1u << i)) {
        part p{req.seq, i, {}};
        memcpy(p.bytes, frameBytes + CHUNK * i, CHUNK);
#ifdef T3_READER
        if (keyboard)
          p.index |= keyboard << 30;
#endif
        sendto(fd, &p, sizeof p, 0, (sockaddr *)&peer, size);
      }
  }
}
int trial_run(char *summary, size_t capacity) {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  auto addr = canvas_address();
  if (fd < 0 || bind(fd, (sockaddr *)&addr, sizeof addr)) {
    if (fd >= 0)
      close(fd);
    snprintf(summary, capacity, "Canvas socket unavailable");
    return TRIAL_E_INTERNAL;
  }
  int result = TRIAL_OK;
  try {
    serve(fd);
    snprintf(summary, capacity, "Canvas finished");
  } catch (const std::exception &e) {
    snprintf(summary, capacity, "Canvas: %s", e.what());
    result = TRIAL_E_JS;
  }
  close(fd);
  return result;
}
