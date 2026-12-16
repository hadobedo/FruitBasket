// The key names rn_render() takes (client.c makes them with input.h) and what an app's JS sees of them.
// Plain C, no dependencies: runtime.cpp, adapters and tests include it too.
//
// Always delivered: "open", "up", "down", "left", "right", "draft", "cancel", "failed", "" (a tick), and with
// RN_PAGING "pageUp", "pageDown", "fastUp", "fastDown".
// Opt-in buttons (rn_raw_keys): the app sets `padButtons = true` (a global, like onButton). Without it Cross works as
// Right and the other buttons never reach the app, so apps written before them see no new keys.
// `padCross = true` (and padButtons false) opts in to Cross alone: Cross arrives as "cross", the rest stay away, and
// Right reaches the app as "right" instead of running the selected Pressable (mount.js).
#pragma once
#include <string.h>

static const char *const rn_raw_keys[] = {"cross", "square", "triangle", "l1", "r1", "l2", "r2", "l3", "r3"};
#define RN_RAW_KEYS ((int)(sizeof rn_raw_keys / sizeof *rn_raw_keys))

static inline int rn_key_raw(const char *key) {
    for (int i = 0; i < RN_RAW_KEYS; i++)
        if (!strcmp(key, rn_raw_keys[i])) return 1;
    return 0;
}

#define RN_PAD_ALL 1     // padButtons
#define RN_PAD_CROSS 2   // padCross: Cross alone

// The key the app gets for `key`, NULL for none. raw: 0, RN_PAD_ALL or RN_PAD_CROSS.
static inline const char *rn_app_key(const char *key, int raw) {
    if (raw == RN_PAD_ALL || !rn_key_raw(key)) return key;
    if (strcmp(key, "cross")) return NULL;
    return raw == RN_PAD_CROSS ? key : "right";
}
