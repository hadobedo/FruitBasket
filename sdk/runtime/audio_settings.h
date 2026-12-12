// Shared by FruitBasket and phoned. A missing file means no background grants.
#pragma once
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "audio_proto.h"

#define AUDIO_SETTINGS FB_ROOT "/audio.settings"
#define AUDIO_GRANTS 64
struct audio_settings {
    uint8_t version, enabled, when, tv_volume;
    uint16_t tv_ms, pad_ms;
    char allowed[AUDIO_GRANTS][24];
    uint8_t pad_volume;  // v1 ends here, before this field
};

static inline struct audio_settings audio_load(void) {
    const struct audio_settings defaults = { .version = 2, .enabled = 1, .tv_volume = 100,
        .pad_volume = 30, .pad_ms = 220 };
    struct audio_settings p;
    FILE *f = fopen(AUDIO_SETTINGS, "rb");
    if (!f) return defaults;
    size_t n = fread(&p, 1, sizeof p, f);
    fclose(f);
    if (n == offsetof(struct audio_settings, pad_volume) && p.version == 1) {
        p.version = 2;
        p.pad_volume = defaults.pad_volume;
        if (p.when == 2) p.when = 1;
    } else if (n != sizeof p || p.version != 2) return defaults;
    if (p.enabled > 1 || p.when > 1 || p.tv_volume > 100 || p.pad_volume > 100 ||
        p.tv_ms > 500 || p.pad_ms > 500) return defaults;
    return p;
}

static inline int audio_find(const struct audio_settings *p, const char *slug) {
    for (int i = 0; i < AUDIO_GRANTS; i++)
        if (!strncmp(p->allowed[i], slug, sizeof p->allowed[i])) return i;
    return -1;
}

static inline struct audio_state audio_policy(const struct audio_settings *p) {
    return (struct audio_state){ .tv_volume = p->enabled ? p->tv_volume : 0,
        .pad_volume = p->enabled ? p->pad_volume : 0,
        .when = p->when, .tv_ms = p->tv_ms, .pad_ms = p->pad_ms };
}
