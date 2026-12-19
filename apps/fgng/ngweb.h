// ngweb.h - FGNG's settings page from the console itself: its address and key (web.txt), the settings table its page
// carries (the page's "const T = {...}"), and its two requests (api/state, api/set). Header-only, no allocations
// beyond the caller's buffers, so the desktop test runs the same code against a fake page.
//
// What FGNG serves (its loader/web.c, read from the 1.0.0-beta7 builds' page):
//   web.txt   "FGNG settings page, for a phone or a PC on this network:\nhttp://<ip>:<port>/?k=<6 digits>\n"
//   GET /     the page, gzip only (Content-Encoding: gzip): T = {sections: [{id, title, rows: [name]}],
//             rows: {name: {label, text, start, options?: [[value, label]]}}, switches: [{name, min, max, def}]}
//   GET /api/state?k=<key>                         {version, build, game, fps: [game, out], auth, s: {name: [value, preset]}}
//   POST /api/set?k=<key>&name=<name>&value=<n>    the same state after the change; {"error": "..."} on a refusal
// Copyright (C) 2026 hadobedo. GPL-3.0-or-later.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>

// ---- inflate (RFC 1951) and gzip (RFC 1952): the page comes gzip only, and there is no zlib in a payload ----
typedef struct { const uint8_t *in, *ie; uint8_t *out; size_t on, cap; uint32_t bb; int bn, err; } ng_inf;
typedef struct { short cnt[16], sym[320]; } ng_huff;
static int ng_bits(ng_inf *s, int k) {
    uint32_t v = s->bb;
    while (s->bn < k) { if (s->in >= s->ie) { s->err = 1; return 0; } v |= (uint32_t)*s->in++ << s->bn; s->bn += 8; }
    s->bb = k < 32 ? v >> k : 0; s->bn -= k;
    return (int)(v & ((1u << k) - 1));
}
static int ng_build(ng_huff *h, const uint8_t *len, int n) {   // canonical code from the lengths: 0 ok
    short off[16]; memset(h->cnt, 0, sizeof h->cnt);
    for (int i = 0; i < n; i++) h->cnt[len[i]]++;
    if (h->cnt[0] == n) return 0;   // (no codes: a distance table with none is allowed)
    int left = 1;
    for (int l = 1; l < 16; l++) { left <<= 1; left -= h->cnt[l]; if (left < 0) return -1; }
    off[1] = 0; for (int l = 1; l < 15; l++) off[l + 1] = (short)(off[l] + h->cnt[l]);
    for (int i = 0; i < n; i++) if (len[i]) h->sym[off[len[i]]++] = (short)i;
    return 0;
}
static int ng_dec(ng_inf *s, const ng_huff *h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= ng_bits(s, 1); if (s->err) return -1;
        int c = h->cnt[l];
        if (code - c < first) return h->sym[index + (code - first)];
        index += c; first += c; first <<= 1; code <<= 1;
    }
    return -1;
}
static int ng_codes(ng_inf *s, const ng_huff *lc, const ng_huff *dc) {
    static const short lb[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const short le[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const short db[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const short de[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    for (;;) {
        int sym = ng_dec(s, lc);
        if (sym < 0) return -1;
        if (sym < 256) { if (s->on >= s->cap) return -1; s->out[s->on++] = (uint8_t)sym; continue; }
        if (sym == 256) return 0;
        sym -= 257; if (sym >= 29) return -1;
        int len = lb[sym] + ng_bits(s, le[sym]);
        int d = ng_dec(s, dc); if (d < 0 || d >= 30) return -1;
        size_t dist = (size_t)(db[d] + ng_bits(s, de[d]));
        if (s->err || dist > s->on || s->on + (size_t)len > s->cap) return -1;
        for (int i = 0; i < len; i++, s->on++) s->out[s->on] = s->out[s->on - dist];
    }
}
static int ng_inflate(ng_inf *s) {   // 0: s->on bytes in s->out
    for (int last = 0; !last;) {
        last = ng_bits(s, 1); int type = ng_bits(s, 2);
        if (s->err) return -1;
        if (type == 0) {   // stored: to the byte, LEN and ~LEN, then the bytes
            s->bb = 0; s->bn = 0;
            if (s->ie - s->in < 4) return -1;
            unsigned n = s->in[0] | s->in[1] << 8, nn = s->in[2] | s->in[3] << 8; s->in += 4;
            if ((n ^ 0xFFFF) != nn || (size_t)(s->ie - s->in) < n || s->on + n > s->cap) return -1;
            memcpy(s->out + s->on, s->in, n); s->in += n; s->on += n;
        } else if (type == 1) {   // fixed codes
            static ng_huff lc, dc; static int made;
            if (!made) {
                uint8_t l[288];
                for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                ng_build(&lc, l, 288);
                for (int i = 0; i < 30; i++) l[i] = 5;
                ng_build(&dc, l, 30); made = 1;
            }
            if (ng_codes(s, &lc, &dc)) return -1;
        } else if (type == 2) {   // dynamic codes
            static const uint8_t ord[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
            int nl = ng_bits(s, 5) + 257, nd = ng_bits(s, 5) + 1, nc = ng_bits(s, 4) + 4;
            if (s->err || nl > 286 || nd > 30) return -1;
            uint8_t l[320] = {0}; ng_huff lc, dc;
            for (int i = 0; i < nc; i++) l[ord[i]] = (uint8_t)ng_bits(s, 3);
            if (ng_build(&lc, l, 19)) return -1;
            for (int i = 0; i < nl + nd;) {
                int sym = ng_dec(s, &lc); if (sym < 0) return -1;
                if (sym < 16) { l[i++] = (uint8_t)sym; continue; }
                int v = 0, rep;
                if (sym == 16) { if (!i) return -1; v = l[i - 1]; rep = 3 + ng_bits(s, 2); }
                else if (sym == 17) rep = 3 + ng_bits(s, 3);
                else rep = 11 + ng_bits(s, 7);
                if (i + rep > nl + nd) return -1;
                while (rep--) l[i++] = (uint8_t)v;
            }
            if (!l[256] || ng_build(&lc, l, nl) || ng_build(&dc, l + nl, nd)) return -1;
            if (ng_codes(s, &lc, &dc)) return -1;
        } else return -1;
    }
    return 0;
}
static long ng_gunzip(const uint8_t *in, size_t n, uint8_t *out, size_t cap) {   // the bytes, or -1
    if (n < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8) return -1;
    int fl = in[3]; size_t i = 10;
    if (fl & 4) { if (i + 2 > n) return -1; i += 2 + (size_t)(in[i] | in[i + 1] << 8); }
    if (fl & 8) { while (i < n && in[i]) i++; i++; }
    if (fl & 16) { while (i < n && in[i]) i++; i++; }
    if (fl & 2) i += 2;
    if (i >= n) return -1;
    ng_inf s = { in + i, in + n, out, 0, cap, 0, 0, 0 };
    if (ng_inflate(&s)) return -1;
    return (long)s.on;
}

// ---- HTTP to FGNG's page on this console (loopback) ----
// One request, the connection closed after it. The answer's body goes to body (NUL-terminated), gunzipped when the
// answer says gzip (unz: a buffer for that, unzcap its size). Returns the HTTP status, or -1 (no answer, too big).
static int ng_http(int port, const char *method, const char *path, char *buf, size_t cap, char **body, size_t *blen,
                   uint8_t *unz, size_t unzcap) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct timeval tv = { 0, 600000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(0x7F000001);
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) { close(fd); return -1; }
    char req[512];
    int rn = snprintf(req, sizeof req, "%s %s HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept-Encoding: gzip\r\nConnection: close\r\n%s\r\n",
                      method, path, strcmp(method, "POST") ? "" : "Content-Length: 0\r\n");
    if (rn <= 0 || (size_t)rn >= sizeof req || send(fd, req, (size_t)rn, 0) != rn) { close(fd); return -1; }
    size_t got = 0;
    for (;;) {
        if (got + 1 >= cap) { close(fd); return -1; }
        ssize_t k = recv(fd, buf + got, cap - 1 - got, 0);
        if (k <= 0) break;
        got += (size_t)k;
    }
    close(fd);
    buf[got] = 0;
    char *he = strstr(buf, "\r\n\r\n");
    int st = 0;
    if (!he || sscanf(buf, "HTTP/1.%*d %d", &st) != 1) return -1;
    *he = 0; char *b = he + 4; size_t bl = got - (size_t)(b - buf);
    const char *cl = strstr(buf, "Content-Length:"); if (!cl) cl = strstr(buf, "content-length:");
    if (cl) { size_t want = (size_t)atol(cl + 15); if (want < bl) bl = want; if (want > bl) return -1; }   // (cut short)
    if (strstr(buf, "gzip")) {   // (Content-Encoding: gzip, any case of the name)
        if (!unz || unzcap < 2) return -1;
        long u = ng_gunzip((const uint8_t *)b, bl, unz, unzcap - 1);
        if (u < 0) return -1;
        unz[u] = 0; *body = (char *)unz; *blen = (size_t)u;
    } else { b[bl] = 0; *body = b; *blen = bl; }
    return st;
}

// ---- a little JSON: just enough for T and the state ----
static const char *ng_ws(const char *p) { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++; return p; }
static const char *ng_str(const char *p, char *o, size_t n) {   // p at '"': the string into o (UTF-8 kept), past it
    size_t k = 0;
    if (*p != '"') return NULL;
    for (p++; *p && *p != '"'; p++) {
        unsigned c = (unsigned char)*p;
        if (c == '\\') {
            p++;
            if (*p == 'u') {
                unsigned u = 0;
                for (int i = 1; i <= 4; i++) { char h = p[i]; u = u * 16 + (unsigned)(h >= 'a' ? h - 'a' + 10 : h >= 'A' ? h - 'A' + 10 : h - '0'); if (!h) return NULL; }
                p += 4;
                char e[3]; int m = 0;
                if (u < 0x80) e[m++] = (char)u;
                else if (u < 0x800) { e[m++] = (char)(0xC0 | u >> 6); e[m++] = (char)(0x80 | (u & 63)); }
                else { e[m++] = (char)(0xE0 | u >> 12); e[m++] = (char)(0x80 | ((u >> 6) & 63)); e[m++] = (char)(0x80 | (u & 63)); }
                for (int i = 0; i < m; i++) if (o && k + 1 < n) o[k++] = e[i];
                continue;
            }
            c = *p == 'n' ? ' ' : *p == 't' ? ' ' : (unsigned char)*p;   // (\n: one line on the phone)
            if (!*p) return NULL;
        }
        if (o && k + 1 < n) o[k++] = (char)c;
    }
    if (o && n) o[k] = 0;
    return *p == '"' ? p + 1 : NULL;
}
static const char *ng_skip(const char *p) {   // past any value
    p = ng_ws(p);
    if (*p == '"') return ng_str(p, NULL, 0);
    if (*p == '{' || *p == '[') {
        int d = 0;
        for (; *p; p++) {
            if (*p == '"') { p = ng_str(p, NULL, 0); if (!p) return NULL; p--; continue; }
            if (*p == '{' || *p == '[') d++;
            else if ((*p == '}' || *p == ']') && --d == 0) return p + 1;
        }
        return NULL;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') p++;
    return p;
}
// Walk an object: for each member, cb(key, value pointer, ctx); returns the pointer past the object, NULL if broken
typedef void (*ng_member_fn)(const char *key, const char *val, void *ctx);
static const char *ng_object(const char *p, ng_member_fn cb, void *ctx) {
    p = ng_ws(p); if (*p != '{') return NULL;
    p = ng_ws(p + 1);
    if (*p == '}') return p + 1;
    for (;;) {
        char key[48];
        p = ng_str(ng_ws(p), key, sizeof key); if (!p) return NULL;
        p = ng_ws(p); if (*p != ':') return NULL;
        const char *v = ng_ws(p + 1);
        cb(key, v, ctx);
        p = ng_skip(v); if (!p) return NULL;
        p = ng_ws(p);
        if (*p == ',') { p++; continue; }
        return *p == '}' ? p + 1 : NULL;
    }
}
// Walk an array: cb(index, element pointer, ctx) for each
typedef void (*ng_elem_fn)(int i, const char *val, void *ctx);
static const char *ng_array(const char *p, ng_elem_fn cb, void *ctx) {
    p = ng_ws(p); if (*p != '[') return NULL;
    p = ng_ws(p + 1);
    if (*p == ']') return p + 1;
    for (int i = 0;; i++) {
        const char *v = ng_ws(p);
        cb(i, v, ctx);
        p = ng_skip(v); if (!p) return NULL;
        p = ng_ws(p);
        if (*p == ',') { p++; continue; }
        return *p == ']' ? p + 1 : NULL;
    }
}
static double ng_num(const char *p) { return strtod(p, NULL); }

// ---- FGNG's settings: the table (from the page) and their values (from the state) ----
#define NG_MAXR 128     // settings with a row (T.rows); FGNG 1.0.0-beta7 has 48
#define NG_MAXS 24      // sections
#define NG_MAXO 12      // options of a row
struct ng_opt { int v; char label[28]; };
struct ng_row {
    char name[32], label[40], text[220];
    int start, nopt, min, max, sw, sec, val, pre, has;   // sw: min / max from T.switches; has: a value from the state
    struct ng_opt opt[NG_MAXO];
};
struct ng_sec { char id[20], title[40]; int n; short row[32]; char names[32][32]; };
struct ng_table { struct ng_row r[NG_MAXR]; int nr; struct ng_sec s[NG_MAXS]; int ns; };
struct ng_state { char version[32], build[16], game[24]; double fps[2]; int auth; char error[120]; };

static int ng_find(const struct ng_table *t, const char *name) { for (int i = 0; i < t->nr; i++) if (!strcmp(t->r[i].name, name)) return i; return -1; }

static void ng_opt_el(int i, const char *v, void *ctx) {   // [value, "label"]
    struct ng_row *r = ctx; if (r->nopt >= NG_MAXO || *v != '[') return;
    const char *p = ng_ws(v + 1); int val = (int)ng_num(p);
    p = ng_skip(p); if (!p) return; p = ng_ws(p); if (*p != ',') return;
    struct ng_opt *o = &r->opt[r->nopt];
    if (!ng_str(ng_ws(p + 1), o->label, sizeof o->label)) return;
    o->v = val; r->nopt++; (void)i;
}
static void ng_rowm(const char *k, const char *v, void *ctx) {
    struct ng_row *r = ctx;
    if (!strcmp(k, "label")) ng_str(v, r->label, sizeof r->label);
    else if (!strcmp(k, "text")) ng_str(v, r->text, sizeof r->text);
    else if (!strcmp(k, "start")) r->start = *v == 't' || (int)ng_num(v) != 0;
    else if (!strcmp(k, "options")) ng_array(v, ng_opt_el, r);
}
static void ng_rows_m(const char *k, const char *v, void *ctx) {   // T.rows: name -> {label, text, start, options}
    struct ng_table *t = ctx; if (t->nr >= NG_MAXR) return;
    struct ng_row *r = &t->r[t->nr]; memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", k); r->sec = -1; r->max = 1;
    if (ng_object(v, ng_rowm, r)) t->nr++;
}
struct ng_secx { struct ng_sec *s; };
static void ng_secrow(int i, const char *v, void *ctx) { struct ng_sec *s = ctx; if (s->n < 32 && ng_str(v, s->names[s->n], sizeof s->names[0])) s->n++; (void)i; }
static void ng_secm(const char *k, const char *v, void *ctx) {
    struct ng_sec *s = ctx;
    if (!strcmp(k, "id")) ng_str(v, s->id, sizeof s->id);
    else if (!strcmp(k, "title")) ng_str(v, s->title, sizeof s->title);
    else if (!strcmp(k, "rows")) ng_array(v, ng_secrow, s);
}
static void ng_sec_el(int i, const char *v, void *ctx) {
    struct ng_table *t = ctx; if (t->ns >= NG_MAXS) return;
    struct ng_sec *s = &t->s[t->ns]; memset(s, 0, sizeof *s);
    if (ng_object(v, ng_secm, s)) t->ns++; (void)i;
}
struct ng_swx { char name[32]; int min, max, hmin, hmax; };
static void ng_swm(const char *k, const char *v, void *ctx) {
    struct ng_swx *x = ctx;
    if (!strcmp(k, "name")) ng_str(v, x->name, sizeof x->name);
    else if (!strcmp(k, "min")) { x->min = (int)ng_num(v); x->hmin = 1; }
    else if (!strcmp(k, "max")) { x->max = (int)ng_num(v); x->hmax = 1; }
}
static void ng_sw_el(int i, const char *v, void *ctx) {
    struct ng_table *t = ctx; struct ng_swx x; memset(&x, 0, sizeof x);
    if (!ng_object(v, ng_swm, &x) || !x.hmin || !x.hmax) return;
    int k = ng_find(t, x.name); if (k < 0) return;
    t->r[k].min = x.min; t->r[k].max = x.max; t->r[k].sw = 1; (void)i;
}
struct ng_tx { struct ng_table *t; const char *sections, *switches; };
static void ng_tm(const char *k, const char *v, void *ctx) {
    struct ng_tx *x = ctx;
    if (!strcmp(k, "rows")) ng_object(v, ng_rows_m, x->t);
    else if (!strcmp(k, "sections")) x->sections = v;    // (after the rows: they name them)
    else if (!strcmp(k, "switches")) x->switches = v;
}
// the table from the page's HTML: 0 ok (t->nr rows), -1 no table in it
static int ng_table_parse(const char *html, struct ng_table *t) {
    memset(t, 0, sizeof *t);
    const char *p = strstr(html, "const T = ");
    if (!p) return -1;
    struct ng_tx x = { t, NULL, NULL };
    if (!ng_object(p + 10, ng_tm, &x) || !t->nr) return -1;
    if (x.sections) ng_array(x.sections, ng_sec_el, t);
    if (x.switches) ng_array(x.switches, ng_sw_el, t);
    for (int i = 0; i < t->ns; i++) {
        struct ng_sec *s = &t->s[i];
        for (int j = 0; j < s->n; j++) { int k = ng_find(t, s->names[j]); s->row[j] = (short)k; if (k >= 0 && t->r[k].sec < 0) t->r[k].sec = i; }
    }
    for (int i = 0; i < t->nr; i++) {   // a row without a switch entry: its options give the range
        struct ng_row *r = &t->r[i];
        if (!r->sw && r->nopt) { r->min = r->opt[0].v; r->max = r->opt[0].v; for (int j = 1; j < r->nopt; j++) { if (r->opt[j].v < r->min) r->min = r->opt[j].v; if (r->opt[j].v > r->max) r->max = r->opt[j].v; } }
    }
    return 0;
}
struct ng_sx { struct ng_table *t; struct ng_state *st; };
static void ng_fps_el(int i, const char *v, void *ctx) { struct ng_state *st = ctx; if (i < 2) st->fps[i] = ng_num(v); }
static void ng_val_m(const char *k, const char *v, void *ctx) {   // s: name -> [value, preset]
    struct ng_table *t = ctx; int i = ng_find(t, k);
    if (i < 0 || *v != '[') return;
    const char *p = ng_ws(v + 1); t->r[i].val = (int)ng_num(p); t->r[i].has = 1;
    p = ng_skip(p); if (p && *(p = ng_ws(p)) == ',') t->r[i].pre = (int)ng_num(ng_ws(p + 1)) != 0;
}
static void ng_state_m(const char *k, const char *v, void *ctx) {
    struct ng_sx *x = ctx;
    if (!strcmp(k, "version")) ng_str(v, x->st->version, sizeof x->st->version);
    else if (!strcmp(k, "build")) ng_str(v, x->st->build, sizeof x->st->build);
    else if (!strcmp(k, "game")) ng_str(v, x->st->game, sizeof x->st->game);
    else if (!strcmp(k, "fps")) ng_array(v, ng_fps_el, x->st);
    else if (!strcmp(k, "auth")) x->st->auth = (int)ng_num(v);
    else if (!strcmp(k, "error")) ng_str(v, x->st->error, sizeof x->st->error);
    else if (!strcmp(k, "s")) ng_object(v, ng_val_m, x->t);
}
// the state (or an error answer) into st and the rows' values: 0 ok
static int ng_state_parse(const char *json, struct ng_table *t, struct ng_state *st) {
    memset(st, 0, sizeof *st);
    struct ng_sx x = { t, st };
    return ng_object(json, ng_state_m, &x) ? 0 : -1;
}
// web.txt: the port and the key
static int ng_webtxt(const char *text, int *port, char key[16]) {
    const char *u = strstr(text, "http://");
    if (!u) return -1;
    const char *c = strchr(u + 7, ':'), *k = strstr(u, "?k=");
    if (!c || !k) return -1;
    *port = atoi(c + 1);
    size_t n = strspn(k + 3, "0123456789");
    if (!n || n >= 16 || *port <= 0 || *port > 65535) return -1;
    memcpy(key, k + 3, n); key[n] = 0;
    return 0;
}
