#include "app_gen.h"
#include "phone.h"
#include "portrait.h"
#include "input.h"
#include <string.h>
#ifdef RN_EMBED
// React Native on one page of a C app (embed.h): the app's own app.c has the entry points and calls these.
#include "embed.h"
#define app_init rn_embed_init
#define app_tick rn_embed_tick
#define app_event rn_embed_event
#endif

// One SDK worker owns the VM. Only the main loop touches the phone.
extern int rn_render(const char *, const char *, unsigned char *, char *, int);
#ifdef PIC_HD0
static unsigned char pixels[384 * 640];
static void display(const unsigned char *frame) {
  phone_picture(PIC_CANVAS, frame, 65536);
  for (int i = 0; i < 11; i++)
    phone_picture(PIC_HD0 + i, frame ? frame + 65536 + i * 16384 : NULL, 16384);
}
#else
static unsigned char pixels[131072];
static void display(const unsigned char *frame) {
  phone_portrait(PIC_CANVAS, PIC_TILE0, frame);
}
#endif
static char text[1024], message[1024];
static int busy, visible, editing, failed, keyboard;
static double next;
#ifdef RN_PAGING
static struct rn_input input = {.paging = 1};
#else
static struct rn_input input;
#endif
static const char *pending;
// runtime.cpp: the last render's frameSoon (weak: a client test's stand-in renderer needn't define it).
extern int rn_frame_soon(void) __attribute__((weak));
#ifdef INT_CIRCLE_APP
// Opt-in (the layout's screen(app, circle=True)): Circle goes back inside the app while its JS sets circleBack.
#include "circle.h"
extern int rn_circle_back(void);   // runtime.cpp: the last render's circleBack (read here only between renders)
static struct rn_circle circle;
static int circle_want;
static double busy_since;
static void circle_tick(double now) {
  int deliver,
      usable = visible && !failed && !(busy && now - busy_since > RN_CIRCLE_STUCK);
  if (rn_circle_step(&circle, now, usable, circle_want, rn_input_circle_held(&input), &deliver))
    phone_int(INT_CIRCLE_APP, circle.owned);
  input.circle = (uint8_t)deliver;
}
#endif
#ifdef RN_SETTLE
// Opt-in (RN_SETTLE=1): a static 512 x 1024 snapshot in the owned squares once the screen is quiet (settle.h). The
// provider comes from RN_SETTLE_PROVIDER, a header defining rn_settle_provider(); without one nothing extra runs.
#ifndef PIC_HD0
#error "RN_SETTLE needs the 384 x 640 layout: phonekit.portrait.screen(app, owned=True)"
#endif
#if defined(PHONE_JOB_WORKERS) && PHONE_JOB_WORKERS > 1
#error "RN_SETTLE reads the paint buffer from a job: it needs the one render worker"
#endif
#include "settle.h"
#if defined(RN_SETTLE_PROVIDER)
#include RN_SETTLE_PROVIDER   // (may also define RN_SETTLE_LINK: the struct owned_link * behind it)
#elif defined(FB_OWNED_PORTRAIT)
// The SDK's own transfer (phone_owned.h): whole snapshots to phoned, ready once its provider confirmed all eight.
#include "owned_link.h"
static struct owned_link rn_link;
#define RN_SETTLE_LINK (&rn_link)
static const struct owned_provider *rn_settle_provider(void) { return owned_link_init(&rn_link, &owned_link_phone); }
#else
static const struct owned_provider *rn_settle_provider(void) { return NULL; }
#endif
#ifdef RN_SETTLE_LINK
// no snapshots (no encoding work) while the host can't take them
static int rn_settle_usable(void) { return owned_link_usable(RN_SETTLE_LINK); }
#else
static int rn_settle_usable(void) { return 1; }
#endif
#ifndef RN_SETTLE_QUIET_S
#define RN_SETTLE_QUIET_S 1.0
#endif
#ifndef RN_SETTLE_QUIET_MAX_S
#define RN_SETTLE_QUIET_MAX_S 16.0
#endif
extern void rn_snapshot_square(unsigned char *out, int k);   // runtime.cpp, render worker only
static struct owned own;
static struct settle settle;
static unsigned char snapshot[OWNED_FRAME];
// Diagnostics for one hardware run (the app's log, no content): every switch between the 384 x 640 pictures and the
// 512 x 1024 squares, and why it went back.
static const char *settle_why = "start";
static unsigned settle_shown_mask;
static double settle_snap_at;
static int settle_off_said = -1;
static void settle_note(double now) {
  unsigned mask = own.mask;
  int usable = rn_settle_usable();
  if (usable != settle_off_said)
    phone_log(usable ? "owned: the host takes snapshots: 512 x 1024 once the screen is quiet"
                     : "owned: no snapshots from here (no host support yet): 384 x 640 pictures");
  settle_off_said = usable;
  if (mask == settle_shown_mask)
    return;
  if (mask == OWNED_ALL) {
    phone_log("owned: showing 512 x 1024 (snapshot taken %.0f ms ago)", (now - settle_snap_at) * 1000);
    settle_why = "lost by the host";
  } else if (settle_shown_mask == OWNED_ALL) {
    phone_log("owned: back to 384 x 640 (%s)", settle_why);
    settle_why = "lost by the host";
  }
  settle_shown_mask = mask;
}
static void *snap(void *gen) {
  for (int k = 0; k < OWNED_N; k++) {
    if (settle_stale(&settle, (unsigned)(uintptr_t)gen) || phone_job_cancelled())
      return NULL;
    rn_snapshot_square(snapshot + (size_t)k * OWNED_SQUARE, k);
  }
  return (void *)1;
}
static void snapped(void *result, int status, void *gen) {
  settle_done(&settle, (unsigned)(uintptr_t)gen, status == PHONE_JOB_DONE && result, snapshot);
}
#endif

