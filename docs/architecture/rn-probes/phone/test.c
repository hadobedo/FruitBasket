#include "phone_desktop.h"
#include "app_gen.h"
#include <assert.h>
#include <string.h>
#include <unistd.h>

static void expect(const char *count, const char *unit) {
    const struct desktop_screen *s = desktop_screen();
    for (int i = 0; i < 200 && strcmp(s->texts[TXT_COUNT], count); i++) {
        usleep(10000);
        desktop_advance(20);
    }
    assert(!strcmp(s->texts[TXT_TITLE], "React Native"));
    assert(!strcmp(s->texts[TXT_COUNT], count));
    assert(!strcmp(s->texts[TXT_UNIT], unit));
}
int main(void) {
    desktop_start();
    expect("0", "presses");
    desktop_event(EV_ADD);
    expect("1", "press");
    desktop_event(EV_ADD);
    expect("2", "presses");
    desktop_stop();
}
