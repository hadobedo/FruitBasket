// waker.c - started by phoned right before it exits for Rest Mode: waits for the PS5 to be awake again, sends
// FruitBasket to the ELF loader and exits. Holds nothing open while it waits.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "power_state.h"
#define PDIR "/data/fruitbasket/phoned"
static const char *g_mode = "w";
static void say(const char *s, int n) {
    FILE *f = fopen(PDIR "/waker.log", g_mode); g_mode = "a"; if (!f) return;
    time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
    fprintf(f, "%02d:%02d:%02d %s %d\n", tm.tm_hour, tm.tm_min, tm.tm_sec, s, n); fclose(f);
}
static int send_elf(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = n > 0 && n < (64 << 20) ? malloc(n) : NULL; int ok = b && fread(b, 1, n, f) == (size_t)n; fclose(f);
    if (!ok) { free(b); return -2; }
    int s = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a = {0};
    a.sin_family = AF_INET; a.sin_port = htons(9021); a.sin_addr.s_addr = htonl(0x7f000001);
    int r = s < 0 || connect(s, (struct sockaddr *)&a, sizeof a) ? -3 : 0;
    for (long o = 0; !r && o < n; ) { ssize_t w = write(s, b + o, n - o); if (w <= 0) r = -4; else o += w; }
    if (s >= 0) close(s); free(b); return r;
}
int main(void) {
    for (int i = 0; i < 3; i++) close(i);   // the sender's connection
    say("waiting for the wake, state", power_state());
    int awake = 0, last = -2;
    while (awake < 10) { sleep(1); int s = power_state(); if (s != last) { say("state", s); last = s; } awake = s == POWER_AWAKE ? awake + 1 : 0; }
    char o[16] = ""; FILE *f = fopen(PDIR "/owner", "r"); if (f) { if (!fgets(o, sizeof o, f)) o[0] = 0; fclose(f); }
    if (strcmp(o, "rest-mode")) { say("awake: another FruitBasket is here already", 0); return 0; }
    int r = -1; for (int i = 0; i < 20 && (r = send_elf(PDIR "/wake.elf")); i++) sleep(3);
    say("awake: FruitBasket sent, rc", r);
    return 0;
}
