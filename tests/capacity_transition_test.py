"""Run a desktop capacity transition against the runtime headers.

Usage: python tests/capacity_transition_test.py [--cc clang]
"""
import argparse
import os
import subprocess
import tempfile
from pathlib import Path


HARNESS = r'''
#include <assert.h>
#include "audio_host.h"
#include "capacity.h"
#include "home_pages.h"

enum { STORE = 16, EXTRA = 17 };
static struct audio_state slots;
static struct cap_in inputs = {.wide = 1, .pages_on = 1, .game = 14, .cap = HP_CAP};   /* (14 game apps, as the console) */

static int used(void) {
    int n = 0;
    for (int k = 0; k < CAP_TABLE; k++) n += slots.apps[k].id != 0;
    return n;
}

/* The fixture owns registration state and fills the first eligible free slot. */
static int register_app(unsigned id, unsigned token, const struct cap_limit *limit) {
    int store_in = 0;
    int slot = -1;
    for (int k = 0; k < CAP_TABLE; k++) {
        if (slots.apps[k].id == STORE) store_in = 1;
        if (slots.apps[k].id == id) slot = k;
    }
    if (slot < 0) {
        int why = cap_admit(used(), store_in, id == STORE, limit);
        if (why != CAP_WHY_NONE) return -why;
        for (int k = 0; k < cap_slot_max(limit); k++) {
            if (slots.apps[k].id == 0) {
                slot = k;
                break;
            }
        }
        assert(slot >= 0);
    }
    slots.apps[slot] = (struct audio_app){.id = id, .token = token, .port = 1200 + id};
    return slot;
}

static void ready(int v5, double now) {
    struct ph_hdr msg = {.type = AUDIO_READY, .ver = PH_VER, .len = sizeof msg,
                         .token = AUDIO_VERSION};
    if (v5 == 2) memcpy(msg.slug, AUDIO_READY_18, sizeof AUDIO_READY_18);   /* a mixer that carries 18 */
    else if (v5) strcpy(msg.slug, AUDIO_READY_V5);                            /* 0.3.3 and older: 16 */
    unsigned version = audio_ready_version(&msg, sizeof msg);
    assert(version == (v5 ? 5u : 4u));
    assert(!v5 || audio_ready_slots(&msg) == (v5 == 2 ? 18u : 16u));
    audio_host_ready_slots(version, v5 ? audio_ready_slots(&msg) : AUDIO_V4_APPS, now);
}

static struct cap_limit check_limit(double now, unsigned version, int max, int why) {
    inputs.audio = audio_host_version(now);
    inputs.audio_slots = (int)audio_host_slots(now);
    assert(inputs.audio == version);
    struct cap_limit limit = cap_limit(&inputs);
    assert(limit.limit == max && limit.why == why && cap_slot_max(&limit) == max);
    return limit;
}

static void check_audio(unsigned version, unsigned count) {
    uint8_t wire[AUDIO_STATE_MAX];
    struct audio_state decoded;
    size_t n = audio_host_encode(wire, &slots, inputs.audio);
    assert(n == audio_state_size(count));
    assert(audio_state_decode(&decoded, wire, n) == version);
    assert(decoded.count == count);
    for (unsigned k = 0; k < AUDIO_MAXAPPS; k++) {
        struct audio_app expected = k < count ? slots.apps[k] : (struct audio_app){0};
        assert(decoded.apps[k].id == expected.id);
        assert(decoded.apps[k].token == expected.token);
        assert(decoded.apps[k].port == expected.port);
    }
}

static void check_pages(const int *owners, int n2, int n3) {
    /* The game's icons fill page 1. Use each app's unique glyph as its tile value. */
    struct cap_place placement = cap_place(used(), HP_CAP, HP_CAP, inputs.layout);
    assert(placement.keep == 0 && placement.unplaced == 0);
    assert(placement.n2 == n2 && placement.n3 == n3);
    int count = hp_count(placement.n2, placement.n3);
    assert(count == (n3 ? 3 : 2));

    int slot = 0;
    int page = hp_step(1, 1, count);
    for (int expected_page = 2; expected_page <= count; expected_page++) {
        assert(page == expected_page);
        int icons[HP_SLOTS] = {0};
        int n = page == 2 ? placement.n2 : placement.n3;
        for (int i = 0; i < n; i++) {
            while (slot < CAP_TABLE && slots.apps[slot].id == 0) slot++;
            assert(slot < CAP_TABLE);
            icons[i] = (int)slots.apps[slot++].id;
        }
        uint32_t values[HP_NVAL];
        int focus = hp_focus3(hp_focus_value(page, n - 1), count);
        hp_values(values, hp_page_value3(count, page), focus, icons);
        assert(values[0] == (unsigned)expected_page);
        assert(values[1] == (unsigned)(HP_FOCUS_P2 + n - 1 + (n3 ? HP_FOCUS_3 : 0)));
        for (int i = 0; i < HP_SLOTS; i++) {
            int offset = (expected_page - 2) * HP_SLOTS3 + i;
            assert(values[2 + i] == (unsigned)(i < n ? owners[offset] : 0));
        }
        page = hp_step(page, hp_wrap(hp_pos(n - 1, n), 1, 0), count);
    }
    assert(page == 1 && hp_step(1, -1, count) == count);
}

int main(void) {
    const int full[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, STORE};
    check_limit(1.0, 0, 8, CAP_WHY_HOME);
    inputs.layout = 2;
    check_limit(1.0, 0, 18, CAP_WHY_NONE);   /* no mixer heard: every app */
    inputs.layout = 0;
    ready(1, 1.0);
    check_limit(1.0, 5, 8, CAP_WHY_HOME);
    inputs.layout = 2;
    struct cap_limit limit = check_limit(1.0, 5, 16, CAP_WHY_AUDIO);   /* two pages carry 18; a 16-slot mixer keeps it to 16 */
    for (unsigned id = 1; id <= 7; id++) assert(register_app(id, id, &limit) == (int)id - 1);
    check_pages(full, 7, 0);

    inputs.layout = 3;
    limit = check_limit(1.0, 5, 16, CAP_WHY_AUDIO);
    assert(register_app(8, 8, &limit) == 7);
    check_pages(full, 8, 0);
    assert(register_app(9, 9, &limit) == 8);
    check_pages(full, 8, 1);
    for (unsigned id = 10; id <= 15; id++) assert(register_app(id, id, &limit) == (int)id - 1);
    assert(register_app(EXTRA, EXTRA, &limit) == -CAP_WHY_FULL);
    assert(register_app(STORE, STORE, &limit) == 15);
    assert(register_app(EXTRA, EXTRA, &limit) == -CAP_WHY_FULL);
    assert(used() == 16);
    check_pages(full, 8, 8);
    check_audio(5, 16);

    ready(0, 1.5);
    check_limit(1.5, 5, 16, CAP_WHY_AUDIO);
    limit = check_limit(1.75, 4, 8, CAP_WHY_AUDIO);
    assert(used() == 16 && register_app(EXTRA, EXTRA, &limit) == -CAP_WHY_FULL);
    assert(register_app(10, 110, &limit) == 9 && slots.apps[9].token == 110);
    check_pages(full, 8, 8);
    check_audio(4, 8);

    /* Drop eight owners and then one more. The store and app 10 stay in high slots. */
    const int removed[] = {0, 2, 4, 6, 10, 11, 12, 13};
    for (unsigned i = 0; i < sizeof removed / sizeof *removed; i++)
        slots.apps[removed[i]] = (struct audio_app){0};
    assert(used() == 8 && register_app(EXTRA, EXTRA, &limit) == -CAP_WHY_FULL);
    slots.apps[8] = (struct audio_app){0};
    assert(used() == 7 && register_app(EXTRA, EXTRA, &limit) == 0);
    const int legacy[] = {EXTRA, 2, 4, 6, 8, 10, 15, STORE};
    check_pages(legacy, 8, 0);
    check_audio(4, 8);

    ready(1, 2.0);
    limit = check_limit(2.0, 5, 16, CAP_WHY_AUDIO);
    assert(register_app(1, 101, &limit) == 2);
    const int recovered[] = {EXTRA, 2, 1, 4, 6, 8, 10, 15, STORE};
    check_pages(recovered, 8, 1);
    check_audio(5, 16);   /* The tail stays at 16 with holes in the middle. */
    const int reused[] = {4, 6, 8, 10, 11, 12, 13};
    for (unsigned i = 0; i < sizeof reused / sizeof *reused; i++)
        assert(register_app(20 + i, 120 + i, &limit) == reused[i]);
    const int refilled[] = {EXTRA, 2, 1, 4, 20, 6, 21, 8, 22, 10, 23, 24, 25, 26, 15, STORE};
    assert(used() == 16 && register_app(27, 127, &limit) == -CAP_WHY_FULL);
    check_pages(refilled, 8, 8);
    assert(slots.apps[9].id == 10 && slots.apps[9].token == 110);
    assert(slots.apps[15].id == STORE && slots.apps[15].token == STORE);
    check_audio(5, 16);

    /* A mixer that carries 18 (this host's audiod): 18 apps, two more in slots 16 and 17, on two pages
       (2 on page 1 after 14 game apps, 16 on page 2). */
    ready(2, 3.0);
    inputs.layout = 2;
    limit = check_limit(3.0, 5, 18, CAP_WHY_NONE);
    assert(register_app(30, 130, &limit) == 16 && register_app(31, 131, &limit) == 17);
    assert(used() == 18 && register_app(32, 132, &limit) == -CAP_WHY_FULL);
    check_audio(5, 18);
    { struct cap_place p = cap_place(18, 14, HP_CAP, 2); assert(p.keep == 2 && p.n2 == 16 && !p.unplaced); }
    /* The old mixer is back (its READYs only): 16, and its state never carries slots 16 and 17 (it would drop it). */
    ready(1, 3.5);
    check_limit(3.5, 5, 18, CAP_WHY_NONE);   /* (the 18 READY still counts for AUDIO_HOST_HEARD) */
    limit = check_limit(3.9, 5, 16, CAP_WHY_AUDIO);
    {
        uint8_t wire[AUDIO_STATE_MAX]; struct audio_state got;
        size_t n = audio_host_encode_slots(wire, &slots, AUDIO_VERSION_V5, audio_host_slots(3.9));
        assert(n == audio_state_size(16) && wire[15] == 16 && audio_state_decode(&got, wire, n) == 5 && !got.apps[16].id);
    }
    puts("capacity transitions ok");
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "clang"))
    args = parser.parse_args()
    runtime = Path(__file__).resolve().parents[1] / "sdk/runtime"
    default_tmp = Path.home() / ".cache/tmp"
    scratch = Path(os.environ.get("TMPDIR") or default_tmp).resolve()
    if scratch == Path("/tmp") or Path("/tmp") in scratch.parents:
        parser.error("TMPDIR must be outside /tmp")
    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as directory:
        src = Path(directory) / "capacity_transition.c"
        exe = Path(directory) / "capacity_transition"
        src.write_text(HARNESS)
        env = dict(os.environ, TMPDIR=str(scratch))
        subprocess.run(
            [args.cc, "-std=c11", "-D_POSIX_C_SOURCE=200809L",
             "-Wall", "-Wextra", "-Werror", "-I", str(runtime), str(src), "-o", str(exe)],
            check=True, env=env,
        )
        subprocess.run([str(exe)], check=True, env=env)


if __name__ == "__main__":
    main()
