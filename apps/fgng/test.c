// The FGNG app against a fake FGNG settings page: web.txt in a folder of its own, a server on loopback that serves
// the page gzipped (test_page.html) and answers api/state and api/set as FGNG's loader/web.c does. Also the gzip
// reader on its own: stored, fixed and dynamic blocks (the Makefile makes the .gz files with Python's gzip).
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "phone_desktop.h"
#include "app_gen.h"
#include "ngweb.h"

void app_stop(void) {}

static uint8_t *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb"); if (!f) { fprintf(stderr, "no %s\n", path); exit(1); }
    fseek(f, 0, SEEK_END); long k = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)k + 1); assert(fread(b, 1, (size_t)k, f) == (size_t)k); fclose(f);
    b[k] = 0; *n = (size_t)k; return b;
}

// ---- the fake page ----
static uint8_t *g_gz; static size_t g_gzn;
static int g_lfd, g_port, g_pages, g_sets, g_bad_key;
static char g_version[16] = "1.0.0-beta7";
static struct { const char *name; int v; } V[] = {{"enabled", 1}, {"mode", 1}, {"sharpen", 40}, {"hud", 0}, {"fov", 100}, {"vi_no_bloom", 0},
                                                  {"web", 1}, {"report", 1}, {"shiny", 0}, {"no_row", 3}};
#define NV ((int)(sizeof V / sizeof V[0]))
static int state_json(char *o, size_t n, int auth) {
    int k = snprintf(o, n, "{\"version\":\"%s\",\"build\":\"release\",\"game\":\"running\",\"fps\":[30.2,120.0],\"auth\":%d,\"extra\":{\"a\":[1,{\"b\":\"}\"}]},\"s\":{",
                     g_version, auth);
    for (int i = 0; i < NV; i++) k += snprintf(o + k, n - (size_t)k, "%s\"%s\":[%d,%d]", i ? "," : "", V[i].name, V[i].v, i == 1);
    return k + snprintf(o + k, n - (size_t)k, "}}");
}
static void reply(int fd, int code, const char *type, const char *enc, const void *body, size_t n) {
    char h[256];
    int k = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\n%s%s%sContent-Length: %zu\r\nConnection: close\r\n\r\n",
                     code, code == 200 ? "OK" : "Forbidden", type, enc ? "Content-Encoding: " : "", enc ? enc : "", enc ? "\r\n" : "", n);
    assert(write(fd, h, (size_t)k) == k);
    for (size_t o = 0; o < n;) { size_t c = n - o < 700 ? n - o : 700; ssize_t w = write(fd, (const char *)body + o, c); assert(w > 0); o += (size_t)w; }   // (in pieces)
}
static void *server(void *arg) {
    (void)arg;
    for (;;) {
        int fd = accept(g_lfd, NULL, NULL);
        if (fd < 0) { if (errno == EINTR) continue; return NULL; }
        char req[2048]; size_t got = 0; req[0] = 0;
        while (got < sizeof req - 1 && !strstr(req, "\r\n\r\n")) { ssize_t k = read(fd, req + got, sizeof req - 1 - got); if (k <= 0) break; got += (size_t)k; req[got] = 0; }
        char method[8], path[512]; char js[2048];
        if (sscanf(req, "%7s %511s", method, path) != 2) { close(fd); continue; }
        if (!strcmp(path, "/")) { assert(strstr(req, "Accept-Encoding: gzip")); g_pages++; reply(fd, 200, "text/html; charset=utf-8", "gzip", g_gz, g_gzn); }
        else if (!strncmp(path, "/api/state", 10)) {
            int auth = strstr(path, "k=123456") ? 1 : 0;
            reply(fd, 200, "application/json", NULL, js, (size_t)state_json(js, sizeof js, auth));
        } else if (!strncmp(path, "/api/set", 8) && !strcmp(method, "POST")) {
            char name[40] = ""; int v = 0; const char *n = strstr(path, "name="), *val = strstr(path, "value=");
            if (!strstr(path, "k=123456")) { g_bad_key++; const char *e = "{\"error\":\"the key is not right\"}"; reply(fd, 403, "application/json", NULL, e, strlen(e)); close(fd); continue; }
            if (n) sscanf(n + 5, "%39[^&]", name);
            if (val) v = atoi(val + 6);
            int ok = 0;
            for (int i = 0; i < NV; i++) if (!strcmp(V[i].name, name)) { V[i].v = v; ok = 1; }
            g_sets++;
            if (!ok || !strcmp(name, "shiny")) { const char *e = "{\"error\":\"shiny is read only\"}"; reply(fd, 400, "application/json", NULL, e, strlen(e)); }
            else reply(fd, 200, "application/json", NULL, js, (size_t)state_json(js, sizeof js, 1));
        } else { const char *e = "{\"error\":\"not found\"}"; reply(fd, 404, "application/json", NULL, e, strlen(e)); }
        close(fd);
    }
}

