// fb_emoji.c - see fb_emoji.h. The BC7 encoder and the drawing are FruitDabs's (hero.c, emoji.c).
#include <math.h>
#include <string.h>
#include "fb_emoji.h"
#include "fb_emoji_data.h"   // the app's build/ (sdk/emoji.mk): EMOJI_KEY (sorted), EMOJI_DATA (16-colour RGBA palette, 4 bits a pixel)

static int find(uint32_t key) {
    int lo = 0, hi = EMOJI_COUNT - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (EMOJI_KEY[m] == key) return m;
        if (EMOJI_KEY[m] < key) lo = m + 1; else hi = m - 1;
    }
    return -1;
}
int fb_emoji_known(uint32_t key) { return find(key) >= 0; }

// ---- BC7, mode 6: one pair of RGBA endpoints (7 bits a channel and a shared low bit each) and 16 indices of 4 bits.
// The endpoints are the corners of the block's box of colours, paired by how each channel runs with the widest one;
// each pixel takes the nearest of the 16 steps between them. Blocks go in the texture's tiled order (layout's
// picture.tile_order: 16 x 16-block tiles, the address bits y0 y1 x0 x1 y2 x2 y3 x3).
static uint32_t tile_addr(uint32_t x, uint32_t y, uint32_t bw) {
    static const uint8_t from[8] = { 0, 1, 0, 1, 2, 2, 3, 3 }, is_x[8] = { 0, 0, 1, 1, 0, 1, 0, 1 };
    uint32_t m = 0;
    for (int b = 0; b < 8; b++) m |= ((is_x[b] ? x : y) >> from[b] & 1) << b;
    return ((y >> 4) * (bw >> 4) + (x >> 4)) << 8 | m;
}
static void bc7_block(int px[16][4], uint8_t *blk) {
    int lo[4], hi[4], wide = 0;
    for (int k = 0; k < 4; k++) {
        lo[k] = hi[k] = px[0][k];
        for (int i = 1; i < 16; i++) { if (px[i][k] < lo[k]) lo[k] = px[i][k]; if (px[i][k] > hi[k]) hi[k] = px[i][k]; }
        if (hi[k] - lo[k] > hi[wide] - lo[wide]) wide = k;
    }
    for (int k = 0; k < 4; k++) {                                // a channel that falls where the widest rises: swap its ends
        if (k == wide) continue;
        long cov = 0, mk = lo[k] + hi[k], mw = lo[wide] + hi[wide];
        for (int i = 0; i < 16; i++) cov += (2 * px[i][k] - mk) * (2 * px[i][wide] - mw);
        if (cov < 0) { int s = lo[k]; lo[k] = hi[k]; hi[k] = s; }
    }
    // the low bit of an endpoint is one bit for all four channels: alpha's, so that 0 and 255 come out exact
    int p0 = lo[3] & 1, p1 = hi[3] & 1, e0[4], e1[4], idx[16];
    long den = 0;
    for (int k = 0; k < 4; k++) { e0[k] = (lo[k] & ~1) | p0; e1[k] = (hi[k] & ~1) | p1; den += (long)(e1[k] - e0[k]) * (e1[k] - e0[k]); }
    for (int i = 0; i < 16; i++) {
        long dot = 0;
        for (int k = 0; k < 4; k++) dot += (long)(px[i][k] - e0[k]) * (e1[k] - e0[k]);
        long q = den ? (15 * dot + den / 2) / den : 0;
        idx[i] = q < 0 ? 0 : q > 15 ? 15 : (int)q;
    }
    if (idx[0] > 7) {                                             // the first index has 3 bits: turn the block round
        for (int k = 0; k < 4; k++) { int s = e0[k]; e0[k] = e1[k]; e1[k] = s; }
        int s = p0; p0 = p1; p1 = s;
        for (int i = 0; i < 16; i++) idx[i] = 15 - idx[i];
    }
    uint64_t a = 1u << 6, b = (uint64_t)p1 | (uint64_t)idx[0] << 1;
    for (int k = 0; k < 4; k++) a |= (uint64_t)(e0[k] >> 1) << (7 + 14 * k) | (uint64_t)(e1[k] >> 1) << (14 + 14 * k);
    a |= (uint64_t)p0 << 63;
    for (int i = 1; i < 16; i++) b |= (uint64_t)idx[i] << (4 * i);
    memcpy(blk, &a, 8); memcpy(blk + 8, &b, 8);
}
void fb_bc7_rgba(const uint8_t *rgba, uint8_t *out) {
    enum { N = FB_EMOJI_PIC };
    for (int by = 0; by < N / 4; by++)
        for (int bx = 0; bx < N / 4; bx++) {
            int px[16][4], sum[3] = { 0, 0, 0 }, cover = 0;
            for (int i = 0; i < 16; i++) {
                const uint8_t *p = rgba + ((by * 4 + i / 4) * N + bx * 4 + i % 4) * 4;
                for (int k = 0; k < 4; k++) px[i][k] = p[k];
                for (int k = 0; k < 3; k++) sum[k] += p[k] * p[3];
                cover += p[3];
            }
            if (cover) for (int i = 0; i < 16; i++) if (!px[i][3]) for (int k = 0; k < 3; k++) px[i][k] = sum[k] / cover;
            bc7_block(px, out + 16 * tile_addr((uint32_t)bx, (uint32_t)by, N / 4));
        }
}

