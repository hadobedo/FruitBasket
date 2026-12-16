#include "phone_desktop.h"
#include "jobs.h"
#include "app_gen.h"
#include "pictures.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef PHONE_REPEAT_S
#define PHONE_REPEAT_S 0.35
#endif
#ifndef PHONE_LIVE_PAGE
#define PHONE_LIVE_PAGE (-1)
#endif
#ifdef APP_ICON_GLYPH
#define APP_MUTABLE_PICS (APP_NPICS - 1)
#else
#define APP_MUTABLE_PICS APP_NPICS
#endif

static struct desktop_screen screen = {.row_focus = -1};
static struct desktop_keyboard keyboard;
static struct desktop_game_calls game_calls;
static char game_version[32], trigger[128];
static char keyboard_text[PHONE_TEXT_MAX * 3 + 1];
static uint32_t caps, frame_mask;
static uint64_t clock_ms, event_ms;
static int started, live, focused, shown, game_pid;
static int last_event = -1, repeats, next_page = -1;
static int keyboard_status = PHONE_TEXT_FAILED;

static void copy_text(char *out, size_t size, const char *text) {
    if (!size) return;
    if (!text) text = "";
    size_t n = strlen(text);
    if (n >= size) {
        n = size - 1;
        while (n && ((unsigned char)text[n] & 0xc0) == 0x80) n--;
    }
    memcpy(out, text, n);
    out[n] = 0;
}

// Text supplied by fixtures is UTF-8. Count four-byte characters as two UTF-16 units.
static void keyboard_copy(char *out, size_t size, const char *text) {
    copy_text(out, size, text);
    unsigned units = 0;
    for (unsigned char *p = (unsigned char *)out; *p; p++) {
        if ((*p & 0xc0) == 0x80) continue;
        units += *p >= 0xf0 ? 2 : 1;
        if (units > keyboard.max_chars) {
            *p = 0;
            break;
        }
    }
}

void desktop_start(void) {
    if (started) return;
    started = 1;
    app_init();
}

int desktop_wait_jobs(unsigned ms) { return jobs_settle(ms / 1000.0); }
void desktop_stop(void) { lifecycle_stop("desktop"); }

void desktop_advance(unsigned ms) {
    clock_ms += ms;
    if (next_page >= 0) {
        int page = next_page;
        next_page = -1;
        if (shown && (caps & PH_CAP_EXT) && page != screen.page) desktop_event(PHONE_EV_PAGE(page));
    }
    jobs_deliver(PHONE_JOB_PER_PASS);
    app_tick(phone_now());
}

void desktop_event(int ev) {
    if (PHONE_EV_IS_ROW_FOCUS(ev)) screen.row_focus = PHONE_EV_ROW_OF(ev);
    if (ev >= PHONE_EV_PAGE(0) && ev < PHONE_EV_PAGE(PH_VPAGES)) screen.page = ev - PHONE_EV_PAGE(0);
    repeats = ev == last_event && (clock_ms - event_ms) < PHONE_REPEAT_S * 1000 ? repeats + 1 : 0;
    last_event = ev;
    event_ms = clock_ms;
    app_event(ev);
}

void desktop_caps(uint32_t value) { caps = value; }

void desktop_phone(int is_live, int is_focused, int is_shown) {
    int was_shown = shown;
    live = !!is_live;
    focused = !!is_focused;
    shown = !!is_shown;
    if (started && (caps & PH_CAP_SHOWN) && shown != was_shown)
        desktop_event(shown ? PHONE_EV_SHOWN : PHONE_EV_HIDDEN);
}

void desktop_game(int pid, const char *version) {
    int old_pid = game_pid;
    game_pid = pid > 0 ? pid : 0;
    copy_text(game_version, sizeof game_version, game_pid ? version : NULL);
    if (started && old_pid != game_pid) {
        if (keyboard_status == PHONE_TEXT_PENDING) desktop_keyboard_finish(PHONE_TEXT_NOGAME, NULL);
        desktop_event(PHONE_EV_GAME);
    }
}

void desktop_game_calls(struct desktop_game_calls calls) { game_calls = calls; }
void desktop_trigger(const char *name) { copy_text(trigger, sizeof trigger, name); }
const struct desktop_screen *desktop_screen(void) { return &screen; }
const struct desktop_keyboard *desktop_keyboard(void) {
    return keyboard_status == PHONE_TEXT_PENDING ? &keyboard : NULL;
}