// ---- checks ----
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static const char *T(int i) { return desktop_screen()->texts[i]; }
static const struct desktop_row *R(int i) { return &desktop_screen()->rows[i]; }
static int NROWS(void) { return desktop_screen()->row_count; }
static int row_of(const char *title) { for (int i = 0; i < NROWS(); i++) if (!strcmp(R(i)->title, title)) return i; return -1; }
enum { K_SWITCH_D2 = 1, K_SWITCH_D, K_SWITCH, K_NUMBER, K_NUMBER_D, K_CHOICE, K_OPEN, K_SHUT };

static void test_gunzip(void) {
    printf("gzip\n");
    size_t hn, n0, n9, nf;
    uint8_t *html = slurp("../test_page.html", &hn), *z0 = slurp("page0.gz", &n0), *z9 = slurp("page.gz", &n9), *zf = slurp("big.gz", &nf);
    static uint8_t out[1 << 20];
    long k = ng_gunzip(z0, n0, out, sizeof out);
    CHECK(k == (long)hn && !memcmp(out, html, hn), "stored blocks: %ld of %zu", k, hn);
    k = ng_gunzip(z9, n9, out, sizeof out);
    CHECK(k == (long)hn && !memcmp(out, html, hn), "the page: %ld of %zu", k, hn);
    size_t bn; uint8_t *big = slurp("big.txt", &bn);
    k = ng_gunzip(zf, nf, out, sizeof out);
    CHECK(k == (long)bn && !memcmp(out, big, bn), "a big file: %ld of %zu", k, bn);
    CHECK(ng_gunzip(z9, n9, out, 100) < 0, "too small a buffer must fail");
    z9[n9 / 2] ^= 0x55; k = ng_gunzip(z9, n9, out, sizeof out);
    CHECK(k < 0 || memcmp(out, html, hn), "a broken stream came out as the page");
    const char *real = getenv("FGNG_REAL_GZ");   // (FGNG's own page, when you have one: not in the repo)
    if (real) { size_t rn; uint8_t *r = slurp(real, &rn); k = ng_gunzip(r, rn, out, sizeof out - 1); out[k > 0 ? k : 0] = 0;
                static struct ng_table t; CHECK(k > 0 && !ng_table_parse((char *)out, &t), "FGNG's page");
                printf("  FGNG's own page: %ld bytes, %d settings in %d sections\n", k, t.nr, t.ns); free(r); }
    printf("  stored, fixed / dynamic, %zu-byte file: ok\n", bn);
    free(html); free(z0); free(z9); free(zf); free(big);
}

