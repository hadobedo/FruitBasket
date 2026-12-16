#include <assert.h>
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"

int main(void) {
    desktop_start();
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN);
    desktop_phone(1, 1, 1);
    const struct desktop_screen *screen = desktop_screen();
    assert(screen->page == 0);
    assert(!strcmp(screen->texts[TXT_LIMIT], "100"));
    assert(!strcmp(screen->texts[TXT_RESULT], "Ready"));

    desktop_event(EV_STARTER_COUNT);
    assert(!strcmp(screen->texts[TXT_RESULT], "Counting..."));
    desktop_event(EV_STARTER_SETTINGS);
    desktop_advance(0);
    assert(screen->page == 1);
    desktop_event(EV_STARTER_LIMIT);
    assert(!strcmp(screen->texts[TXT_LIMIT], "1000"));
    assert(!strcmp(screen->texts[TXT_SETTINGS_STATUS], "Could not save"));

    desktop_event(EV_STARTER_BACK);
    assert(!desktop_wait_jobs(2000));
    desktop_advance(0);
    assert(screen->page == 0);
    assert(!strcmp(screen->texts[TXT_RESULT], "25 up to 100"));

    desktop_event(EV_STARTER_COUNT);
    assert(!desktop_wait_jobs(2000));
    desktop_advance(0);
    assert(!strcmp(screen->texts[TXT_RESULT], "168 up to 1000"));

    desktop_stop();
    return 0;
}
