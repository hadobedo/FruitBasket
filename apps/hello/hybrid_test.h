// Desktop test of Hello World 0.2.0 (make HYBRID=1 test): included at the end of sdk/react-native/runtime.cpp
// (RN_TEST_DRIVER), so it runs the real renderer (Hermes, App.jsx, Yoga, the painter) with the real client.c (RN_EMBED)
// and app.c on the desktop SDK. Controller samples come like phoned's, through pad_input.h, only while the React
// Native page is up (sdk/desktop/phone.c follows the page as the host does). It switches tabs both ways, taps on both,
// leaves and comes back, sends the hidden Native page's stale Tap / Reset events around React Native presses (as the
// console did: two taps per Cross), and writes the React Native frames it sees to argv[1] (<name>.bc7, 384 x 640, the
// 256 x 455 layout of RN_ASPECT=1) for hybrid_check.py, which checks their pixels.
extern "C" {
#include "phone_desktop.h"
#include "pad_input.h"
}
#include <string>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL line %d: %s: ", __LINE__, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static struct fb_pad_input pad;
static uint16_t held_now;
static uint32_t seq;
extern "C" int phone_pad_state(uint16_t *held, uint16_t *pressed) {
  if (!phone_live_picture_visible()) { *held = *pressed = pad.pressed = 0; return 0; }
  return fb_pad_take(&pad, phone_now(), held, pressed);
}
static const struct desktop_screen *ui;
static std::string out;

// one 16 ms app tick, with phoned's samples (every 4 ms) before it; the render worker finishes before the next
static void step() {
  for (int i = 0; i < 4; i++) fb_pad_receive(&pad, ++seq, 1, held_now, phone_now() + i * .004);
  desktop_advance(16);
  CHECK(desktop_wait_jobs(20000) == 0, "the render worker is stuck");
}
static void run(double s) { for (int n = (int)(s / .016 + .5); n--;) step(); }
static void press(uint16_t b) { held_now = b; run(.048); held_now = 0; run(.25); }
// a press with a stale Native event of the hidden page: before it, while Cross is held, or after its frame
enum { BEFORE, DURING, AFTER };
static void press_stale(uint16_t b, int ev, int when) {
  if (when == BEFORE) desktop_event(ev);
  held_now = b; step();
  if (when == DURING) desktop_event(ev);
  run(.032); held_now = 0; run(.25);
  if (when == AFTER) desktop_event(ev);
  run(.05);
}
static void open_page(int page) { desktop_event(PHONE_EV_PAGE(page)); run(.4); }   // (the host, on Cross / L1 / R1 / Circle)

// The 384 x 640 frame on the phone, as client.c sends it: the 256 canvas square, then the eleven 128 squares
// (portrait.hd_tiles order; phonekit.portrait.decode_frame reads it).
static bool frame(unsigned char *f) {
  if (!ui->pictures[PIC_CANVAS].data) return false;
  memcpy(f, ui->pictures[PIC_CANVAS].data, 65536);
  for (int i = 0; i < 11; i++) {
    auto q = (const unsigned char *)ui->pictures[PIC_HD0 + i].data;
    if (!q) return false;
    memcpy(f + 65536 + i * 16384, q, 16384);
  }
  return true;
}
static void save(const char *name) {
  static unsigned char f[384 * 640];
  CHECK(frame(f), "%s: no React Native frame on the phone", name);
  auto file = fopen((out + "/" + name + ".bc7").c_str(), "wb");
  CHECK(file, "%s: can't write", name);
  if (file) { fwrite(f, 1, sizeof f, file); fclose(file); }
}
static void native_taps(int want) {
  char b[32]; snprintf(b, sizeof b, "%d of 10", want);
  CHECK(!strcmp(ui->texts[TXT_TAPS], b), "taps text \"%s\", want \"%s\"", ui->texts[TXT_TAPS], b);
  CHECK(ui->ints[INT_TAPS] == (want < 10 ? want : 10) && ui->ints[INT_TARGET] == 10, "meter %d / %d", ui->ints[INT_TAPS], ui->ints[INT_TARGET]);
  CHECK(ui->ints[INT_GOAL] == (want >= 10), "goal %d", ui->ints[INT_GOAL]);
}