int main(void) {
    test_gunzip();
    printf("app\n");
    size_t n; g_gz = slurp("page.gz", &n); g_gzn = n;
    g_lfd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(0x7F000001);
    assert(!bind(g_lfd, (struct sockaddr *)&a, sizeof a) && !listen(g_lfd, 8));
    socklen_t al = sizeof a; getsockname(g_lfd, (struct sockaddr *)&a, &al); g_port = ntohs(a.sin_port);
    pthread_t th; pthread_create(&th, NULL, server, NULL);

    char dir[] = "fgng-XXXXXX"; assert(mkdtemp(dir)); setenv("FGNG_DIR", dir, 1);
    char p[64]; snprintf(p, sizeof p, "%s/web.txt", dir);
    FILE *f = fopen(p, "w"); fprintf(f, "FGNG settings page, for a phone or a PC on this network:\nhttp://192.168.1.50:%d/?k=123456\n", g_port); fclose(f);

    desktop_start();
    CHECK(g_pages == 1, "the page asked %d times", g_pages);
    CHECK(strstr(T(0), "~COLOR_VALUE_WARNING~120 FPS~s~  ~COLOR_PURPLE~FROM 30") && strstr(T(0), "FGNG 1.0.0-beta7"), "live line: %s", T(0));
    // page 0: the section's title, then its rows: a switch, a choice (its options), a number; FGNG's text under the switch and number
    CHECK(NROWS() == 4 && !strcmp(R(0)->title, "FRAME GENERATION") && R(0)->icon == K_OPEN, "page 0: %d rows, %s %d", NROWS(), R(0)->title, R(0)->icon);
    CHECK(row_of("Frame Generation") == 1 && R(1)->icon == K_SWITCH && R(1)->value == 1 && !R(1)->subtitle[0], "switch: %d %d %s", R(1)->icon, R(1)->value, R(1)->subtitle);
    CHECK(row_of("Frame Rates") == 2 && R(2)->icon == K_CHOICE && R(2)->value == 1, "choice: kind %d value %d", R(2)->icon, R(2)->value);
    CHECK(!strcmp(R(2)->subtitle, "~COLOR_GRAY_MID~30 to 60~s~     ~COLOR_VALUE_WARNING~40 to 120~s~     ~COLOR_GRAY_MID~60 to 120~s~     ~COLOR_GRAY_MID~Unlocked~s~"), "options: [%s]", R(2)->subtitle);
    CHECK(row_of("Sharpening") == 3 && R(3)->icon == K_NUMBER_D && R(3)->value == 40 && !strcmp(R(3)->subtitle, "0 off, 40 low, 68 medium, 92 high"), "number: %d %s", R(3)->value, R(3)->subtitle);
    // a choice: Right (as Cross) steps on (60 to 120), takes effect at the next start; Left back, and wraps
    desktop_event(PHONE_EV_ROW(2));
    CHECK(V[1].v == 2 && R(2)->value == 2 && strstr(R(2)->subtitle, "~COLOR_VALUE_WARNING~60 to 120~s~") && strstr(T(1), "next start"), "mode right: %d, %d, %s", V[1].v, R(2)->value, T(1));
    desktop_event(PHONE_EV_ROW_LEFT(2));
    CHECK(V[1].v == 1, "mode left: %d", V[1].v);
    desktop_event(PHONE_EV_ROW_LEFT(2)); desktop_event(PHONE_EV_ROW_LEFT(2));
    CHECK(V[1].v == 3, "mode wraps to Unlocked: %d", V[1].v);
    // a switch, then a number in steps (0..100: 5 a step, kept in range)
    desktop_event(PHONE_EV_ROW(1));
    CHECK(V[0].v == 0 && R(1)->value == 0, "enabled: %d, row %d", V[0].v, R(1)->value);
    desktop_event(PHONE_EV_ROW(3));
    CHECK(V[2].v == 45, "sharpen +: %d", V[2].v);
    V[2].v = 98; desktop_advance(1100);
    desktop_event(PHONE_EV_ROW(3));
    CHECK(V[2].v == 100, "sharpen kept at 100: %d", V[2].v);
    int sets = g_sets; desktop_event(PHONE_EV_ROW(3));
    CHECK(g_sets == sets, "at the end: no request");
    // Cross on a title folds its section (no request), again opens it
    desktop_event(PHONE_EV_ROW(0));
    CHECK(NROWS() == 1 && R(0)->icon == K_SHUT && g_sets == sets, "folded: %d rows", NROWS());
    desktop_event(PHONE_EV_ROW(0));
    CHECK(NROWS() == 4 && R(0)->icon == K_OPEN, "opened: %d rows", NROWS());
    // HUD Rules: its options, the chosen one gold (a new tab: the list empty for a moment, so the page scrolls to its top)
    desktop_event(EV_NG_TAB1);
    CHECK(NROWS() == 0, "a new tab: the list empty first (%d)", NROWS());
    desktop_advance(400);
    CHECK(R(1)->icon == K_CHOICE && strstr(R(1)->subtitle, "~COLOR_VALUE_WARNING~By the game's UI mark~s~     ~COLOR_GRAY_MID~Always~s~     ~COLOR_GRAY_MID~None~s~"), "choice: %d [%s]", R(1)->icon, R(1)->subtitle);
    // Tuning: HUD, the unknown section (Shiny), Write Report; the page's own switch (web) never
    desktop_event(EV_NG_TAB1);
    CHECK(!strcmp(R(0)->title, "TUNING") && row_of("HUD Rules") == 1 && row_of("TOOLS") >= 2 && row_of("Write Report") >= 3 && row_of("Shiny") >= 3 &&
          row_of("Phone Settings Page") < 0, "page 1: %s %s", R(0)->title, R(1)->title);
    int sh = row_of("Shiny");
    desktop_event(PHONE_EV_ROW(sh));
    CHECK(strstr(T(1), "shiny is read only") != NULL, "a refused change: %s", T(1));
    // Patches: options with their own values (field of view: 100, 110, 120)
    desktop_event(EV_NG_TAB2); desktop_advance(400);
    CHECK(row_of("Field of View") == 1 && R(1)->icon == K_CHOICE && R(1)->value == 0, "patches: %d %d", R(1)->icon, R(1)->value);
    desktop_event(PHONE_EV_ROW_LEFT(1));
    CHECK(V[4].v == 120, "fov left wraps to 120: %d", V[4].v);
    // L1 / R1: the tab before / after (Patches -> Upscaling -> Frame Gen, and back)
    desktop_event(PHONE_EV_TAB_R1); desktop_advance(400);
    CHECK(desktop_screen()->ints[2] == 3, "R1: tab %d", desktop_screen()->ints[2]);
    desktop_event(PHONE_EV_TAB_R1); desktop_advance(400);
    CHECK(desktop_screen()->ints[2] == 0 && row_of("Frame Rates") >= 0, "R1 wraps: tab %d", desktop_screen()->ints[2]);
    desktop_event(PHONE_EV_TAB_L1); desktop_advance(400);
    CHECK(desktop_screen()->ints[2] == 3, "L1 wraps: tab %d", desktop_screen()->ints[2]);
    // a new FGNG version: its table again
    snprintf(g_version, sizeof g_version, "1.0.0-beta8"); desktop_advance(1100); desktop_advance(1100);
    CHECK(g_pages == 2 && strstr(T(0), "beta8"), "the table after a new version: %d pages", g_pages);
    // FGNG's page gone (web=0, or FGNG closed): says so, and finds it again
    shutdown(g_lfd, SHUT_RDWR); close(g_lfd); pthread_join(th, NULL); desktop_advance(1100);
    CHECK(strstr(T(0), "ISN'T RUNNING") && NROWS() == 0, "no page: %s", T(0));
    { char rp[300]; snprintf(rp, sizeof rp, "%s/rested", dir); FILE *f = fopen(rp, "w"); fclose(f);   // ended for Rest Mode in mid-game
      desktop_advance(1100); CHECK(strstr(T(0), "PAUSED AFTER REST MODE"), "rested: %s", T(0)); unlink(rp); }
    { char sp[300]; snprintf(sp, sizeof sp, "%s/settings.txt", dir); FILE *f = fopen(sp, "w"); fputs("fps = 60\nweb_port = 8111\nweb = 0\n", f); fclose(f);
      desktop_advance(1100); CHECK(strstr(T(0), "NO ANSWER"), "web=0: %s", T(0)); unlink(sp); }
    CHECK(g_bad_key == 0, "a request without the key");
    unlink(p); rmdir(dir);
    desktop_stop();
    printf(fails ? "fgng: %d FAILED\n" : "fgng: passed\n", fails);
    return fails != 0;
}
