#include "../trial/engine.h"
#include "link.h"
#include <hermes/hermes.h>
#include <poll.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

extern "C" const unsigned char trial_app_hbc[];
extern "C" const unsigned int trial_app_hbc_len;
using namespace facebook;

// A separate, idle-limited process keeps the VM off the phone's event loop.
static void serve(int fd) {
    auto rt = facebook::hermes::makeHermesRuntime(
        ::hermes::vm::RuntimeConfig::Builder()
            .withGCConfig(::hermes::vm::GCConfig::Builder()
                .withInitHeapSize(4u << 20).withMaxHeapSize(64u << 20).build())
            .withMicrotaskQueue(true).build());
    auto bytes = std::make_shared<jsi::StringBuffer>(
        std::string((const char *)trial_app_hbc, trial_app_hbc_len));
    rt->evaluateJavaScript(bytes, "counter.hbc");
    auto frame = rt->global().getPropertyAsFunction(*rt, "frame");
    unsigned last = 0;
    std::string text;
    struct pollfd wait = {fd, POLLIN, 0};
    while (poll(&wait, 1, 900000) > 0 && (wait.revents & POLLIN)) {
        sockaddr_in peer{};
        socklen_t size = sizeof peer;
        unsigned seq;
        if (recvfrom(fd, &seq, sizeof seq, 0, (sockaddr *)&peer, &size) != sizeof seq) continue;
        if (!seq || seq == last + 1) {
            text = frame.call(*rt, seq != 0).asString(*rt).utf8(*rt);
            last = seq;
        }
        if (seq != last) continue;
        std::string msg((const char *)&seq, sizeof seq);
        msg += text;
        sendto(fd, msg.data(), msg.size(), 0, (sockaddr *)&peer, size);
    }
}

int trial_run(char *summary, size_t capacity) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    auto addr = renderer_address();
    if (fd < 0 || bind(fd, (sockaddr *)&addr, sizeof addr)) {
        if (fd >= 0) close(fd);
        snprintf(summary, capacity, "React renderer socket unavailable");
        return TRIAL_E_INTERNAL;
    }
    int result = TRIAL_OK;
    try {
        serve(fd);
        snprintf(summary, capacity, "React renderer finished");
    } catch (const std::exception &e) {
        snprintf(summary, capacity, "React renderer: %s", e.what());
        result = TRIAL_E_JS;
    }
    close(fd);
    return result;
}