#ifdef RN_EMBED
// runtime.cpp (weak: a client test's stand-in renderer needn't define them)
extern void rn_host_state(const char *json) __attribute__((weak));
extern const char *rn_outbox(void) __attribute__((weak));
static char state_next[RN_EMBED_STATE_MAX], state_job[RN_EMBED_STATE_MAX];
static int state_dirty = 1, state_long;
void rn_embed_state(const char *json) {
  if (!json || strlen(json) >= sizeof state_next) {
    if (!state_long)
      phone_log("React Native: state too long for RN_EMBED_STATE_MAX, ignored");
    state_long = 1;
    return;
  }
  if (!strcmp(json, state_next))
    return;
  strcpy(state_next, json);
  state_dirty = 1;
}
// After a render: what the JS sent, one rn_embed_message per line (main loop).
static void embed_deliver(void) {
  static char sent[4096];
  const char *out = rn_outbox ? rn_outbox() : NULL;
  if (!out || !*out)
    return;
  if (strlen(out) >= sizeof sent)
    phone_log("React Native: messages past %d bytes in one frame dropped", (int)sizeof sent - 1);
  snprintf(sent, sizeof sent, "%s", out);
  for (char *line = sent, *end; *line; line = end) {
    end = strchr(line, '\n');
    if (!end)
      end = line + strlen(line);   // (the last line cut short: still delivered)
    else
      *end++ = 0;
    rn_embed_message(line);
  }
  next = 0;   // the app's answer (its new state) shows on the next tick
}
#endif
static void *render(void *key) {
#ifdef RN_EMBED
  if (rn_host_state)
    rn_host_state(state_job);
#endif
  keyboard = rn_render(key, text, pixels, message, sizeof message);
  return NULL;
}
static void present(void *result, int status, void *arg) {
  busy = 0;
#ifdef RN_EMBED
  if (status == PHONE_JOB_DONE && keyboard >= 0)
    embed_deliver();
#endif
  // The app asked for its next frame now (frameSoon): skip the idle wait once.
  if (status == PHONE_JOB_DONE && rn_frame_soon && rn_frame_soon())
    next = 0;
#ifdef INT_CIRCLE_APP
  if (status == PHONE_JOB_DONE && visible && phone_live_picture_visible())
    circle_want = rn_circle_back();
#endif
  if (status != PHONE_JOB_DONE || keyboard == 2)
    return;
  if (keyboard < 0) {
    phone_log("React Native: %s", message);
    failed = 1;
    return;
  }
  if (!visible || !phone_live_picture_visible())
    return;
  display(pixels);
#ifdef RN_SETTLE
  settle_why = "new picture";
  settle_change(&settle, phone_now());
#endif
  if (keyboard) {
    editing = phone_text_input(APP_NAME, message, PHONE_TEXT_MAX) == 0;
    if (!editing)
      pending = "failed";
  }
}
void app_init(void) {
#ifdef RN_SETTLE
  owned_init(&own, rn_settle_provider(), NULL);
#ifdef RN_SETTLE_LINK
  owned_link_attach(RN_SETTLE_LINK, &own);
#endif
  settle_init(&settle, &own, RN_SETTLE_QUIET_S, RN_SETTLE_QUIET_MAX_S);
#endif
}
void app_event(int ev) {
  if (ev == PHONE_EV_TEXT && editing) {
    editing = 0;
    rn_input_reset(&input, 1);
    int result = phone_text_input_result(text, sizeof text);
    pending = result == PHONE_TEXT_OK          ? "draft"
              : result == PHONE_TEXT_CANCELLED ? "cancel"
                                               : "failed";
  }
}
#ifdef RN_SETTLE
static void live_tick(double now);
void app_tick(double now) {
  live_tick(now);
  int shown = visible && phone_live_picture_visible();
  if (!shown)
    settle_why = "closed";
  if (settle_tick(&settle, now, shown, !busy && !editing && !failed && !pending && rn_settle_usable())) {
    settle_snap_at = now;
    settle_started(&settle, phone_job(snap, (void *)(uintptr_t)settle.snap_gen, snapped));
  }
  if (settle_on(&settle))
    settle_note(now);
}
static void live_tick(double now) {
#else
void app_tick(double now) {
#endif
  if (!phone_live_picture_visible()) {
    if (visible)
      display(NULL);
    visible = 0;
#ifdef INT_CIRCLE_APP
    circle_want = 0;   // back on screen: the game's until the "open" render says otherwise
    circle_tick(now);
#endif
    return;
  }
#ifdef INT_CIRCLE_APP
  circle_tick(now);
#endif
  if (busy || editing || failed)
    return;
  if (!visible) {
    visible = 1;
    pending = "open";
    rn_input_reset(&input, 0);
  }
  if (!pending) {
    uint16_t held, pressed;
    int fresh = phone_pad_state(&held, &pressed);
    pending = rn_input_key(&input, now, fresh, held, pressed);
#ifdef INT_CIRCLE_APP
    circle_tick(now);   // (Circle let go: the game may have it back)
#endif
  }
#ifdef RN_SETTLE
  if (pending && strcmp(pending, "open")) {
    settle_why = "input";
    settle_input(&settle, now);
  }
  if (!pending && settle_busy(&settle))
    return;
#endif
#ifdef RN_EMBED
  if (!pending && now < next && !state_dirty)
    return;
  memcpy(state_job, state_next, sizeof state_job);   // (no render runs now: busy is clear)
#else
  if (!pending && now < next)
    return;
#endif
  if (phone_job(render, (void *)(pending ? pending : ""), present) > 0) {
    busy = 1;
#ifdef RN_EMBED
    state_dirty = 0;
#endif
#ifdef INT_CIRCLE_APP
    busy_since = now;
#endif
#ifdef RN_PAGING
    next = now + 3;
#else
    next = now + .1;
#endif
    pending = NULL;
  }
}
