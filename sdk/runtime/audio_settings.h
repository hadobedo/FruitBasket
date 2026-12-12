// Shared by FruitBasket and phoned. A missing file means no background grants.
#pragma once
#include <stdio.h>
#include <string.h>
#include "audio_proto.h"

#define AUDIO_SETTINGS FB_ROOT "/audio.settings"
#define AUDIO_GRANTS 64
struct audio_settings {
    uint8_t version, enabled, when, volume;
    uint16_t tv_ms, pad_ms;
    char allowed[AUDIO_GRANTS][24];
};

static inline struct audio_settings audio_load(void) {
    struct audio_settings p;
    FILE *f = fopen(AUDIO_SETTINGS, "rb");
    if (f) {
        int ok = fread(&p, sizeof p, 1, f) == 1;
        fclose(f);
        if (ok && p.version == 1 && p.enabled <= 1 && p.when <= 2 &&
            p.volume <= 100 && p.tv_ms <= 500 && p.pad_ms <= 500) return p;
    }
    return (struct audio_settings){ .version = 1, .enabled = 1, .volume = 70 };
}

static inline int audio_find(const struct audio_settings *p, const char *slug) {
    for (int i = 0; i < AUDIO_GRANTS; i++)
        if (!strncmp(p->allowed[i], slug, sizeof p->allowed[i])) return i;
    return -1;
}

static inline struct audio_state audio_policy(const struct audio_settings *p) {
    return (struct audio_state){ .volume = p->enabled ? p->volume : 0,
        .when = p->when, .tv_ms = p->tv_ms, .pad_ms = p->pad_ms };
}
