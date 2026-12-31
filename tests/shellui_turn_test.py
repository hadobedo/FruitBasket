"""audiod's speaker service start (audio_out.c, the console's code) against a fake ShellUI: never while another program
is in it (shellui_turn.h, or attached), nor in the 20 s after a game closes, and a try kept back isn't used up."""
import os, socket, subprocess
from pathlib import Path
root = Path(__file__).resolve().parents[1]; out = root / 'tests/build'; out.mkdir(exist_ok=True)
exe = out / 'shellui_turn_test'
c = r'''
#include <assert.h>
#include <stdlib.h>
#define audio_ms real_audio_ms
#include "audio_proto.h"
#undef audio_ms
static uint32_t now = 1000; static uint32_t audio_ms(void) { return now; }
static int port, turn_port;
#define SHELLUI_TURN_PORT turn_port
#include "spk_proto.h"
#undef SPK_PORT
#define SPK_PORT port
#include <unistd.h>
#define usleep(us) (void)(us)
#include "audio_out.c"
const uint8_t spk_service_elf[1];
static int game, traced, runs, ok, held, up_fd = -1;
pid_t inj_find(const char *n) { return !strcmp(n, "eboot.bin") ? (game ? 90 : -1) : 58; }
int inj_traced(const char *n) { assert(!strcmp(n, "SceShellUI")); return traced; }
int inj_run(pid_t p, const uint8_t *e, void (*l)(const char *, ...)) { (void)p; (void)e; (void)l; runs++;
    int t = shellui_turn_take(); held = t < 0; shellui_turn_leave(t); return ok ? 0 : -1; }
static int turn_free(void) { int t = shellui_turn_take(); shellui_turn_leave(t); return t >= 0; }
int main(int argc, char **argv) {
    (void)argc; (void)up_fd; port = atoi(argv[1]); turn_port = atoi(argv[2]);
    assert(audio_out_open() && runs == 1 && held && turn_free());      // a failed try: the turn held for it, then let go
    now += 29000; assert(audio_out_open() && runs == 1);               // (30 s between tries)
    now += 1000; int t = shellui_turn_take(); assert(t >= 0);
    for (int i = 0; i < 10; i++, now += 2000) assert(audio_out_open() && runs == 1);   // FruityMusic has the turn
    shellui_turn_leave(t); traced = 1;
    for (int i = 0; i < 10; i++, now += 2000) assert(audio_out_open() && runs == 1);   // an older one, attached
    assert(turn_free()); traced = 0;
    game = 1; now += 60000; assert(audio_out_open() && runs == 1);     // a game open
    game = 0; now += 2000; assert(audio_out_open() && runs == 1);      // just closed
    now += 17900; assert(audio_out_open() && runs == 1);
    now += 100; assert(audio_out_open() && runs == 2 && held);         // 20 s after it was last seen
    for (int i = 0; i < 20; i++) { now += 30000; assert(audio_out_open()); }
    assert(runs == 6 && turn_free());                                  // six tries in all: none lost to waiting
    now = 0xffffff00u; game = 1; g_injects = 0; assert(audio_out_open()); game = 0; now += 10000; assert(audio_out_open() && runs == 6);
    now += 10000; assert(audio_out_open() && runs == 7);               // (the clock wrapping round)
    ok = 1; now += 30000; assert(audio_out_open() && runs == 8 && turn_free());   // started, but it never came up
    now += 30000; assert(audio_out_open() && runs == 8);               // once per ShellUI
    puts("one load into ShellUI at a time, none as a game closes: ok"); return 0;
}
'''
def free(kind):
    s = socket.socket(socket.AF_INET, kind); s.bind(('127.0.0.1', 0)); p = s.getsockname()[1]; s.close(); return str(p)
subprocess.run([os.environ.get('CC', 'clang'), '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-DAUDIO_INJECT', '-DAUDIO_DIR="' + str(out) + '"',
                '-I', str(root / 'sdk/runtime'), '-I', str(root / 'sdk/audiod'), '-x', 'c', '-', '-o', str(exe)], text=True, input=c, check=True)
subprocess.run([exe, free(socket.SOCK_STREAM), free(socket.SOCK_DGRAM)], check=True, timeout=30)
