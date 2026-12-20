// fbclaim.h - one app at a time for something only one program can drive (the PS5's Bluetooth chip, a USB device...).
// phone_claim / phone_holder / phone_release (phone.h) use it; tests/claim_test.c runs it on the host.
//
// A claim is a file, <dir>/<what>.lock, that its holder keeps flock'ed: the kernel lets go of the lock when the holder
// exits or crashes, so nothing stays stuck and no host is needed (it works under any FruitBasket). The file says who
// holds it ("pid<TAB>slug<TAB>name"): an app that can't have it can say which app does. Where the system has no flock
// (ENOSYS / EOPNOTSUPP / EINVAL) the pid in the file decides instead: it's held while that process lives.
#ifndef FB_CLAIM_H
#define FB_CLAIM_H
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define FB_CLAIM_DIR "/data/fruitbasket/claims"
#define FB_CLAIM_MAX 4      // claims one app holds at once
#define FB_CLAIM_NAME 32    // what: [a-z0-9_-], 1..31 characters ("bluetooth")

struct fb_claims { int n; struct { int fd; char what[FB_CLAIM_NAME]; } c[FB_CLAIM_MAX]; };

static inline int fb_claim_name_ok(const char *w) {
    if (!w || !w[0] || strlen(w) >= FB_CLAIM_NAME) return 0;
    for (const char *p = w; *p; p++) if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-')) return 0;
    return 1;
}
static inline int fb_claim_nolock(int e) { return e == ENOSYS || e == EOPNOTSUPP || e == EINVAL; }
static inline void fb_claim_path(char *b, size_t n, const char *dir, const char *what) { snprintf(b, n, "%s/%s.lock", dir, what); }

// the holder's name (its app name, else its slug) from the file's text; *pid its pid. 0: the text says nobody
static inline int fb_claim_parse(const char *t, long *pid, char *name, size_t n) {
    char slug[64] = "", nm[64] = ""; long p = 0;
    if (sscanf(t, "%ld\t%63[^\t\n]\t%63[^\n]", &p, slug, nm) < 2 || p <= 0) return 0;
    if (pid) *pid = p;
    if (name && n) snprintf(name, n, "%s", nm[0] ? nm : slug);
    return 1;
}
static inline int fb_claim_read(int fd, char *t, size_t n) {
    ssize_t r = pread(fd, t, n - 1, 0); t[r > 0 ? r : 0] = 0; return r > 0;
}

// 1: another app holds `what` (name: which one, "" if it didn't say), 0: nobody does, -1: can't tell
static inline int fb_claim_who(const struct fb_claims *cs, const char *dir, const char *what, char *name, size_t n) {
    if (name && n) name[0] = 0;
    if (!fb_claim_name_ok(what)) return -1;
    for (int i = 0; i < cs->n; i++) if (!strcmp(cs->c[i].what, what)) return 0;   // (ours)
    char path[256], t[160]; fb_claim_path(path, sizeof path, dir, what);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return errno == ENOENT ? 0 : -1;
    int held;
    if (!flock(fd, LOCK_SH | LOCK_NB)) { flock(fd, LOCK_UN); held = 0; }
    else if (errno == EWOULDBLOCK) held = 1;
    else if (fb_claim_nolock(errno)) { long pid = 0; held = fb_claim_read(fd, t, sizeof t) && fb_claim_parse(t, &pid, NULL, 0) && pid != getpid() && (kill((pid_t)pid, 0) == 0 || errno == EPERM); }
    else { close(fd); return -1; }
    if (held && name && n && fb_claim_read(fd, t, sizeof t)) fb_claim_parse(t, NULL, name, n);
    close(fd);
    return held;
}

// 0: `what` is ours now (or was already), 1: another app holds it (name: which one), -1: error (a bad name, a full
// table, or the file can't be made)
static inline int fb_claim_take(struct fb_claims *cs, const char *dir, const char *what, const char *slug, const char *app,
                                char *name, size_t n) {
    if (name && n) name[0] = 0;
    if (!fb_claim_name_ok(what)) return -1;
    for (int i = 0; i < cs->n; i++) if (!strcmp(cs->c[i].what, what)) return 0;
    if (cs->n >= FB_CLAIM_MAX) return -1;
    char path[256]; fb_claim_path(path, sizeof path, dir, what);
    mkdir(dir, 0777);
    int fd = open(path, O_RDWR | O_CREAT, 0666);
    if (fd < 0) return -1;
    if (flock(fd, LOCK_EX | LOCK_NB)) {
        int e = errno;
        if (e == EWOULDBLOCK) { close(fd); return fb_claim_who(cs, dir, what, name, n) == 0 ? -1 : 1; }   // (0: it was let go just now: try again)
        if (!fb_claim_nolock(e)) { close(fd); return -1; }
        char t[160]; long pid = 0;   // no flock here: a living pid in the file holds it
        if (fb_claim_read(fd, t, sizeof t) && fb_claim_parse(t, &pid, name, n) && pid != getpid() && (kill((pid_t)pid, 0) == 0 || errno == EPERM)) { close(fd); return 1; }
        if (name && n) name[0] = 0;
    }
    char t[160]; int len = snprintf(t, sizeof t, "%ld\t%s\t%s\n", (long)getpid(), slug ? slug : "", app ? app : "");
    if (ftruncate(fd, 0) || pwrite(fd, t, (size_t)len, 0) != len) { flock(fd, LOCK_UN); close(fd); return -1; }
    cs->c[cs->n].fd = fd; snprintf(cs->c[cs->n].what, FB_CLAIM_NAME, "%s", what); cs->n++;
    return 0;
}

// let go of `what` (nothing if it isn't ours)
static inline void fb_claim_give(struct fb_claims *cs, const char *what) {
    for (int i = 0; i < cs->n; i++) if (!strcmp(cs->c[i].what, what)) {
        if (ftruncate(cs->c[i].fd, 0)) {}   // (who held it: nobody now, even where there's no flock)
        flock(cs->c[i].fd, LOCK_UN); close(cs->c[i].fd);
        cs->c[i] = cs->c[--cs->n];
        return;
    }
}
#endif
