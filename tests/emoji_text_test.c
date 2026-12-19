// emoji_text.h: emoji out of text for the game, the rest kept as it is. Built by emoji_text_test.py.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "emoji_text.h"
static void t(const char *in, const char *want, int nk, const uint32_t *wk) {
    char o[256]; uint32_t k[8] = { 0 };
    int n = fb_emoji_split(in, o, sizeof o, k, 8);
    if (strcmp(o, want) || n != nk || (nk && memcmp(k, wk, nk * sizeof *k))) {
        printf("\"%s\" -> \"%s\" (%d keys), want \"%s\" (%d)\n", in, o, n, want, nk); fflush(stdout); assert(0);
    }
    assert(fb_emoji_any(in) == (strcmp(in, want) != 0 || nk > 0));
}
int main(void) {
    t("Plain text", "Plain text", 0, NULL);
    t("  two  spaces ~n~ kept ", "  two  spaces ~n~ kept ", 0, NULL);                       // the app's own spacing
    t("Caf\xc3\xa9 \xe2\x80\x94 \xe6\x9d\xb1\xe4\xba\xac \xe2\x98\x85", "Caf\xc3\xa9 \xe2\x80\x94 \xe6\x9d\xb1\xe4\xba\xac \xe2\x98\x85", 0, NULL);   // accents, a dash, CJK, a star
    t("Song\xe2\x84\xa2 \xc2\xa9 2024", "Song\xe2\x84\xa2 \xc2\xa9 2024", 0, NULL);          // (TM) and (c) as text
    t("Chill \xf0\x9f\x94\xa5 Mix", "Chill Mix", 1, (uint32_t[]){ 0x1F525 });              // fire
    t("\xf0\x9f\x94\xa5 Hot", "Hot", 1, (uint32_t[]){ 0x1F525 });
    t("Hot \xf0\x9f\x94\xa5", "Hot", 1, (uint32_t[]){ 0x1F525 });
    t("Love \xe2\x9d\xa4\xef\xb8\x8f you", "Love you", 1, (uint32_t[]){ 0x2764 });         // heart + FE0F
    t("\xe2\x9a\xa1" "Fast", "Fast", 1, (uint32_t[]){ 0x26A1 });                              // a BMP emoji on its own
    t("\xf0\x9f\x87\xba\xf0\x9f\x87\xb8 radio", "radio", 1, (uint32_t[]){ FB_EMOJI_FLAG | (20 * 26 + 18) });   // US flag
    t("Fam \xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7 x", "Fam x", 1, (uint32_t[]){ 0x1F468 });   // ZWJ family: one
    t("Wave \xf0\x9f\x91\x8b\xf0\x9f\x8f\xbd!", "Wave !", 1, (uint32_t[]){ 0x1F44B });     // skin tone (its space is the text's)
    t("Track 1\xef\xb8\x8f\xe2\x83\xa3", "Track 1", 0, NULL);                              // keycap: the digit stays
    t("\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80", "", 3, (uint32_t[]){ 0x1F600, 0x1F600, 0x1F600 });
    // cut at a character, never in one
    char o[6]; fb_emoji_strip("ab\xc3\xa9\xc3\xa9\xc3\xa9", o, sizeof o); assert(!strcmp(o, "ab\xc3\xa9"));
    // a small out still gets every key
    char sm[4]; uint32_t ks[4]; int nk = fb_emoji_split("Hot \xf0\x9f\x94\xa5 Mix \xf0\x9f\x8e\xb6", sm, sizeof sm, ks, 4);
    assert(nk == 2 && ks[1] == 0x1F3B6 && !strcmp(sm, "Hot"));
    assert(!fb_emoji_any(NULL));
    puts("emoji text: passed");
    return 0;
}
