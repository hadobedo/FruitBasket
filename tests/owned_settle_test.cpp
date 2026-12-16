// Driver for tests/owned_settle_test.py: the real sdk/react-native/client.c built with RN_SETTLE (settle.h + owned.h)
// on the real desktop SDK (sdk/desktop/phone.c, jobs.h worker), with the provider timing model
// (owned_settle_provider.c). Black box: it sees only what the host would (INT_OWNED_READY, the names, the pictures) and
// the provider's dictionaries.
//
// Two builds:
//   OWNED_SETTLE_STUB  a stand-in for runtime.cpp: rn_render paints from three 512 x 1024 frames (T3 desktop captures
//                      when given, else made up). Live updates without input are possible here (update()).
//   otherwise          included at the end of sdk/react-native/runtime.cpp (RN_TEST_DRIVER): real Hermes, the real
//                      painter and rn_snapshot_square. Input only (the example app has no timers).
// argv[1]: "provider" (client built with RN_SETTLE_PROVIDER) or "none" (RN_SETTLE, no provider). Stub: argv[2..4]
// frame files or "-".
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
extern "C" {
#include "phone_desktop.h"
}
#ifdef OWNED_SETTLE_STUB
#include "app_gen.h"
#endif
#define N_SQ 8
#define SQ 65536
#define HD_BYTES (384 * 640)
static const int name_text[N_SQ] = {TXT_FRUITBASKET_S0, TXT_FRUITBASKET_S1, TXT_FRUITBASKET_S2, TXT_FRUITBASKET_S3,
                                    TXT_FRUITBASKET_S4, TXT_FRUITBASKET_S5, TXT_FRUITBASKET_S6, TXT_FRUITBASKET_S7};
extern "C" {
struct pm_view { unsigned puts, submits, retires, drops; int free_entries, idle, alive[N_SQ]; const unsigned char *bytes[N_SQ]; };
void pm_get(struct pm_view *v);
void pm_set(int free_entries, int icons_pending);
void __real_rn_snapshot_square(unsigned char *out, int k);
void __wrap_rn_snapshot_square(unsigned char *out, int k);
int phone_pad_state(uint16_t *held, uint16_t *pressed);
}

// ---- the paint: what the next snapshot or picture would hold ----
#ifdef OWNED_SETTLE_STUB
static std::vector<unsigned char> frames[3];
static int page;                       // render worker only
static unsigned version;               // render worker only
static std::atomic<int> painted{0};    // page * 65536 + version of the paint rn_render left
static std::atomic<int> want_update{0}, bump_on_open{0};
static void native_of(int p, unsigned v, unsigned char *out) {
  memcpy(out, frames[p].data(), N_SQ * SQ);
  for (int k = 0; k < N_SQ; k++) memcpy(out + k * SQ + SQ - 16, &v, sizeof v);   // every square changes with v
}
static void hd_of(int p, unsigned v, unsigned char *out) {
  const unsigned char *f = frames[p].data();
  for (int i = 0; i < HD_BYTES; i++) out[i] = f[(i * 2) % (N_SQ * SQ)] ^ (unsigned char)(v * 37 + p);
}
extern "C" int rn_render(const char *key, const char *, unsigned char *out, char *, int) {
  if (!strcmp(key, "open")) version += bump_on_open.exchange(0);
  else if (!strcmp(key, "right")) page = (page + 1) % 3;
  else if (!strcmp(key, "left")) page = (page + 2) % 3;
  else if (!strcmp(key, "up") || !strcmp(key, "down")) version++;
  else if (!*key && want_update.exchange(0)) version++;
  else return 2;
  painted = page * 65536 + (int)version;
  hd_of(page, version, out);
  return 0;
}
static unsigned char stub_square[N_SQ * SQ];
extern "C" void rn_snapshot_square(unsigned char *out, int k) {
  int p = painted.load();
  native_of(p / 65536, (unsigned)(p % 65536), stub_square);
  memcpy(out, stub_square + k * SQ, SQ);
}
static void paint_hd(unsigned char *out) { int p = painted.load(); hd_of(p / 65536, (unsigned)(p % 65536), out); }
static void paint_square(unsigned char *out, int k) {
  static unsigned char all[N_SQ * SQ];
  int p = painted.load();
  native_of(p / 65536, (unsigned)(p % 65536), all);
  memcpy(out, all + k * SQ, SQ);
}
static const bool stub = true;
#else
static void paint_hd(unsigned char *out) { encodeHD(out, nullptr); }
static void paint_square(unsigned char *out, int k) { encodeSquare(out, k % 2 * 256, k / 2 * 256, 256); }
static const bool stub = false;
#endif

