#pragma once
#include "phone.h"
#include <string.h>

// Pair with phonekit.portrait. Input is two consecutive 256x256 BC7 pictures.
// Each 4 KiB block is a 64px tile. The bottom uses four 128px slots because
// the shared picture pool only has one unreserved 256px slot.
static inline int phone_portrait(int top, int first, const unsigned char *frame) {
    if (phone_picture(top, frame, 65536)) return -1;
    unsigned char quadrant[16384];
    for (int i = 0; i < 4; ++i) {
        if (frame) {
            const unsigned char *src = frame + 65536 + (i / 2 * 8 + i % 2 * 2) * 4096;
            memcpy(quadrant, src, 8192);
            memcpy(quadrant + 8192, src + 16384, 8192);
        }
        if (phone_picture(first + i, frame ? quadrant : NULL, sizeof quadrant)) return -1;
    }
    return 0;
}