int desktop_keyboard_finish(int status, const char *text) {
    if (keyboard_status != PHONE_TEXT_PENDING ||
        (status != PHONE_TEXT_OK && status != PHONE_TEXT_CANCELLED &&
         status != PHONE_TEXT_NOGAME && status != PHONE_TEXT_FAILED && status != PHONE_TEXT_BUSY)) return -1;
    keyboard_status = status;
    keyboard_copy(keyboard_text, sizeof keyboard_text, status == PHONE_TEXT_OK ? text : NULL);
    desktop_event(PHONE_EV_TEXT);
    return 0;
}

double phone_now(void) { return clock_ms / 1000.0; }
int phone_repeat(void) { return repeats; }
uint32_t phone_host_caps(void) { return caps; }
int phone_live(void) { return live; }
int phone_focused(void) { return focused; }
int phone_shown(void) { return caps & PH_CAP_SHOWN ? shown : -1; }
void phone_page(int page) {
    if (page >= 0 && page < PH_VPAGES) next_page = page;
}
void phone_int(int i, int32_t value) {
    if (i >= 0 && i < PHONE_INTS) screen.ints[i] = value;
}
void phone_text(int i, const char *text) {
    if (i >= 0 && i < PHONE_TEXTS) copy_text(screen.texts[i], sizeof screen.texts[i], text);
}

int phone_lists_supported(void) { return !!(caps & PH_CAP_ROWS); }
void phone_list_count(int list, int count) {
    if (!list && count >= 0) screen.row_count = count > PHONE_ROWS_MAX ? PHONE_ROWS_MAX : count;
}
void phone_list_row(int list, int row, int icon, const char *title, const char *subtitle) {
    if (list || row < 0 || row >= PHONE_ROWS_MAX) return;
    struct desktop_row *entry = &screen.rows[row];
    entry->icon = icon;
    copy_text(entry->title, sizeof entry->title, title);
    copy_text(entry->subtitle, sizeof entry->subtitle, subtitle);
}
void phone_list_value(int list, int row, int32_t value) {
    if (!list && row >= 0 && row < PHONE_ROWS_MAX) screen.rows[row].value = value;
}
void phone_list_focus(int list, int row) {
    if (!list && row >= 0 && row < PHONE_ROWS_MAX) screen.row_focus = row;
}

int phone_live_picture_supported(void) {
    return PHONE_LIVE_PAGE >= 0 && (caps & PH_CAP_LIVE_PAGE);
}
int phone_live_picture_visible(void) {   // (as the host: only while the live page is the one up)
    return phone_live_picture_supported() && live && phone_shown() == 1 && (caps & PH_CAP_LIVE_VISIBLE) &&
           screen.page == PHONE_LIVE_PAGE;
}
static int put_picture(int i, const void *bc7, uint32_t size) {
    void *copy = NULL;
    if (bc7) {
        copy = malloc(size);
        if (!copy) return -1;
        memcpy(copy, bc7, size);
    }
    free((void *)screen.pictures[i].data);
    screen.pictures[i].data = copy;
    screen.pictures[i].size = copy ? size : 0;
    return 0;
}
int phone_picture(int i, const void *bc7, uint32_t size) {
    if (i < 0 || i >= APP_MUTABLE_PICS || !APP_PICS[i].data || (bc7 && size != APP_PICS[i].size)) return -1;
    return put_picture(i, bc7, size);
}
int phone_frame(int i, const void *bc7, uint32_t size) {
    if (i < 0 || i >= APP_MUTABLE_PICS || !bc7 || size != APP_PICS[i].size) return -1;
    if (!APP_PICS[i].data && (!(frame_mask & (1u << i)) || !(caps & PH_CAP_COMMIT_64K))) return -1;
    return put_picture(i, bc7, size);
}
void phone_sync_frames(uint32_t mask) { frame_mask = mask; }
int phone_picture_shown(int i) { return i >= 0 && i < APP_NPICS; }   // (the desktop paints it at once)