// ---- snapshot calls, and a gate that holds the snapshot job inside one square ----
static std::atomic<unsigned> sq_calls{0}, snap_starts{0};
static std::atomic<double> sim_now{0}, last_snap_start{-1};
static std::mutex gate_m;
static std::condition_variable gate_cv;
static int gate_at = -1, gate_hit, gate_open;
extern "C" void __wrap_rn_snapshot_square(unsigned char *out, int k) {
  sq_calls++;
  if (!k) { snap_starts++; last_snap_start = sim_now.load(); }
  std::unique_lock<std::mutex> l(gate_m);
  if (k == gate_at) {
    gate_hit = 1;
    gate_cv.notify_all();
    gate_cv.wait(l, [] { return gate_open; });
    gate_at = -1;
  }
  l.unlock();
  __real_rn_snapshot_square(out, k);
}
static void gate_arm(int k) { std::lock_guard<std::mutex> l(gate_m); gate_at = k; gate_hit = gate_open = 0; }
static void gate_release() { std::lock_guard<std::mutex> l(gate_m); gate_open = 1; gate_cv.notify_all(); }
static bool gate_reached() { std::lock_guard<std::mutex> l(gate_m); return gate_hit; }

static uint16_t pad_next;
extern "C" int phone_pad_state(uint16_t *held, uint16_t *pressed) {
  if (held) *held = 0;
  if (pressed) *pressed = pad_next;
  pad_next = 0;
  return 1;
}

// ---- stepping, with the invariants checked after every tick ----
static double now_s;
static int fails;
static std::string scenario;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %.2f [%s] %s: ", now_s, scenario.c_str(), #c); \
  fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
#define R(...) do { printf(__VA_ARGS__); putchar('\n'); fflush(stdout); } while (0)

static unsigned char shown_hd[HD_BYTES], prev_hd[HD_BYTES], static_hd[HD_BYTES];
static int have_prev_hd, prev_mask, ahead_last;
static double last_change = 0;   // the last tick a different live picture appeared, or a press
static unsigned shows, static_ticks, ahead_ticks, stale_squares, mask_ever, names_ever;
static double last_show_at = -1;

static int displayed(unsigned char *out) {
  const struct desktop_screen *s = desktop_screen();
  if (!s->pictures[PIC_CANVAS].data) return 0;
  memcpy(out, s->pictures[PIC_CANVAS].data, 65536);
  for (int i = 0; i < 11; i++) {
    if (!s->pictures[PIC_HD0 + i].data) return 0;
    memcpy(out + 65536 + i * 16384, s->pictures[PIC_HD0 + i].data, 16384);
  }
  return 1;
}
static unsigned mask_now() { return (unsigned)desktop_screen()->ints[INT_OWNED_READY]; }