// one emoji over rgba (w x h), its box x0..x0+sw wide and y0..y0+sh high (bilinear from EMOJI_PX square; alpha over)
static void draw_one(int id, uint8_t *rgba, int w, int h, float x0, float y0, float sw, float sh) {
    static float src[EMOJI_PX * EMOJI_PX][4];                     // colour times alpha (one caller at a time)
    const uint8_t *e = EMOJI_DATA[id], *px = e + 64;
    for (int j = 0; j < EMOJI_PX * EMOJI_PX; j++) {
        const uint8_t *c = e + 4 * ((px[j / 2] >> (j & 1 ? 4 : 0)) & 15); float a = c[3] / 255.0f;
        src[j][0] = c[0] * a; src[j][1] = c[1] * a; src[j][2] = c[2] * a; src[j][3] = a;
    }
    int xa = (int)floorf(x0), xb = (int)ceilf(x0 + sw), ya = (int)floorf(y0), yb = (int)ceilf(y0 + sh);
    if (xa < 0) xa = 0;
    if (ya < 0) ya = 0;
    if (xb > w) xb = w;
    if (yb > h) yb = h;
    for (int y = ya; y < yb; y++)
        for (int x = xa; x < xb; x++) {
            float u = (x + 0.5f - x0) / sw * EMOJI_PX - 0.5f, v = (y + 0.5f - y0) / sh * EMOJI_PX - 0.5f;
            int ux = (int)floorf(u), vy = (int)floorf(v); float fu = u - ux, fv = v - vy, acc[4] = { 0, 0, 0, 0 };
            for (int d = 0; d < 4; d++) {
                int sx = ux + (d & 1), sy = vy + (d >> 1);
                if (sx < 0 || sy < 0 || sx >= EMOJI_PX || sy >= EMOJI_PX) continue;
                float wt = (d & 1 ? fu : 1 - fu) * (d >> 1 ? fv : 1 - fv);
                for (int c = 0; c < 4; c++) acc[c] += src[sy * EMOJI_PX + sx][c] * wt;
            }
            if (acc[3] < 0.004f) continue;
            uint8_t *o = rgba + ((size_t)y * w + x) * 4;
            float ba = o[3] / 255.0f, oa = acc[3] + ba * (1 - acc[3]);
            for (int c = 0; c < 3; c++) {
                float t = (acc[c] + o[c] * ba * (1 - acc[3])) / oa + 0.5f;
                o[c] = (uint8_t)(t > 255 ? 255 : t);
            }
            o[3] = (uint8_t)(oa * 255 + 0.5f);
        }
}
void fb_emoji_rgba(const uint32_t *keys, int k, uint8_t *rgba, int w, int h, int x, int y, int size) {
    for (int i = 0; i < k; i++) { int id = find(keys[i]); if (id >= 0) draw_one(id, rgba, w, h, (float)(x + i * size), (float)y, (float)size, (float)size); }
}
void fb_emoji_picture(const uint32_t *keys, int k, int slots, uint8_t *out) {
    enum { N = FB_EMOJI_PIC };
    static uint8_t rgba[N * N * 4];                               // (one caller at a time: the app's main loop)
    memset(rgba, 0, sizeof rgba);
    if (slots < 1) slots = 1;
    if (k > slots) k = slots;
    const float w = (float)N / (float)slots;                      // (shown slots times as wide: each comes out square)
    for (int i = 0; i < k; i++) { int id = find(keys[i]); if (id >= 0) draw_one(id, rgba, N, N, i * w, 0, w, (float)N); }
    fb_bc7_rgba(rgba, out);
}
