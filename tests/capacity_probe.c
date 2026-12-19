// Standalone target ABI check. Synthetic records only. No host, mixer or game required.
#include "capacity.h"
#include "audio_host.h"
#include "home_pages.h"
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
static int probe(void) {
    struct cap_in in = {1, 1, 0, 3, 5};
    struct cap_limit limit = cap_limit(&in);
    CHECK(limit.limit == 16);
    struct audio_state state = {0}, decoded;
    unsigned char wire[AUDIO_STATE_MAX];
    for (int i = 0; i < 16; i++) {
        CHECK(cap_admit(i, i > 0, i == 0, &limit) == CAP_WHY_NONE);
        state.apps[i].id = 100 + i;
        state.apps[i].token = 1000 + i;
    }
    CHECK(cap_admit(16, 1, 0, &limit) == CAP_WHY_FULL);
    for (int game = 1; game <= 32; game++) {
        struct cap_place p = cap_place(16, game, HP_CAP, 3);
        CHECK(!p.unplaced && p.keep + p.n2 + p.n3 == 16);
        CHECK(p.keep <= CAP_GRID && p.n2 <= HP_SLOTS && p.n3 <= HP_SLOTS);
        if (game == 14) CHECK(p.keep == 2 && p.n2 == 8 && p.n3 == 6);
    }
    for (int i = 0; i < 1000; i++) {
        unsigned v = i % 2 ? 4 : 5;
        in.audio = v;
        CHECK(cap_limit(&in).limit == (v == 4 ? 8 : 16));
        state.apps[15].token++;
        size_t n = audio_host_encode(wire, &state, v);
        CHECK(n == (v == 4 ? 112 : 208));
        CHECK(audio_state_decode(&decoded, wire, n) == v);
        for (int j = 0; j < 16; j++)
            CHECK(decoded.apps[j].token == (v == 4 && j >= 8 ? 0 : state.apps[j].token));
    }
    in.audio = 5;
    in.layout = 2;   /* two pages carry 16 */
    CHECK(cap_limit(&in).limit == 16 && cap_limit(&in).why == CAP_WHY_NONE);
    for (int game = 1; game <= 32; game++) {
        struct cap_place p = cap_place(16, game, HP_CAP, 2);
        CHECK(!p.unplaced && !p.n3 && p.keep + p.n2 == 16);
        CHECK(p.keep <= CAP_GRID && p.n2 <= HP_SLOTS);
    }
    in.pages_on = 0;
    CHECK(cap_limit(&in).why == CAP_WHY_PAGES);
    return 0;
}
int main(void) {
    int line = probe();
#ifdef __PROSPERO__
    FILE *out = fopen("/data/fruitbasket/capacity-probe.log", "a");
    if (!out) return 2;
#else
    FILE *out = stdout;
#endif
    fprintf(out, "16 slots, 32 layouts, 1000 audio round trips: %s (line %d)\n", line ? "FAIL" : "PASS", line);
    fclose(out);
    return line != 0;
}
