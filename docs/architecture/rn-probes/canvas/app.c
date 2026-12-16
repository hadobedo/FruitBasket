#include "app_gen.h"
#include "phone.h"
#include "wire.h"
#include <string.h>

static int fd = -1, visible, ready;
static struct request req;
static double retry, repeat;
#ifdef T3_READER
static double refresh, hold_start;
static char draft[sizeof req.text];
static int keyboard, editing, release_pad;
#endif
static unsigned char frame[PARTS * CHUNK];

#ifdef T3_READER
#include "portrait.h"
static int publish(void) { return phone_portrait(PIC_CANVAS, PIC_TILE0, frame); }
#else
static int publish(void) { return phone_picture(PIC_CANVAS, frame, sizeof frame); }
#endif

static void hide(void) {
#ifdef T3_READER
  if (visible)
    phone_portrait(PIC_CANVAS, PIC_TILE0, NULL);
#endif
  visible = 0;
}

void app_init(void) {
  fd = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in addr = canvas_address();
  int size = 256 * 1024;
  if (fd >= 0)
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr)) {
    phone_log("Canvas socket unavailable");
    if (fd >= 0)
      close(fd);
    fd = -1;
  }
}
static void request_frame(unsigned action) {
#ifdef T3_READER
  keyboard = 0;
  req.scroll = SCROLL_LINE;
  memset(req.text, 0, sizeof req.text);
#endif
  req.seq++;
  req.action = action;
  req.missing = FULL;
  ready = 0;
  retry = 0;
}
void app_tick(double now) {
  if (fd < 0)
    return;
  if (!phone_live_picture_visible()) {
    hide();
    return;
  }
#ifdef T3_READER
  if (editing)
    return;
#endif
  if (!visible) {
    visible = 1;
    request_frame(OPEN);
#ifdef T3_READER
    refresh = now + 3;
#endif
  }
  // Request only missing parts. Never publish a partial or mixed frame.
  for (int i = 0; i < 2 * PARTS && req.missing; i++) {
    struct part p;
    int n = recv(fd, &p, sizeof p, MSG_DONTWAIT);
    if (n < 0)
      break;
    if (n != sizeof p || p.seq != req.seq)
      continue;
#ifdef T3_READER
    if (p.index >> 30) {
      keyboard = p.index >> 30;
      p.index &= 0x3fffffffu;
    }
#endif
    if (p.index >= PARTS)
      continue;
    memcpy(frame + p.index * CHUNK, p.bytes, CHUNK);
    req.missing &= ~(1u << p.index);
    if (!req.missing)
      ready = 1;
  }
  if (ready && publish() == 0) {
#ifndef T3_DIRECT
    if (req.action != REFRESH)
      phone_log("Canvas frame %u, action %u", req.seq, req.action);
#endif
    ready = 0;
#ifdef T3_READER
    if (keyboard && req.action == RIGHT) {
      if (keyboard != 2)
        memset(draft, 0, sizeof draft);
      keyboard = 0;
      if (phone_text_input("Message T3 Code", draft, PHONE_TEXT_MAX) == 0) {
        editing = 1;
        return;
      }
      request_frame(EDIT_FAILED);
    }
#endif
  }
  uint16_t held, pressed;
  if (!ready && !req.missing && phone_pad_state(&held, &pressed)) {
#ifdef T3_READER
    if (release_pad) {
      release_pad = !!held;
      return;
    }
#endif
    int arrows = PHONE_PAD_UP | PHONE_PAD_DOWN;
    int direction = pressed & arrows;
    if (direction) {
      repeat = now + .34;
#ifdef T3_READER
      hold_start = now;
#endif
    } else if ((held & arrows) && now >= repeat) {
      direction = held & arrows;
      repeat = now + .115;
    }
    if (pressed & PHONE_PAD_LEFT)
      request_frame(LEFT);
    else if (pressed & PHONE_PAD_RIGHT)
      request_frame(RIGHT);
#ifdef T3_READER
    else if (pressed & (PHONE_PAD_L1 | PHONE_PAD_R1)) {
      request_frame(pressed & PHONE_PAD_L1 ? UP : DOWN);
      req.scroll = SCROLL_PAGE;
    }
#endif
    else if (direction) {
      request_frame(direction & PHONE_PAD_UP ? UP : DOWN);
#ifdef T3_READER
      if (now - hold_start >= .8) {
        req.scroll = SCROLL_FAST;
        repeat = now + .075;
      }
#endif
    }
  }
#ifdef T3_READER
  if (ready || req.missing)
    refresh = now + 3;
  else if (now >= refresh) {
    request_frame(REFRESH);
    refresh = now + 3;
  }
#endif
  if (req.missing && now >= retry) {
    send(fd, &req, sizeof req, 0);
    retry = now + .12;
  }
}
void app_event(int ev) {
#ifdef T3_READER
  if (ev == PHONE_EV_TEXT && editing) {
    editing = 0;
    release_pad = 1;
    request_frame(DRAFT);
    int result = phone_text_input_result(req.text, sizeof req.text);
    if (result == PHONE_TEXT_OK)
      memcpy(draft, req.text, sizeof draft);
    else
      request_frame(result == PHONE_TEXT_CANCELLED ? CANCEL_EDIT : EDIT_FAILED);
  }
#endif
  if (ev == EV_SHOW)
    phone_page(1);
#ifndef T3_READER
  if (ev == EV_BACK) {
    phone_page(0);
    hide();
  }
#endif
  if (ev == PHONE_EV_HIDDEN || ev == PHONE_EV_GAME)
    hide();
}
void app_stop(void) {
  if (fd >= 0)
    close(fd);
}
