#include <assert.h>
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"

int main(void) {
    desktop_start();
    assert(phone_game_pid() == 0);
    uint8_t byte;
    assert(phone_game_read(1, &byte, 1) == PHONE_GAME_GONE);
    assert(phone_native(1, NULL, 0, NULL, 0) == PHONE_NATIVE_NOGAME);

    desktop_caps(PH_CAP_EXT | PH_CAP_NATIVE | PH_CAP_SHOWN);
    desktop_game(1, APP_GAME);
    desktop_phone(1, 0, 1);
    assert(phone_game_supported() == 1);

    desktop_event(EV_IMETEST_OPEN);
    assert(desktop_keyboard());
    assert(!strcmp(desktop_keyboard()->initial, "FruitBasket"));
    assert(desktop_keyboard()->max_chars == 64);
    assert(phone_text_input(NULL, NULL, 0) == PHONE_TEXT_BUSY);
    assert(desktop_keyboard_finish(PHONE_TEXT_OK, "First entry") == 0);
    assert(!strcmp(desktop_screen()->texts[0], "Typed: \"First entry\""));

    desktop_event(EV_IMETEST_OPEN);
    assert(desktop_keyboard());
    assert(!strcmp(desktop_keyboard()->initial, "First entry"));
    assert(desktop_keyboard_finish(PHONE_TEXT_CANCELLED, "Discard me") == 0);
    assert(!desktop_keyboard());
    assert(!strcmp(desktop_screen()->texts[0], "Cancelled"));

    desktop_event(EV_IMETEST_OPEN);
    assert(desktop_keyboard());
    assert(!strcmp(desktop_keyboard()->initial, "First entry"));
    assert(desktop_keyboard_finish(PHONE_TEXT_CANCELLED, NULL) == 0);
    return 0;
}
