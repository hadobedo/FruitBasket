#include "phone.h"
#include "app_gen.h"
#include "samples.h"

static int selected_sample;
static int sent_sample = -1;

void app_init(void) {
    phone_text(TXT_SAMPLE, "Sample A");
}

void app_tick(double now) {
    (void)now;
    if (!phone_live_picture_visible()) {
        sent_sample = -1;
        return;
    }

    uint16_t held, pressed;
    if (phone_pad_state(&held, &pressed)) {
        if (pressed & PHONE_PAD_LEFT) selected_sample = 0;
        else if (pressed & PHONE_PAD_RIGHT) selected_sample = 1;
    }

    if (selected_sample != sent_sample &&
        phone_picture(PIC_CHAT, samples[selected_sample], sizeof samples[0]) == 0) {
        sent_sample = selected_sample;
        phone_log("Chat sample %c queued", selected_sample ? 'B' : 'A');
        phone_text(TXT_SAMPLE, selected_sample == 0 ? "Sample A" : "Sample B");
    }
}

void app_event(int ev) {
    if (ev == EV_SMALL || ev == EV_LARGE) {
        selected_sample = ev == EV_LARGE;
        phone_page(1);
    } else if (ev == EV_BACK) {
        phone_page(0);
        sent_sample = -1;
    }
    if (ev == PHONE_EV_HIDDEN || ev == PHONE_EV_GAME) sent_sample = -1;
}
