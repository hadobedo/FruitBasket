// Controls and observations for a desktop fixture. Use one app instance per process.
#pragma once
#include "phone.h"
#include "proto.h"

struct desktop_row {
    int icon;
    int32_t value;
    char title[PH_ROWTEXT], subtitle[PH_ROWTEXT];
};

struct desktop_screen {
    char texts[PHONE_TEXTS][PH_TEXTLEN];
    int32_t ints[PHONE_INTS];
    struct desktop_row rows[PHONE_ROWS_MAX];
    int row_count, row_focus, page;
    struct {
        const void *data;
        uint32_t size;
    } pictures[PH_MAXPICS];
};

struct desktop_keyboard {
    char title[128 * 3], initial[PHONE_TEXT_MAX * 3 + 1];
    unsigned max_chars;
};

struct desktop_game_calls {
    int (*read)(uint64_t addr, void *buf, uint32_t n);
    int (*write)(uint64_t addr, const void *buf, uint32_t n);
    int (*native)(uint64_t fn, const uint64_t *args, int argc, uint64_t ret[3], unsigned flags);
};

void desktop_start(void);                   // calls app_init once
int desktop_wait_jobs(unsigned ms);         // outstanding queued or running jobs after waiting
void desktop_stop(void);                    // cancel jobs and finish the app
void desktop_advance(unsigned ms);           // advances the clock and calls app_tick once
void desktop_event(int ev);                  // delivers an event synchronously
void desktop_caps(uint32_t caps);
void desktop_phone(int live, int focused, int shown);  // delivers a shown/hidden event on a change
void desktop_game(int pid, const char *version);       // delivers PHONE_EV_GAME on a PID change
void desktop_game_calls(struct desktop_game_calls calls);
void desktop_trigger(const char *name);      // queue one named trigger for phone_trigger
const struct desktop_screen *desktop_screen(void);
const struct desktop_keyboard *desktop_keyboard(void); // NULL when closed
int desktop_keyboard_finish(int status, const char *text); // 0 if pending, delivers PHONE_EV_TEXT
