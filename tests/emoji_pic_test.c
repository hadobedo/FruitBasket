// sdk/emoji/fb_emoji.c: a known emoji draws, an unknown one leaves its place clear. Built by emoji_pic_test.py with a
// fb_emoji_data.h made by sdk/emoji/emoji.py.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fb_emoji.h"
static int clear_block(const uint8_t *b) {   // mode 6 with both alpha endpoints 0
    uint64_t a; memcpy(&a, b, 8);
    return (a & 0x7f) == 0x40 && ((a >> 49) & 0x7f) == 0 && ((a >> 56) & 0x7f) == 0;
}
int main(void) {
    static uint8_t pic[FB_EMOJI_PIC_BYTES];
    uint32_t keys[4]; char text[64];
    int k = fb_emoji_split("Hot \xf0\x9f\x94\xa5 \xf0\x9f\x87\xba\xf0\x9f\x87\xb8 mix", text, sizeof text, keys, 4);
    assert(k == 2 && !strcmp(text, "Hot mix"));
    assert(fb_emoji_known(keys[0]) && fb_emoji_known(keys[1]) && fb_emoji_known(0x2764) && !fb_emoji_known(0x41));
    fb_emoji_picture(keys, k, 2, pic);
    int clear = 0; for (int i = 0; i < FB_EMOJI_PIC_BYTES / 16; i++) clear += clear_block(pic + 16 * i);
    assert(clear > 0 && clear < FB_EMOJI_PIC_BYTES / 16);                       // something drawn, not everywhere
    uint32_t none = 0x41; fb_emoji_picture(&none, 1, 1, pic);
    for (int i = 0; i < FB_EMOJI_PIC_BYTES / 16; i++) assert(clear_block(pic + 16 * i));   // no picture: all clear
    // drawn over a picture of the app's: opaque stays opaque, the rest untouched, nothing past the edge
    static uint8_t rgba[64 * 48 * 4];
    for (int i = 0; i < 64 * 48; i++) { rgba[i * 4] = 10; rgba[i * 4 + 1] = 20; rgba[i * 4 + 2] = 30; rgba[i * 4 + 3] = 255; }
    fb_emoji_rgba(keys, 2, rgba, 64, 48, 40, 8, 32);   // the second one mostly off the right edge
    int changed = 0;
    for (int i = 0; i < 64 * 48; i++) { assert(rgba[i * 4 + 3] == 255); changed += rgba[i * 4] != 10; if (i % 64 < 40 || i / 64 < 8 || i / 64 >= 40) assert(rgba[i * 4] == 10); }
    assert(changed > 100);
    printf("emoji pictures: passed (%d of %d blocks clear beside two emoji)\n", clear, FB_EMOJI_PIC_BYTES / 16);
    return 0;
}