static void check_tick() {
  const struct desktop_screen *s = desktop_screen();
  unsigned mask = mask_now();
  pm_view v;
  pm_get(&v);
  mask_ever |= mask;
  for (int k = 0; k < N_SQ; k++) if (s->texts[name_text[k]][0]) names_ever |= 1u << k;
  int have = displayed(shown_hd);
  if (have && have_prev_hd && memcmp(shown_hd, prev_hd, HD_BYTES)) {
    last_change = now_s;
    // a new live frame never appears while the squares cover it: the mask clears in the same tick
    CHECK(mask == 0, "live picture changed with mask %02x", mask);
  }
  if (have) { memcpy(prev_hd, shown_hd, HD_BYTES); have_prev_hd = 1; }
  for (int k = 0; k < N_SQ; k++)
    if (mask & (1u << k)) {
      char name[24];
      snprintf(name, sizeof name, "fruitbasket_s%d", k);
      CHECK(!strcmp(s->texts[name_text[k]], name), "bit %d without its name", k);
      CHECK(v.alive[k], "bit %d without a dictionary", k);
    }
  // the render worker may have painted a frame the main loop hasn't presented yet: then the squares and the live
  // pictures are equally behind, and the next tick (which presents it) must clear the mask
  if (ahead_last) CHECK(mask != 0xFF, "squares still up a tick after a newer frame was painted");
  ahead_last = 0;
  if (mask == 0xFF) {
    static_ticks++;
    CHECK(have, "squares up without live pictures");
    if (prev_mask != 0xFF) { memcpy(static_hd, shown_hd, HD_BYTES); shows++; last_show_at = now_s; }
    CHECK(!memcmp(static_hd, shown_hd, HD_BYTES), "live pictures moved under the squares");
    static unsigned char hd[HD_BYTES], sq[SQ];
    paint_hd(hd);
    if (memcmp(hd, shown_hd, HD_BYTES)) { ahead_ticks++; ahead_last = 1; }
    else
      for (int k = 0; k < N_SQ; k++) {
        paint_square(sq, k);
        if (memcmp(sq, v.bytes[k], SQ)) { stale_squares++; CHECK(0, "square %d isn't the displayed frame's", k); }
      }
  }
  prev_mask = (int)mask;
}
static void step(unsigned ms = 20, bool wait = true) {
  now_s += ms / 1000.0;
  sim_now = now_s;
  desktop_advance(ms);
  if (wait) CHECK(desktop_wait_jobs(20000) == 0, "worker idle");
  check_tick();
}
static void run(double s) { for (int n = (int)(s * 50 + .5); n--;) step(); }
static bool until_mask(unsigned m, double limit) {
  for (int n = 0; n < limit * 50; n++) { if (mask_now() == m) return true; step(); }
  return mask_now() == m;
}
static void press(uint16_t b, bool wait = true) { pad_next = b; last_change = now_s + .02; step(20, wait); }
#ifdef OWNED_SETTLE_STUB
static void update() { want_update = 1; }
#endif
static int orphans() {
  pm_view v;
  pm_get(&v);
  int n = 0;
  for (int k = 0; k < N_SQ; k++) n += v.alive[k];
  return v.idle ? n : -1;
}
static pm_view pmv() { pm_view v; pm_get(&v); return v; }

static int no_provider() {
  scenario = "no-provider";
  desktop_phone(1, 1, 1);
  run(5);
  for (int i = 0; i < 6; i++) { press(i % 2 ? PHONE_PAD_DOWN : PHONE_PAD_RIGHT); run(.3); }
  run(5);
#ifdef OWNED_SETTLE_STUB
  update();
  run(4);
#endif
  desktop_phone(1, 1, 0);
  run(1);
  desktop_phone(1, 1, 1);
  run(5);
  pm_view v = pmv();
  R("no provider: %u snapshot squares encoded, %u provider calls, ready bits ever %02x, names ever %02x", sq_calls.load(),
    v.puts + v.drops, mask_ever, names_ever);
  CHECK(sq_calls == 0 && v.puts == 0 && v.drops == 0 && mask_ever == 0 && names_ever == 0, "no extra work");
  desktop_stop();
  return fails ? 1 : 0;
}

