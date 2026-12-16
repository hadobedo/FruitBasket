// Hello World - the smallest useful phone app (FruitBasket example, see docs/apps.md).
// Shows how long the payload has been running, counts taps on a button and lights up after ten.
// make HYBRID=1 (0.2.0) adds a React Native tab (App.jsx) with the same counter: this file keeps the count, both
// tabs show it and change it, so a tap on one shows on the other.
#include <stdio.h>
#include <string.h>
#include "phone.h"
#include "app_gen.h"      // EV_HELLO_TAP, EV_HELLO_RESET (from the buttons in layout.py)
#ifdef RN_EMBED
#include "embed.h"        // the React Native tab (sdk/react-native/embed.h)
#endif

static int g_taps; static double g_start; static char g_uptime[16] = "0:00";

#ifdef RN_EMBED
// On the React Native page the host can still send the hidden Native page's row events for the same Cross that ran
// the JS's Pressable (before or after its message), and the selector lands on the Native page's Tap me when the JS's
// Native tab switches pages. Those native Tap / Reset events are stale: ignored while the React Native page is up,
// and for a moment after leaving it.
#define RN_STALE_S .3
static int g_page; static double g_quiet_until;
static int rn_active(void) {
    return g_page == PHONE_LIVE_PAGE || phone_live_picture_visible() || phone_now() < g_quiet_until;
}
#else
static int rn_active(void) { return 0; }
#endif

#ifdef RN_EMBED
static void publish(void) {   // what App.jsx sees (NativeModules.FruitBasket.getState())
    char b[96]; snprintf(b, sizeof b, "{\"taps\":%d,\"goal\":10,\"uptime\":\"%s\"}", g_taps, g_uptime);
    rn_embed_state(b);
}
#else
static void publish(void) {}
#endif

static void show_taps(void) {
    char b[64]; snprintf(b, sizeof b, "%d of 10", g_taps);
    phone_text(TXT_TAPS, b);
    phone_int(INT_TAPS, g_taps < 10 ? g_taps : 10); phone_int(INT_TARGET, 10);   // meter: value / maximum
    phone_int(INT_GOAL, g_taps >= 10);                                   // the "Ten taps" line's alpha
    publish();
}

static void tap(void) { g_taps++; }
static void reset(void) { g_taps = 0; }

void app_init(void) {
    show_taps();
#ifdef RN_EMBED
    rn_embed_init();
#endif
}

void app_tick(double now) {
    if (!g_start) g_start = now;
    int s = (int)(now - g_start);
    snprintf(g_uptime, sizeof g_uptime, "%d:%02d", s / 60, s % 60);
    phone_text(TXT_UPTIME, g_uptime);           // sent only when it changes (once a second)
    publish();                                  // (the same: a new frame only when it changes)
#ifdef RN_EMBED
    rn_embed_tick(now);
#endif
}

void app_event(int ev) {
#ifdef RN_EMBED
    if (ev >= PHONE_EV_PAGE(0) && ev < PHONE_EV_PAGE(16)) {
        int page = ev - PHONE_EV_PAGE(0);
        if (g_page == PHONE_LIVE_PAGE && page != PHONE_LIVE_PAGE) g_quiet_until = phone_now() + RN_STALE_S;
        g_page = page;
    }
#endif
    if ((ev == EV_HELLO_TAP || ev == EV_HELLO_RESET) && rn_active()) {
        phone_log("taps: ignored a Native %s while React Native is up", ev == EV_HELLO_TAP ? "Tap" : "Reset");
        ev = -1;   // (still handed on below: the client ignores it)
    }
    if (ev == EV_HELLO_TAP) tap();
    if (ev == EV_HELLO_RESET) reset();
    if (ev == EV_HELLO_TAP || ev == EV_HELLO_RESET) {
        phone_log("taps: %d", g_taps);
        show_taps();
    }
#ifdef RN_EMBED
    rn_embed_event(ev);
#endif
}

#ifdef RN_EMBED
// FruitBasket.send(...) in App.jsx
void rn_embed_message(const char *message) {
    if (!strcmp(message, "tap")) tap();
    else if (!strcmp(message, "reset")) reset();
    else if (!strcmp(message, "native")) { phone_page(0); return; }   // its Native tab
    else { phone_log("unknown message from React Native: %s", message); return; }
    phone_log("taps: %d (React Native)", g_taps);
    show_taps();
}
#endif
