// fb_emoji.h - emoji as a picture, for an app that wants them seen (sdk/emoji.mk; opt-in: about 940 KB of pictures).
// The game's fonts have none, so the client takes them out of text (runtime/emoji_text.h); fb_emoji_split hands the
// app their keys, and this draws them, side by side, into a 128 x 128 BC7 picture for phone_picture: beside a name,
// as a list row's icon, or as a picture of its own. From FruitDabs, where it was first used in game.
//
//   uint32_t keys[4]; char text[128];
//   int k = fb_emoji_split(name, text, sizeof text, keys, 4);
//   phone_text(2, text);
//   if (k) { static uint8_t pic[FB_EMOJI_PIC_BYTES]; fb_emoji_picture(keys, k, k, pic); phone_picture(PIC_X, pic, sizeof pic); }
#pragma once
#include <stdint.h>
#include "emoji_text.h"

#define FB_EMOJI_PIC        128                                  // the picture's side, in pixels
#define FB_EMOJI_PIC_BYTES  (FB_EMOJI_PIC * FB_EMOJI_PIC)        // its BC7 bytes (16 per 4 x 4 block)

// 1 if this build has a picture for the key (Noto Color Emoji's set when it was built)
int fb_emoji_known(uint32_t key);
// k emoji (keys from fb_emoji_split) from the left, each one slots-th of the picture's width (the layout shows it slots
// times as wide as it is high, so each comes out square), on transparency; one it has no picture for stays empty.
// out: FB_EMOJI_PIC_BYTES, in the tiled order phone_picture takes.
void fb_emoji_picture(const uint32_t *keys, int k, int slots, uint8_t *out);
// k emoji drawn over rgba (w x h pixels with alpha, row by row), each size x size, side by side from (x, y): for an
// app's own picture (a cover, a backdrop). Outside the picture is left out; one it has no picture for stays empty
void fb_emoji_rgba(const uint32_t *keys, int k, uint8_t *rgba, int w, int h, int x, int y, int size);
// rgba: FB_EMOJI_PIC x FB_EMOJI_PIC pixels with alpha -> BC7 for phone_picture (a clear pixel takes its block's
// colour, so edges don't go dark). For an app that draws more round its emoji
void fb_bc7_rgba(const uint8_t *rgba, uint8_t *out);