int main(int argc, char **argv) {
#ifdef OWNED_SETTLE_STUB
  for (int i = 0; i < 3; i++) {
    frames[i].resize(N_SQ * SQ);
    FILE *f = argc > 2 + i && strcmp(argv[2 + i], "-") ? fopen(argv[2 + i], "rb") : nullptr;
    if (!f || fread(frames[i].data(), 1, N_SQ * SQ, f) != N_SQ * SQ)
      for (size_t j = 0; j < frames[i].size(); j++) frames[i][j] = (unsigned char)(j * 2654435761u >> (8 + i * 3));
    if (f) fclose(f);
  }
#endif
  setvbuf(stdout, nullptr, _IOLBF, 0);
  bool provider = argc > 1 && !strcmp(argv[1], "provider");
  R("mode: %s runtime, %s", stub ? "fixture" : "real React Native", provider ? "provider model" : "no provider");
  desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_LIVE | PH_CAP_LIVE_PAGE | PH_CAP_LIVE_VISIBLE | PH_CAP_COMMIT_64K | PH_CAP_PAD);
  pm_set(16, 0);   // the surfaces proof: 24 free entries, 8 taken by home icons
  desktop_start();
  if (!provider) return no_provider();

  // 1. Open, then idle: the snapshot starts once the screen has been quiet for 1 s, and shows when all eight are in.
  scenario = "1-idle";
  desktop_phone(1, 1, 1);
  step();
  double opened = now_s;
  CHECK(until_mask(0xFF, 10), "static after opening");
  R("1 idle: snapshot started %.2f s after the last change, squares up %.2f s after it (%u squares encoded)",
    last_snap_start - last_change, last_show_at - last_change, sq_calls.load());
  CHECK(last_snap_start - last_change >= 1.0 - 1e-6 && last_snap_start - last_change <= 1.1, "1 s quiet");
  CHECK(last_show_at - last_change <= 1.1 + 8 * 0.2 + 0.2, "shown once the provider has all eight");
  CHECK(last_change - opened < 0.2, "the open frame was the last change");
  run(2);

  // 2. Input from static: mask 0 in the press's own tick, nothing published while the presses keep coming.
  scenario = "2-input";
  pm_view a = pmv();
  unsigned starts = snap_starts;
  press(PHONE_PAD_DOWN);
  bool cleared = mask_now() == 0;
  for (int i = 0; i < 11; i++) { run(.1); press(PHONE_PAD_DOWN); }
  pm_view b = pmv();
  R("2 input: mask 0 in the press's tick: %s; during 12 presses: %u snapshots, %u submits",
    cleared ? "yes" : "NO", snap_starts - starts, b.submits - a.submits);
  CHECK(cleared, "fallback at once");
  CHECK(snap_starts == starts && b.submits == a.submits, "no publishing while busy");
  CHECK(until_mask(0xFF, 10), "static again");
  run(1);

  // 3. A snapshot that finishes in the tick before an input: its completion is stale and never used.
  scenario = "3-stale-completion";
  press(PHONE_PAD_RIGHT);
  starts = snap_starts;
  while (snap_starts == starts && now_s < 1e4) step();   // the job ran in this tick's wait; done comes next tick
  a = pmv();
  press(PHONE_PAD_LEFT);   // done is delivered first in this pass, then the press reverts it
  run(.5);
  b = pmv();
  R("3 stale completion: puts %u, submits %u after an input in the done's tick", b.puts - a.puts, b.submits - a.submits);
  CHECK(b.puts == a.puts && b.submits == a.submits, "completed but stale snapshot dropped");
  CHECK(until_mask(0xFF, 10), "static again");
  run(1);

  // 4. An input while the job is inside square 3: it stops before square 4 and nothing goes to the provider.
  scenario = "4-cancel-mid-job";
  press(PHONE_PAD_RIGHT);
  gate_arm(3);
  for (int n = 0; !gate_reached() && n < 500; n++) step(20, false);
  CHECK(gate_reached(), "job inside square 3");
  unsigned calls = sq_calls;
  a = pmv();
  press(PHONE_PAD_DOWN, false);   // gen bumps, the job is cancelled; its render waits behind it
  CHECK(mask_now() == 0, "mask 0");
  gate_release();
  CHECK(desktop_wait_jobs(20000) == 0, "worker idle");
  step();
  b = pmv();
  R("4 cancel mid-job: %u squares encoded after the input (job stopped), puts %u", sq_calls - calls, b.puts - a.puts);
  CHECK(sq_calls == calls && b.puts == a.puts, "cancelled job left no work");
  // the same, with the input landing inside the last square: the job returns complete but its gen is old
  press(PHONE_PAD_RIGHT);
  gate_arm(7);
  for (int n = 0; !gate_reached() && n < 500; n++) step(20, false);
  a = pmv();
  press(PHONE_PAD_LEFT, false);
  gate_release();
  CHECK(desktop_wait_jobs(20000) == 0, "worker idle");
  step();
  run(.5);
  b = pmv();
  R("  input inside the last square: puts %u", b.puts - a.puts);
  CHECK(b.puts == a.puts, "stale completion dropped");
  CHECK(until_mask(0xFF, 10), "static again");
  run(1);

  // 5. Hidden mid-publish, and again while the job runs, then reopened: no square from before the close ever shows,
  // and every dictionary is released without a sweep.
  scenario = "5-close-reopen";
  press(PHONE_PAD_RIGHT);
  starts = snap_starts;
  while (snap_starts == starts && now_s < 1e4) step();
  for (int n = 0; __builtin_popcount(mask_now()) < 3 && n < 200; n++) step();
  unsigned bits = mask_now();
  desktop_phone(1, 1, 0);
  step();
  CHECK(mask_now() == 0, "mask 0 at once on close");
  run(2.5);
  int left = orphans();
  R("5 hidden mid-publish (%d of 8 in): mask 0 at once, dictionaries left once the provider is idle: %d",
    __builtin_popcount(bits), left);
  CHECK(left == 0, "every square released");