int main(int argc, char **argv) {
  out = argc > 1 ? argv[1] : "build/hybrid/frames";
  ui = desktop_screen();
  desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE | PH_CAP_LIVE_PAGE | PH_CAP_LIVE_VISIBLE | PH_CAP_PAD);
  desktop_start();
  desktop_phone(1, 1, 1);
  run(.3);

  // Native tab: no React Native runs, nothing in the live slot
  CHECK(ui->page == 0 && !phone_live_picture_visible() && !ui->pictures[PIC_CANVAS].data, "page %d", ui->page);
  native_taps(0);
  for (int i = 0; i < 3; i++) desktop_event(EV_HELLO_TAP);
  native_taps(3);

  // React Native tab (Cross on its tab): it shows the 3 taps from the Native tab, Tap me selected
  open_page(1);
  CHECK(phone_live_picture_visible(), "the React Native page is up");
  save("rn-3");
  press(PHONE_PAD_CROSS);   // Tap me
  press(PHONE_PAD_CROSS);
  native_taps(5);           // (the Native tab's values changed with them)
  save("rn-5");
  // Right only moves (padCross): it doesn't run Tap me
  press(PHONE_PAD_RIGHT);
  native_taps(5);
  // one Cross is one tap, whichever side of it the hidden Native page's stale Tap / Reset comes
  for (int when = BEFORE; when <= AFTER; when++) {
    press_stale(PHONE_PAD_CROSS, EV_HELLO_TAP, when);
    native_taps(6 + when);
  }
  for (int when = BEFORE; when <= AFTER; when++) {
    press_stale(PHONE_PAD_CROSS, EV_HELLO_RESET, when);
    native_taps(9 + when);
  }
  desktop_event(EV_HELLO_TAP); desktop_event(EV_HELLO_RESET);   // (on their own, too)
  native_taps(11);
  press(PHONE_PAD_UP);      // React Native's Native tab: Right doesn't switch pages either
  press(PHONE_PAD_RIGHT);
  CHECK(ui->page == 1, "page %d after Right on React Native's Native tab", ui->page);
  // back to 5 taps for the frames below: Reset, then Tap me five times
  press(PHONE_PAD_DOWN); press(PHONE_PAD_DOWN); press(PHONE_PAD_CROSS);
  native_taps(0);
  press(PHONE_PAD_UP);
  for (int i = 0; i < 5; i++) press(PHONE_PAD_CROSS);
  native_taps(5);
  press(PHONE_PAD_DOWN);    // Reset
  save("rn-5-reset-selected");
  press(PHONE_PAD_CROSS);
  native_taps(0);
  save("rn-0");

  // the Native tab from the React Native page: Up twice (Tap me, then its Native tab), Cross
  press(PHONE_PAD_UP);
  press(PHONE_PAD_UP);
  save("rn-native-selected");
  held_now = PHONE_PAD_CROSS; run(.048); held_now = 0;
  for (int n = 0; ui->page != 0 && n < 60; n++) step();
  CHECK(ui->page == 0, "page %d after React Native's Native tab", ui->page);
  desktop_event(EV_HELLO_TAP);    // (the selector lands on the Native page's Tap me: that Cross, stale, right after)
  run(.1);
  desktop_event(EV_HELLO_RESET);  // (and a moment later)
  run(.2);
  CHECK(!ui->pictures[PIC_CANVAS].data, "the live slot is cleared off the page");
  native_taps(0);
  run(.2);                  // (a moment later the Native page's own rows count again)
  for (int i = 0; i < 10; i++) desktop_event(EV_HELLO_TAP);
  native_taps(10);

  // back to React Native: ten taps, goal shown, the selection back on Tap me
  open_page(1);
  save("rn-10");
  press(PHONE_PAD_CROSS);
  native_taps(11);

  // the uptime ticks on that page as well (the app's state changes once a second: a new frame)
  char before[PH_TEXTLEN]; snprintf(before, sizeof before, "%s", ui->texts[TXT_UPTIME]);
  save("rn-uptime-a");
  run(1.1);
  CHECK(strcmp(before, ui->texts[TXT_UPTIME]), "uptime still %s", before);
  save("rn-uptime-b");

  // leave the app on the React Native page and come back: the same count
  desktop_phone(1, 1, 0);
  run(.2);
  CHECK(!ui->pictures[PIC_CANVAS].data, "hidden: the live slot is cleared");
  desktop_phone(1, 1, 1);
  run(.4);
  save("rn-11-back");
  press(PHONE_PAD_DOWN);   // Reset (the selection is Tap me again after coming back)
  press(PHONE_PAD_CROSS);
  native_taps(0);

  // L1 / R1 and Circle are the host's: they come as a page change, as a Cross on a tab does
  open_page(0);
  CHECK(!ui->pictures[PIC_CANVAS].data, "page 0: the live slot is cleared");
  desktop_event(EV_HELLO_TAP);
  open_page(1);
  save("rn-1");
  native_taps(1);

  desktop_stop();
  printf("hello hybrid: failures %d\n", fails);
  return fails ? 1 : 0;
}
