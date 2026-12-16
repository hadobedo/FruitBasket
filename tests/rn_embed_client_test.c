// Driver for tests/rn_embed_test.py: the real sdk/react-native/client.c built with RN_EMBED (React Native on page 1
// of a C app, embed.h) on the desktop SDK, with stand-ins for runtime.cpp's rn_render, rn_host_state and rn_outbox.
// No Hermes: it checks the client's side of the bridge (state in, messages out, renders only on the live page).
#include <stdio.h>
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"
#include "embed.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL line %d: %s: ", __LINE__, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

// ---- runtime.cpp stand-ins (render worker) ----
static char seen_state[RN_EMBED_STATE_MAX], outbox[256], keys[1024];
static const char *send_on;   // the next render for this key sends "tap\nnative" (two messages in one frame), once
static int renders;
void rn_host_state(const char *json) { snprintf(seen_state, sizeof seen_state, "%s", json); }
const char *rn_outbox(void) { return outbox; }
int rn_render(const char *key, const char *text, unsigned char *out, char *msg, int n) {
    (void)text; (void)msg; (void)n;
    renders++;
    *outbox = 0;
    if (*key && strlen(keys) + strlen(key) + 2 < sizeof keys) { strcat(keys, key); strcat(keys, " "); }
    if (send_on && !strcmp(key, send_on)) { strcpy(outbox, "tap\nnative\n"); send_on = NULL; }
    memset(out, renders & 0xff, 64);
    return 0;
}

// ---- the app (app.c) ----
static int taps;
static char messages[256];
static void publish(void) { char b[64]; snprintf(b, sizeof b, "{\"taps\":%d}", taps); rn_embed_state(b); }
void app_init(void) { publish(); rn_embed_init(); }
void app_tick(double now) { rn_embed_tick(now); }
void app_event(int ev) { rn_embed_event(ev); }
void rn_embed_message(const char *m) {
    strcat(messages, m); strcat(messages, ";");
    if (!strcmp(m, "tap")) { taps++; publish(); }
    if (!strcmp(m, "native")) phone_page(0);
}

static const struct desktop_screen *ui;
static void step(int n) { while (n--) { desktop_advance(16); CHECK(desktop_wait_jobs(5000) == 0, "worker idle"); } }

int main(void) {
    ui = desktop_screen();
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE | PH_CAP_LIVE_PAGE | PH_CAP_LIVE_VISIBLE | PH_CAP_PAD);
    desktop_start();
    desktop_phone(1, 1, 1);
    step(20);
    CHECK(!renders, "%d renders on page 0 (the C page)", renders);

    desktop_event(PHONE_EV_PAGE(1));
    step(3);
    CHECK(renders >= 1 && !strcmp(keys, "open "), "keys \"%s\"", keys);
    CHECK(!strcmp(seen_state, "{\"taps\":0}"), "the first render sees the state: %s", seen_state);
    CHECK(ui->pictures[PIC_CANVAS].data != NULL, "the frame is on the phone");

    // a state change from C renders at once (no idle wait), with the new state
    int before = renders;
    taps = 5; publish();
    step(1); step(1);
    CHECK(renders > before && !strcmp(seen_state, "{\"taps\":5}"), "state %s after %d renders", seen_state, renders - before);

    // two messages in one frame: both delivered, in order, on the main loop; "native" goes to page 0
    send_on = "";
    step(12);
    CHECK(!strcmp(messages, "tap;native;"), "messages \"%s\"", messages);
    CHECK(taps == 6, "taps %d", taps);
    step(2);
    CHECK(ui->page == 0 && !ui->pictures[PIC_CANVAS].data, "page %d, live slot cleared", ui->page);

    // off the page: no renders; back on it: "open" with the state as it is now
    taps = 9; publish();
    before = renders;
    step(20);
    CHECK(renders == before, "%d renders off the page", renders - before);
    *keys = 0;
    desktop_event(PHONE_EV_PAGE(1));
    step(3);
    CHECK(!strcmp(keys, "open ") && !strcmp(seen_state, "{\"taps\":9}"), "keys \"%s\", state %s", keys, seen_state);

    // a state too long for the buffer is ignored (the last one stays)
    static char big[RN_EMBED_STATE_MAX + 8];
    memset(big, 'x', sizeof big - 1);
    rn_embed_state(big);
    step(8);
    CHECK(!strcmp(seen_state, "{\"taps\":9}"), "state %.20s", seen_state);

    desktop_stop();
    printf("rn_embed: failures %d\n", fails);
    return fails != 0;
}