#ifdef OWNED_SETTLE_STUB
  bump_on_open = 1;   // the content changed while away
#endif
  desktop_phone(1, 1, 1);
  CHECK(until_mask(0xFF, 10), "static after reopening");
  run(1);
  // hide while the job is inside square 2, reopen (new content), then let the old job finish
  press(PHONE_PAD_DOWN);
  gate_arm(2);
  for (int n = 0; !gate_reached() && n < 500; n++) step(20, false);
  a = pmv();
  desktop_phone(1, 1, 0);
  step(20, false);
#ifdef OWNED_SETTLE_STUB
  bump_on_open = 1;
#endif
  desktop_phone(1, 1, 1);
  step(20, false);
  gate_release();
  CHECK(desktop_wait_jobs(20000) == 0, "worker idle");
  step();
  b = pmv();
  CHECK(b.puts == a.puts, "pre-close snapshot never put");
  CHECK(until_mask(0xFF, 10), "static after reopening");
  R("  hidden while the job ran, reopened: old snapshot put %u times; static again showing the new frame", b.puts - a.puts);
  run(1);

#ifdef OWNED_SETTLE_STUB
  // 6. Changes without input: a change in the static view clears the mask in the tick the new frame shows (checked
  // every tick); periodic changes back off; streaming never publishes; calm brings the 1 s quiet back.
  scenario = "6-change";
  update();
  run(.2);
  CHECK(mask_now() == 0, "mask 0 after a change");
  CHECK(until_mask(0xFF, 10), "static again");
  run(1);
  run(10);   // from the 1 s quiet time
  scenario = "6-periodic-2.5s";
  a = pmv();
  starts = snap_starts;
  unsigned shows0 = shows;
  for (int i = 0; i < 16; i++) { update(); run(2.5); }
  b = pmv();
  unsigned periodic = snap_starts - starts;
  R("6 a change every 2.5 s for 40 s: %u snapshots, %u submits, %u shows", periodic, b.submits - a.submits, shows - shows0);
  CHECK(periodic >= 1 && periodic <= 3, "backoff bounds the wasted publishes");
  scenario = "6-streaming-0.4s";
  a = pmv();
  starts = snap_starts;
  for (int i = 0; i < 50; i++) { update(); run(.4); }
  b = pmv();
  R("  a change every 0.4 s for 20 s: %u snapshots, %u submits; dictionaries left %d", snap_starts - starts,
    b.submits - a.submits, orphans());
  CHECK(snap_starts == starts && b.submits == a.submits, "nothing while streaming");
  CHECK(orphans() == 0, "nothing held while live");
  scenario = "6-backed-off";
  starts = snap_starts;
  double prev_change = last_change, gap;
  while (snap_starts == starts && now_s - prev_change < 40) step();
  gap = last_snap_start - prev_change;
  R("  then quiet: the next snapshot %.2f s after the last change (backed off, at most 16 s)", gap);
  CHECK(gap > 1.5 && gap <= 16.1, "backed off, bounded");
  CHECK(until_mask(0xFF, 10), "static");
  run(30);   // a long calm static period: the quiet time halves back to 1 s
  scenario = "6-recovered";
  update();
  starts = snap_starts;
  run(.2);
  prev_change = last_change;
  while (snap_starts == starts && now_s - prev_change < 40) step();
  gap = last_snap_start - prev_change;
  R("  after 30 s static: one change, next snapshot %.2f s after it", gap);
  CHECK(gap < 1.1, "quiet back to 1 s");
  CHECK(until_mask(0xFF, 10), "static");
#endif

  scenario = "end";
  desktop_stop();
  pm_view fin = pmv();
  R("totals: %u squares encoded, %u snapshots, %u shows, %u static ticks checked square by square, %u with a newer paint "
    "pending, %u stale squares; provider: %u submits, %u retires; failures %d",
    sq_calls.load(), snap_starts.load(), shows, static_ticks, ahead_ticks, stale_squares, fin.submits, fin.retires, fails);
  return fails ? 1 : 0;
}
