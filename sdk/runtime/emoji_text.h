// emoji_text.h - emoji out of text bound for the game. None of GTA VI's fonts has emoji (all 26 draw them as boxes,
// checked in game with FruitDabs 2.0), so the client takes them out of every text, list row, toast and wheel label it
// sends: phone_text, phone_list_row, phone_toast / phone_help_text and fb_station_*. An app that wants them seen draws
// them itself as a picture (sdk/emoji/fb_emoji.h) from the keys fb_emoji_split returns.
//
// Taken out: every character from U+1F000 up (pictographs, flags, skin tones), the BMP characters that are emoji on
// their own (emoji_bmp.h), one that U+FE0F turns into an emoji (U+2764 U+FE0F) unless it is below U+2000 (a keycap's
// digit, (c), (R): kept as text), and what only shapes an emoji (U+FE0E/F, U+200D, U+20E3, tags). A space an emoji
// leaves doubled (or at an end) goes with it; other spacing is the app's. Anything else (accents, CJK, dashes) stays.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "emoji_bmp.h"

#define FB_EMOJI_FLAG 0x80000000u   // a key: a flag, (first letter - A) * 26 + (second - A), the letters regional indicators

static inline uint32_t fb_utf8_next(const char **s) {   // one code point (a broken byte: itself), *s moved past it
    const uint8_t *p = (const uint8_t *)*s; uint32_t c = p[0];
    int n = c < 0xC0 ? 0 : c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1, i = 1;
    if (n) c &= 0x3Fu >> n;
    for (; i <= n; i++) { if ((p[i] & 0xC0) != 0x80) break; c = c << 6 | (p[i] & 0x3F); }
    *s += i;
    return c;
}
static inline int fb_emoji_bmp(uint32_t c) {
    int lo = 0, hi = FB_EMOJI_BMP_N - 1;
    while (lo <= hi) { int m = (lo + hi) / 2; if (FB_EMOJI_BMP[m] == c) return 1; if (FB_EMOJI_BMP[m] < c) lo = m + 1; else hi = m - 1; }
    return 0;
}

// text -> out (cap bytes with the NUL; out is not text; cut at a character): text without its emoji. keys: the emoji
// in order, up to max (NULL / 0: not wanted): a code point (an emoji joined to the one before it, a family or a
// profession, counts as that one), or FB_EMOJI_FLAG | n for a flag. Returns how many keys it filled.
static inline int fb_emoji_split(const char *text, char *out, size_t cap, uint32_t *keys, int max) {
    size_t o = 0; int k = 0, joined = 0, gap = 0, full = 0;   // gap: an emoji was just taken out; full: out is
    const char *p = text ? text : "";
    if (!cap) return 0;
    while (*p) {
        const char *q = p; uint32_t c = fb_utf8_next(&p);
        if (c == 0xFE0F || c == 0xFE0E || c == 0x20E3 || (c >= 0xE0020 && c <= 0xE007F)) continue;
        if (c == 0x200D) { joined = 1; continue; }
        if (c >= 0x1F3FB && c <= 0x1F3FF) continue;               // a skin tone: part of the one before
        uint32_t key = 0; int emoji = 0;
        if (c >= 0x1F1E6 && c <= 0x1F1FF) {                       // regional indicators: two are a flag
            const char *r = p; uint32_t d = *r ? fb_utf8_next(&r) : 0;
            emoji = 1;
            if (d >= 0x1F1E6 && d <= 0x1F1FF) { key = FB_EMOJI_FLAG | ((c - 0x1F1E6) * 26 + (d - 0x1F1E6)); p = r; }
        } else if (c >= 0x1F000 && c < 0x20000) { emoji = 1; key = c; }
        else if (c >= 0x2000 && c < 0x10000) {
            const char *r = p;
            if (fb_emoji_bmp(c) || (*r && fb_utf8_next(&r) == 0xFE0F)) { emoji = 1; key = c; }
        }
        if (emoji) {
            if (key && !joined && keys && k < max) keys[k++] = key;
            joined = 0; gap = 1;
            continue;
        }
        joined = 0;
        if (c == ' ' && gap && (o == 0 || out[o - 1] == ' ')) continue;   // "a X b" -> "a b", "X a" -> "a"
        gap = 0;
        size_t n = (size_t)(p - q);
        if (full || o + n >= cap) { full = 1; continue; }            // (the keys go on past it)
        memcpy(out + o, q, n); o += n;
    }
    if (gap && !full && o > 0 && out[o - 1] == ' ') o--;                          // "a X" -> "a"
    out[o] = 0;
    return k;
}
// text without its emoji (out is not text). Returns out.
static inline char *fb_emoji_strip(const char *text, char *out, size_t cap) { fb_emoji_split(text, out, cap, NULL, 0); return out; }
// 1 if text may have an emoji in it (0: send it as it is)
static inline int fb_emoji_any(const char *text) {
    for (const char *p = text ? text : ""; *p; ) {
        if ((uint8_t)*p < 0xE2) { p++; continue; }                   // (nothing from U+2000 up starts lower)
        uint32_t c = fb_utf8_next(&p);
        if (c >= 0x1F000 || c == 0xFE0F || c == 0xFE0E || c == 0x200D || c == 0x20E3 || fb_emoji_bmp(c)) return 1;
    }
    return 0;
}
