"""Exercise the host's startup checks without opening the phone."""
from pathlib import Path
import subprocess
import tempfile

host = Path('sdk/runtime/host.c').read_text()
gate = host[host.index('#ifndef NC_SETTLE_S'):host.index('static void nc_start(')]
sample = host[host.index('#define PLAY_AGE_S'):host.index('static double game_age(')]
tick = host[host.index('static void play_tick('):host.index('// ---- game toasts')]
source = r"""
#include <stdint.h>
#include <assert.h>
#include <sys/types.h>
#define L(...) ((void)0)
#define H_PP 0
#define CTL 0
#define FB_NC_BEAT 0
static int g_pid=1, g_nt=1, g_ncon=1, g_hmask=1, player=1, stations=141, beat;
static double age;
static double game_age(void) { return age; }
static int dr(int addr, uint32_t *out, int size) { *out=beat; return 0; }
static int sym_matched(const char *name, uint64_t addr) { return 1; }
static int rdw(uint64_t addr) { return stations; }
""" + gate + sample + """
static uint64_t rq(uint64_t addr) { return addr == PLAY_PED ? player : 1; }
""" + tick + """
static int step(int t) { age=t; beat+=50; play_tick(t); return nc_apps_ok(t); }
int main(void) {
    for(int t=1;t<70;t++) assert(!step(t));
    assert(step(70));
    player=0; assert(!step(71)); player=1;
    for(int t=72;t<82;t++) assert(!step(t));
    assert(step(82));
    stations=0; assert(!step(83)); stations=141;
    for(int t=84;t<94;t++) assert(!step(t));
    assert(step(94));
    beat-=50; assert(!step(95));
    for(int t=96;t<106;t++) assert(!step(t));
    assert(step(106));
    g_pid++; assert(!step(107));
    g_nclive_on=1; g_nclive=107;
    assert(!nc_apps_ok(116)); assert(nc_apps_ok(117));
}
"""
with tempfile.TemporaryDirectory() as d:
    exe = Path(d) / 'world_ready'
    subprocess.run(['cc', '-x', 'c', '-', '-o', exe], input=source, text=True, check=True)
    subprocess.run([exe], check=True)
