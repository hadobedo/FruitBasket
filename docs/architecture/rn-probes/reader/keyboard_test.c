// Exercise the phone-side keyboard handoff with a local frame producer.
#include "app_gen.h"
#include "phone_desktop.h"
#include "wire.h"
#include <assert.h>
#include <string.h>

static uint16_t key, holding;
int __wrap_phone_pad_state(uint16_t *held, uint16_t *pressed) {
  *held = key | holding;
  *pressed = key;
  key = 0;
  return 1;
}

static int fd;
static void reply_after(unsigned ms, unsigned action, unsigned scroll, int keyboard,
                        const char *draft) {
  struct request r;
  struct sockaddr_in client;
  socklen_t len = sizeof client;
  desktop_advance(ms);
  assert(recvfrom(fd, &r, sizeof r, MSG_DONTWAIT, (void *)&client, &len) ==
         sizeof r);
  assert(r.action == action && r.scroll == scroll && !strcmp(r.text, draft));
  for (unsigned i = 0; i < PARTS; ++i) {
    struct part p = {r.seq, i | ((unsigned)keyboard << 30), {0}};
    memset(p.bytes, i, sizeof p.bytes);
    assert(sendto(fd, &p, sizeof p, 0, (void *)&client, len) == sizeof p);
  }
  desktop_advance(16);
  const struct desktop_screen *screen = desktop_screen();
  for (int i = 0; i < 4; ++i) {
    const unsigned char *data = screen->pictures[PIC_TILE0 + i].data;
    assert(data && screen->pictures[PIC_TILE0 + i].size == 16384);
    for (int j = 0; j < 4; ++j)
      assert(data[j*4096] == 16 + i/2*8 + i%2*2 + j/2*4 + j%2);
  }
  assert(!!desktop_keyboard() == !!keyboard);
}

static void reply(unsigned action, int keyboard, const char *draft) {
  reply_after(16, action, SCROLL_LINE, keyboard, draft);
}

int main(void) {
  fd = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in addr = canvas_address();
  assert(!bind(fd, (void *)&addr, sizeof addr));
  desktop_start();
  desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE_PAGE |
               PH_CAP_LIVE_VISIBLE);
  desktop_phone(1, 1, 1);
  desktop_event(EV_SHOW);
  reply(OPEN, 0, "");
  key = holding = PHONE_PAD_L1;
  reply_after(16, UP, SCROLL_PAGE, 0, "");
  desktop_advance(500);
  struct request r;
  assert(recv(fd, &r, sizeof r, MSG_DONTWAIT) < 0);
  holding = 0;
  key = PHONE_PAD_R1;
  reply_after(16, DOWN, SCROLL_PAGE, 0, "");
  key = holding = PHONE_PAD_DOWN;
  reply(DOWN, 0, "");
  desktop_advance(300);
  assert(recv(fd, &r, sizeof r, MSG_DONTWAIT) < 0);
  reply_after(30, DOWN, SCROLL_LINE, 0, "");
  reply_after(450, DOWN, SCROLL_FAST, 0, "");
  reply_after(60, DOWN, SCROLL_FAST, 0, "");
  holding = 0;
  key = PHONE_PAD_UP;
  reply(UP, 0, "");
  key = PHONE_PAD_RIGHT;
  reply(RIGHT, 1, "");
  assert(desktop_keyboard()->max_chars == PHONE_TEXT_MAX);
  assert(!desktop_keyboard_finish(PHONE_TEXT_OK, "Sample draft"));
  reply(DRAFT, 0, "Sample draft");
  key = PHONE_PAD_RIGHT;
  reply(RIGHT, 2, "");
  assert(!strcmp(desktop_keyboard()->initial, "Sample draft"));
  assert(!desktop_keyboard_finish(PHONE_TEXT_CANCELLED, NULL));
  reply(CANCEL_EDIT, 0, "");
  desktop_event(PHONE_EV_HIDDEN);
  for (int i = 0; i < 5; ++i)
    assert(!desktop_screen()->pictures[i].data);
  desktop_stop();
  close(fd);
}
