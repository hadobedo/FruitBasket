// phone_owned.h - owned portrait snapshots from an app (experimental, opt-in). Only with -DFB_OWNED_PORTRAIT
// (APP_CFLAGS += -DFB_OWNED_PORTRAIT); without it client.c has none of this and sends nothing new.
//
// One snapshot = PHONE_OWNED_BYTES: eight 256 x 256 BC7 tiles, rows of squares from the top (owned_surface.h). The
// SDK keeps its own copy, sends it to phoned a few chunks per pass (never waiting on the socket) and says ready only
// once the host's provider confirmed all eight tiles of this very snapshot, for this registration, while the app's
// screen is on the phone. Nothing goes to a host without PH_CAP_OWNED (phone_owned_submit: PHONE_OWNED_E_OLDHOST).
//
// The SDK cancels the snapshot by itself (ready drops at once, the host is told) when the app's screen leaves the
// phone, the game process changes, the host drops the app, or the app stops. A new registration of the app (a new
// token: phone_variant, a requirement) sends the same bytes again if the screen is still up; status().why says
// which. Submit again after a cancel. Call these from app_init / app_tick / app_event only (client.c's thread).
#pragma once
#ifdef FB_OWNED_PORTRAIT
#include <stddef.h>
#include <stdint.h>

#define PHONE_OWNED_TILES 8
#define PHONE_OWNED_TILE_BYTES 65536u                             // one 256 x 256 BC7 square
#define PHONE_OWNED_BYTES (PHONE_OWNED_TILES * PHONE_OWNED_TILE_BYTES)
#define PHONE_OWNED_ALL 0xFFu

// phone_owned_submit's errors (nothing sent)
#define PHONE_OWNED_E_OLDHOST (-1)   // the host has no PH_CAP_OWNED (or hasn't said yet)
#define PHONE_OWNED_E_NOAPP   (-2)   // not registered with the host
#define PHONE_OWNED_E_ARG     (-3)   // NULL, or size != PHONE_OWNED_BYTES
#define PHONE_OWNED_E_HIDDEN  (-4)   // the app's screen isn't on the phone (phone_shown() != 1)
#define PHONE_OWNED_E_STOPPED (-5)   // the app is stopping

// status.state (owned_surface_client.h's ows_client_state)
enum { PHONE_OWNED_IDLE = 0, PHONE_OWNED_SENDING, PHONE_OWNED_WAITING, PHONE_OWNED_READY, PHONE_OWNED_FAILED,
       PHONE_OWNED_CANCELLING };
// status.route: can a snapshot go now?
enum { PHONE_OWNED_ROUTE_OFF = 0,     // no: not registered, or the host has no PH_CAP_OWNED (show the fallback)
       PHONE_OWNED_ROUTE_HIDDEN,      // not now: the app's screen isn't on the phone
       PHONE_OWNED_ROUTE_ON };        // yes
// status.why: what ended the last snapshot (0 while one is going)
enum { PHONE_OWNED_WHY_NONE = 0, PHONE_OWNED_WHY_APP,   // phone_owned_cancel
       PHONE_OWNED_WHY_HIDDEN,        // the screen left the phone (or the host dropped the app)
       PHONE_OWNED_WHY_GAME,          // another game process
       PHONE_OWNED_WHY_STOP,          // the app is stopping
       PHONE_OWNED_WHY_HOST };        // the host lost the cap, went silent or refused it (code says more)
// status.code when FAILED (owned_surface.h's ows_code)
enum { PHONE_OWNED_C_OK = 0, PHONE_OWNED_C_NOSTAGE, PHONE_OWNED_C_BAD, PHONE_OWNED_C_HASH, PHONE_OWNED_C_REFUSED,
       PHONE_OWNED_C_LOST, PHONE_OWNED_C_NOHOST };

struct phone_owned_status {
    uint32_t snapshot;   // the latest phone_owned_submit's id (0: none yet); the same while the SDK sends it again
    int state;           // PHONE_OWNED_*
    int route;           // PHONE_OWNED_ROUTE_*
    int why;             // PHONE_OWNED_WHY_*
    int32_t code;        // PHONE_OWNED_C_*
    uint8_t ready;       // tiles confirmed (PHONE_OWNED_ALL only when phone_owned_ready(snapshot))
    int chunks;          // chunks the host has of this send (of 128)
};

int phone_owned_supported(void);                          // 1: route ON or HIDDEN (the host can take snapshots)
int phone_owned_submit(const void *tiles, size_t size);   // > 0: its id. The same bytes as the current one: its id again
int phone_owned_ready(uint32_t snapshot);                 // 1 only while that snapshot shows (all eight confirmed)
void phone_owned_cancel(void);                            // stop showing it (ready drops now)
void phone_owned_status(struct phone_owned_status *out);
#endif
