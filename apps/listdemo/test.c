#include <assert.h>
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"

int main(void) {
    desktop_start();
    const struct desktop_screen *screen = desktop_screen();
    assert(!strcmp(screen->texts[0], "Lists: off on this FruitBasket"));
    desktop_caps(PH_CAP_EXT | PH_CAP_ROWS | PH_CAP_SHOWN);
    desktop_phone(1, 0, 1);
    desktop_advance(0);
    assert(!strcmp(screen->texts[0], "Lists: on"));
    assert(screen->row_count == 12);

    desktop_event(PHONE_EV_ROW_FOCUS(4));
    desktop_event(PHONE_EV_ROW(4));
    desktop_trigger("stress");
    desktop_advance(1000);
    assert(!strcmp(screen->rows[4].title, "Figs 5"));
    assert(!strcmp(screen->rows[4].subtitle, "Tick 1"));
    assert(screen->rows[4].value == 1);
    assert(screen->row_focus == 4);
    assert(strstr(screen->texts[1], "Pressed: 5. Selector: 5"));

    desktop_advance(1000);
    assert(!strcmp(screen->rows[4].subtitle, "Tick 2"));
    desktop_event(PHONE_EV_ROW(screen->row_focus));
    assert(screen->rows[4].value == 2);
    assert(screen->rows[0].value == 0);

    desktop_event(EV_LISTDEMO_TOP);
    assert(screen->row_focus == 0);
    assert(phone_now() == 2);

    desktop_event(PHONE_EV_ROW_FOCUS(4));
    desktop_event(EV_LISTDEMO_NEXT);
    // Cross on Next can also post a press from the old list before the new rows appear.
    desktop_event(PHONE_EV_ROW(0));
    assert(screen->rows[0].value == 0);
    desktop_advance(100);
    assert(screen->row_count == 24);
    assert(!strcmp(screen->rows[8].title, "Apples 33"));
    assert(screen->rows[4].value == 0);
    desktop_event(PHONE_EV_ROW(4));
    desktop_event(PHONE_EV_ROW_FOCUS(8));
    desktop_event(PHONE_EV_ROW(8));
    desktop_trigger("long");
    desktop_advance(1000);
    assert(strstr(screen->rows[8].title, "Apples 33 - a long title"));
    assert(!strcmp(screen->rows[8].subtitle, "Tick 3"));
    assert(screen->rows[8].value == 1);
    assert(screen->row_focus == 8);
    assert(strstr(screen->texts[1], "Pressed: 33. Selector: 33. Page 2/2"));

    desktop_event(EV_LISTDEMO_FEWER);
    assert(screen->row_count == 20);
    desktop_event(EV_LISTDEMO_NEXT);
    assert(screen->row_count == 12);
    assert(screen->row_focus == 4);
    assert(screen->rows[4].value == 2);
    assert(strstr(screen->texts[1], "Selector: 5. Page 1/2"));

    desktop_event(EV_LISTDEMO_NEXT);
    assert(screen->row_count == 20);
    assert(screen->row_focus == 8);
    assert(screen->rows[4].value == 1);
    assert(screen->rows[8].value == 1);
    desktop_event(EV_LISTDEMO_MORE);
    assert(screen->row_count == 24);
    // Shrinking a page must not leave the selector pointing at a missing item.
    desktop_event(PHONE_EV_ROW_FOCUS(23));
    desktop_event(EV_LISTDEMO_FEWER);
    assert(screen->row_focus == 19);
    assert(strstr(screen->texts[1], "Selector: 44."));
    for (int i = 0; i < 5; ++i) desktop_event(EV_LISTDEMO_FEWER);
    assert(!screen->row_count && strstr(screen->texts[1], "Selector: -."));
    desktop_event(EV_LISTDEMO_MORE);
    assert(screen->row_focus == 0);
    assert(strstr(screen->texts[1], "Selector: 25."));
    desktop_stop();
    return 0;
}