int phone_game_pid(void) { return game_pid; }
const char *phone_game_version(void) { return game_version; }
int phone_game_supported(void) {
#ifdef APP_GAME
    if (game_pid && *game_version) return !strcmp(game_version, APP_GAME);
#endif
    return -1;
}
int phone_game_read(uint64_t addr, void *buf, uint32_t n) {
    if (!game_pid || !game_calls.read) return PHONE_GAME_GONE;
    if (!addr || !buf || !n) return PHONE_GAME_BAD;
    return game_calls.read(addr, buf, n);
}
int phone_game_write(uint64_t addr, const void *buf, uint32_t n) {
    if (!game_pid || !game_calls.write) return PHONE_GAME_GONE;
#ifdef APP_GAME
    if (phone_game_supported() != 1) return PHONE_GAME_WRONG;
#else
    return PHONE_GAME_WRONG;
#endif
    if (!addr || !buf || !n) return PHONE_GAME_BAD;
    return game_calls.write(addr, buf, n);
}
int phone_native(uint64_t fn, const uint64_t *args, int argc, uint64_t ret[3], unsigned flags) {
    if (!game_pid || !game_calls.native) return PHONE_NATIVE_NOGAME;
#ifdef APP_GAME
    if (phone_game_supported() != 1) return PHONE_NATIVE_WRONG_GAME;
#endif
    if (!(caps & PH_CAP_NATIVE)) return PHONE_NATIVE_OLDHOST;
    if (!fn || argc < 0 || argc > 16 || (argc && !args)) return PHONE_NATIVE_BAD;
    return game_calls.native(fn, args, argc, ret, flags);
}

int phone_text_input(const char *title, const char *initial, unsigned max_chars) {
    if (keyboard_status == PHONE_TEXT_PENDING) return PHONE_TEXT_BUSY;
    keyboard_status = PHONE_TEXT_PENDING;
    keyboard.max_chars = max_chars && max_chars < PHONE_TEXT_MAX ? max_chars : PHONE_TEXT_MAX;
    copy_text(keyboard.title, sizeof keyboard.title, title);
    keyboard_copy(keyboard.initial, sizeof keyboard.initial, initial);
    return 0;
}
int phone_text_input_result(char *out, unsigned size) {
    if (out) copy_text(out, size, keyboard_status == PHONE_TEXT_OK ? keyboard_text : NULL);
    return keyboard_status;
}
int phone_trigger(const char *name) {
    if (!*trigger || strcmp(trigger, name)) return 0;
    *trigger = 0;
    return 1;
}
void phone_log(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}

// Console services without a desktop fixture.
const char *phone_dir(void) { return "."; }
int phone_pref_int(const char *key, int fallback) { return fallback; }
void phone_pref_text(const char *key, char *buf, size_t n, const char *fallback) { copy_text(buf, n, fallback); }
int phone_pref_set_int(const char *key, int value) { return -1; }
int phone_pref_set_text(const char *key, const char *value) { return -1; }
int phone_pref_save(void) { return -1; }
int phone_notify(const char *message) { return -1; }
int phone_toasts_supported(void) { return !!(caps & PH_CAP_TOAST); }
int phone_toast(const char *title, const char *body) {
    if ((!title || !*title) && (!body || !*body)) return PHONE_TOAST_BAD;
    return phone_toasts_supported() ? PHONE_TOAST_NOGAME : PHONE_TOAST_OFF;
}
int phone_help_text(const char *text) { return phone_toast(NULL, text); }
int phone_open_url(const char *url) { return -1; }
int phone_audio_open(unsigned flags) { return -1; }
int phone_audio_write(int h, const int16_t *pcm, unsigned frames) { return -1; }
int phone_audio_pause(int h, int paused) { return -1; }
int phone_audio_close(int h) { return -1; }
int phone_pad_state(uint16_t *held, uint16_t *pressed) {
    if (held) *held = 0;
    if (pressed) *pressed = 0;
    return 0;
}
void phone_card_hotkey(int on) {}
void phone_card_show(int on) {}
void phone_require(int i, int met) {}
int phone_needs(void) { return 0; }
void phone_variant(int v) {}
uint64_t phone_code_alloc(const char *tag, uint32_t len, uint64_t near) { return 0; }
uint64_t phone_data_alloc(const char *tag, uint32_t len) { return 0; }
int phone_code_write(const char *tag, uint32_t off, const void *bytes, uint32_t n, const void *old) { return PH_CODE_NOGAME; }
int phone_rodata_write(const char *tag, uint64_t addr, const void *bytes, const void *old, uint32_t n) { return PH_CODE_NOGAME; }
int phone_hook_write(const char *tag, uint64_t site, const void *bytes, const void *old, uint32_t n) { return PH_CODE_NOGAME; }
int phone_code_status(void) { return PH_CODE_NOGAME; }
uint64_t phone_sym(const char *name) { return 0; }
int phone_syms_ready(void) { return 0; }
