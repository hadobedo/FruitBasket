#pragma once
#include "bridge.h"
#include "vault.h"

// Browsing history suspends live follow until Right returns to the latest turn.
struct Adapter {
  bool follow = false;
  void install(jsi::Runtime &rt) {
    installReader(rt);
#if defined(RN_TEST) || defined(T3_WORKSPACE)
    rt.global().setProperty(rt, "workspaceAccess", true);
#endif
    rt.global().setProperty(
        rt, "localSession",
        jsi::Function::createFromHostFunction(
            rt, jsi::PropNameID::forAscii(rt, "localSession"), 3,
            [](jsi::Runtime &rt, const jsi::Value &, const jsi::Value *args,
               size_t n) -> jsi::Value {
              auto arg = [&](size_t i) {
                return i < n && args[i].isString()
                           ? args[i].asString(rt).utf8(rt)
                           : std::string();
              };
              return jsi::String::createFromUtf8(
                  rt, vault::session(arg(0), arg(1), arg(2), reader::origin));
            }));
  }
  const char *action(jsi::Runtime &rt, std::string_view key, int &offset) {
    auto flag = [&](const char *name) {
      return rt.global().getProperty(rt, name).getBool();
    };
    bool chat = flag("readerScroll");
    if (key.empty())
      return follow && flag("readerLive") ? "poll" : nullptr;
    bool up = key == "up" || key == "pageUp" || key == "fastUp";
    bool down = key == "down" || key == "pageDown" || key == "fastDown";
    if (up || down) {
      if (chat && up) {
        follow = false;
        if (!offset && flag("readerOlder"))
          return "up";
      }
      if (chat || flag("readerDetail")) {
        int step = key.starts_with("page")   ? 324
                   : key.starts_with("fast") ? 108
                                             : 36;
        offset += up ? -step : step;
        return "";
      }
      if (key.starts_with("fast"))
        return up ? "up" : "down";
    }
    return chat && !follow && key == "right" ? "latest" : key.data();
  }
  int position(jsi::Runtime &rt) {
    follow = rt.global().getProperty(rt, "readerLive").getBool();
    return rt.global().getProperty(rt, "readerScroll").getBool() ? 10000000 : 0;
  }
};
