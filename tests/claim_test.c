// fbclaim.h: one app at a time, with real processes (a child is the other app). Built by claim_test.py.
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "fbclaim.h"
static const char *dir;
static int pipefd[2];
struct other { pid_t pid; int go; };
static struct other other(const char *what, int crash) {   // another app takes `what`, says so, then holds it until told to go
    int go[2]; assert(!pipe(go));
    pid_t p = fork(); assert(p >= 0);
    if (p == 0) {
        struct fb_claims cs = { 0 }; char nm[64];
        int r = fb_claim_take(&cs, dir, what, "fruitdabs", "FruitDabs", nm, sizeof nm);
        char c = (char)('0' + r); if (write(pipefd[1], &c, 1) != 1) _exit(9);
        if (read(go[0], &c, 1) != 1) _exit(9);
        if (crash) raise(SIGKILL);   // (no release: the kernel lets go)
        fb_claim_give(&cs, what);
        _exit(0);
    }
    char c; assert(read(pipefd[0], &c, 1) == 1 && c == '0');
    close(go[0]);
    return (struct other){ p, go[1] };
}
static void end(struct other o) { char c = 1; assert(write(o.go, &c, 1) == 1); close(o.go); waitpid(o.pid, NULL, 0); }
int main(int argc, char **argv) {
    assert(argc == 2); dir = argv[1]; assert(!pipe(pipefd));
    struct fb_claims me = { 0 }; char nm[64];
    assert(fb_claim_take(&me, dir, "Bluetooth", "vcv", "Vice City Vapor", nm, sizeof nm) == -1);   // bad names
    assert(fb_claim_take(&me, dir, "", "vcv", "x", nm, sizeof nm) == -1);
    assert(fb_claim_take(&me, dir, "../x", "vcv", "x", nm, sizeof nm) == -1);
    assert(fb_claim_who(&me, dir, "bluetooth", nm, sizeof nm) == 0);   // nobody yet (no file)

    struct other o = other("bluetooth", 0);   // another app has it: we're told who
    assert(fb_claim_who(&me, dir, "bluetooth", nm, sizeof nm) == 1 && !strcmp(nm, "FruitDabs"));
    assert(fb_claim_take(&me, dir, "bluetooth", "vcv", "Vice City Vapor", nm, sizeof nm) == 1 && !strcmp(nm, "FruitDabs"));
    assert(fb_claim_take(&me, dir, "usb-dac", "vcv", "Vice City Vapor", nm, sizeof nm) == 0);   // something else: ours
    end(o);   // it lets go
    assert(fb_claim_who(&me, dir, "bluetooth", nm, sizeof nm) == 0 && !nm[0]);
    assert(fb_claim_take(&me, dir, "bluetooth", "vcv", "Vice City Vapor", nm, sizeof nm) == 0);
    assert(fb_claim_take(&me, dir, "bluetooth", "vcv", "Vice City Vapor", nm, sizeof nm) == 0);   // again: still ours
    assert(fb_claim_who(&me, dir, "bluetooth", nm, sizeof nm) == 0);   // (ours is not "another app")
    fb_claim_give(&me, "bluetooth");
    fb_claim_give(&me, "bluetooth");   // (twice: nothing)

    o = other("bluetooth", 1);   // another app has it and crashes: free again
    assert(fb_claim_take(&me, dir, "bluetooth", "vcv", "Vice City Vapor", nm, sizeof nm) == 1);
    end(o);
    assert(fb_claim_take(&me, dir, "bluetooth", "vcv", "Vice City Vapor", nm, sizeof nm) == 0);

    char t[] = "123\tfruitdabs\tFruitDabs\n"; long pid = 0;   // the file's text
    assert(fb_claim_parse(t, &pid, nm, sizeof nm) && pid == 123 && !strcmp(nm, "FruitDabs"));
    assert(fb_claim_parse("7\tslugonly\n", &pid, nm, sizeof nm) && !strcmp(nm, "slugonly"));
    assert(!fb_claim_parse("", &pid, nm, sizeof nm) && !fb_claim_parse("x\ty\n", &pid, nm, sizeof nm));
    struct fb_claims full = { 0 };   // up to FB_CLAIM_MAX
    for (int i = 0; i < FB_CLAIM_MAX; i++) { char w[16]; snprintf(w, sizeof w, "r%d", i); assert(fb_claim_take(&full, dir, w, "a", "A", nm, sizeof nm) == 0); }
    assert(fb_claim_take(&full, dir, "one-more", "a", "A", nm, sizeof nm) == -1);
    puts("claim: ok");
    return 0;
}
