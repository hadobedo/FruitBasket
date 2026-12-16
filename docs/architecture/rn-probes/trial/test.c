#include <assert.h>
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"
#include "samples.h"

int main(void) {
    desktop_start();
    const struct desktop_screen *ui = desktop_screen();
    const uint32_t caps = PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE_PAGE;
    desktop_caps(caps);
    desktop_phone(1, 1, 1);
    desktop_event(EV_SMALL);
    desktop_advance(1);
    assert(ui->page == 1);
    assert(!ui->pictures[PIC_CHAT].data);
    desktop_caps(caps | PH_CAP_LIVE_VISIBLE);
    desktop_advance(1);
    assert(ui->pictures[PIC_CHAT].size == 65536);
    assert(!memcmp(ui->pictures[PIC_CHAT].data, samples[0], sizeof samples[0]));
    desktop_event(EV_BACK);
    desktop_caps(caps);
    desktop_advance(1);
    assert(ui->page == 0);
    desktop_event(EV_LARGE);
    desktop_caps(caps | PH_CAP_LIVE_VISIBLE);
    desktop_advance(1);
    assert(!strcmp(ui->texts[TXT_SAMPLE], "Sample B"));
    assert(ui->pictures[PIC_CHAT].size == sizeof samples[1]);
    assert(!memcmp(ui->pictures[PIC_CHAT].data, samples[1], sizeof samples[1]));
    desktop_phone(1, 0, 0);
    assert(phone_picture(PIC_CHAT, NULL, 0) == 0);
    desktop_phone(1, 1, 1);
    desktop_advance(1);
    assert(ui->pictures[PIC_CHAT].data);
    assert(!memcmp(ui->pictures[PIC_CHAT].data, samples[1], sizeof samples[1]));
    assert(!phone_jobs_pending(-1));
    desktop_stop();
    return 0;
}
