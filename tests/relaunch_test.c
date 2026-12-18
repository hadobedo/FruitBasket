// relaunch_test.c - an app that stopped (uninstalled, or stopped itself) and the launches after (host.c apps_launch).
// relaunch_test.py puts host.c's launch code in at the HOST marker. Mocks: the app list, the cap, the ELF loader.
// The bug: install Hello, uninstall it, fill the 8th slot (Beep Test), install Hello again from the store while full
// (the store can't start it), remove Beep Test: Hello never started, its old "stopped" stuck.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <utime.h>
#include <fcntl.h>
#define FB_APPS "tests/build/relaunch"
#define APP_FB "fruitbasket"
static char lastlog[512];
#define L(...) (snprintf(lastlog, sizeof lastlog, __VA_ARGS__), printf("  log: %s\n", lastlog))
struct app { int x; }; static struct app g_app; static int running;   // hello registered
static struct app *app_find(const char *s) { return running && !strcmp(s, "hello") ? &g_app : NULL; }
#define app_run app_find   /* (no kept icons here) */
struct cap_limit { int limit; }; static int full;
static struct cap_limit cap_now(double t) { (void)t; struct cap_limit l = {8}; return l; }
static int apps_used(void) { return full ? 8 : 7; }
static int cap_admit(int used, int fb, int self, struct cap_limit *l) { (void)fb; (void)self; return used >= l->limit ? 1 : 0; }
static int waiting_noted;
static void cap_note(const char *s, const char *st, int why, double t) { (void)s; (void)why; (void)t; if (!strcmp(st, "waiting")) waiting_noted++; }
static int cap_noted(const char *s, const char *st, double t) { (void)s; (void)st; (void)t; return 0; }
static void cap_forget(const char *s) { (void)s; }
static int g_capdirty;
static int sends; static int elf_send(const char *p) { (void)p; sends++; running = 1; return 0; }
struct launch;
static int ctl_too_old(const char *s, struct launch *l) { (void)s; (void)l; return 0; }
static int payload_once(const char *s, const char *p, struct launch *l) { (void)s; (void)p; (void)l; return 0; }
static double phone_now(void) { return 0; }
/*@HOST@*/
static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL relaunch_test.c:%d: %s\n", __LINE__, #c); fails++; } } while (0)
static void install(const char *slug, const char *body, time_t mtime) {   // as the store does: a temporary file, then rename
    char d[256], tmp[300], p[300]; snprintf(d, sizeof d, FB_APPS "/%s", slug); mkdir(d, 0777);
    snprintf(tmp, sizeof tmp, "%s/app.elf.tmp", d); snprintf(p, sizeof p, "%s/app.elf", d);
    FILE *f = fopen(tmp, "w"); fputs(body, f); fclose(f);
    struct utimbuf u = {mtime, mtime}; utime(tmp, &u); rename(tmp, p);
}
static void rm_app(const char *slug) { char p[256]; snprintf(p, sizeof p, "rm -rf " FB_APPS "/%s", slug); system(p); }
static void bye(void) { running = 0; launch_note("hello", 1); }   // its run ends by itself (uninstall: told to stop)
static double t = 1000;
static void ticks(int n) { for (int i = 0; i < n; i++) apps_launch(t += 2); }
static void reset(void) { system("rm -rf " FB_APPS); mkdir("tests/build", 0777); mkdir(FB_APPS, 0777); for (int i = 0; i < 32; i++) launch_unpin(&g_ln[i]); memset(g_ln, 0, sizeof g_ln); running = full = sends = waiting_noted = 0; }
int main(void) {
    time_t now = time(NULL);

    printf("the PS5 repro: installed, uninstalled, installed again while full, room again: started\n");
    reset(); install("hello", "build 1", now - 600); running = 1; full = 1;
    ticks(1); CHECK(!sends);
    bye(); ticks(1); rm_app("hello"); full = 0; ticks(1); CHECK(!sends);
    full = 1; install("hello", "build 1", now - 30);
    ticks(1); CHECK(waiting_noted > 0); CHECK(!sends);   // full: waiting, not started
    full = 0; ticks(20); CHECK(sends == 1);

    printf("stopped by itself, nothing installed: stays stopped\n");
    sends = 0; ticks(40); bye(); ticks(40); CHECK(!sends);

    printf("same build, same size, same mtime, installed again with a tick while it was gone\n");
    reset(); install("hello", "build 1", now - 600); running = 1; ticks(1);
    bye(); ticks(1); rm_app("hello"); ticks(1);
    install("hello", "build 1", now - 600); full = 1; ticks(3); CHECK(!sends);
    full = 0; ticks(20); CHECK(sends == 1);

    printf("same build, same size, same mtime, uninstalled and installed again between two ticks\n");
    reset(); install("hello", "build 1", now - 600); running = 1; ticks(1);
    bye(); CHECK(launch_get("hello")->pin); rm_app("hello"); install("hello", "build 1", now - 600);
    { struct stat st; CHECK(!stat(FB_APPS "/hello/app.elf", &st) && (long long)st.st_ino != launch_get("hello")->si); }   // (the old one held open: never the same inode, even on ext4)
    ticks(20); CHECK(sends == 1); CHECK(!launch_get("hello")->pin);   // (let go once started)

    printf("stopped, its BYE came after the folder went: installed again, started\n");
    reset(); install("hello", "build 1", now - 600); running = 1; ticks(1);
    rm_app("hello"); bye(); ticks(1); install("hello", "build 2", now - 30); ticks(20); CHECK(sends == 1);

    printf("stopped, the folder still there but no app.elf (cleaned later): installed again, started\n");
    reset(); install("hello", "build 1", now - 600); running = 1; ticks(1);
    bye(); unlink(FB_APPS "/hello/app.elf"); ticks(1); install("hello", "build 1", now - 600); ticks(20); CHECK(sends == 1);

    printf("stopped, then updated in place (a newer build): started\n");
    reset(); install("hello", "build 1", now - 600); running = 1; ticks(1);
    bye(); ticks(5); CHECK(!sends); install("hello", "build 22", now - 30); ticks(20); CHECK(sends == 1);

    if (fails) fprintf(stderr, "relaunch_test: %d FAILED\n", fails); else printf("relaunch ok\n"); return !!fails;
}
