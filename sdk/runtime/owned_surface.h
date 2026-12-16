// owned_surface.h - static owned portrait snapshots, app -> host (experimental, opt-in, PH_CAP_OWNED hosts).
//
// One snapshot = OWS_TILES (8) BC7 tiles of 256 x 256 (OWS_TILE_BYTES each, rows of squares from the top, as
// sdk/react-native/owned.h's OWNED_FRAME). The app sends it to phoned, phoned hands the complete, checked bytes to a
// provider (the piece that would fill the game's fruitbasket_s0..7 dictionaries), and only says READY once the provider
// confirms it holds them. Receiving every byte is not readiness.
//
// Messages (UDP on 127.0.0.1 like every PH_ message, little endian, the app's own slug + registration token):
//   BEGIN  (app)  snapshot gen, its shape and a hash per tile. Sent first, then again as the status poll / keepalive.
//                 A newer gen replaces the app's older one (released at once). The same gen again: just a STATUS.
//   CHUNK  (app)  OWS_CHUNK bytes of one tile (PH_CHUNK: the SDK's picture chunk; fits phoned's receive buffer).
//                 Any order, any repeats: the host keeps a bitmap and ignores what it already has.
//   CANCEL (app)  drop gen (the phone closed, the app stops). Repeated until a STATUS answers it.
//   STATUS (host) the gen's state and which chunks arrived (have), and the tiles the provider confirmed (ready). seq
//                 grows with every status the host sends: an older one arriving late is ignored.
// The host keeps at most OWS_HOST_STAGES snapshots (one per app), each in a fixed OWS_BYTES buffer: no allocation.
// Apps send at most OWS_BURST chunks per tick (never waiting on the socket), so one snapshot is a few ticks.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "proto.h"

#define OWS_TILES        8
#define OWS_TILE_W       256
#define OWS_TILE_H       256
#define OWS_FMT_BC7      0x62                          // as ph_reg.pic_fmt
#define OWS_TILE_BYTES   65536u                        // 256 x 256 BC7
#define OWS_BYTES        (OWS_TILES * OWS_TILE_BYTES)  // 512 KiB
#define OWS_CHUNK        PH_CHUNK
#define OWS_TILE_CHUNKS  ((int)(OWS_TILE_BYTES / OWS_CHUNK)) // 16
#define OWS_CHUNKS       (OWS_TILES * OWS_TILE_CHUNKS) // 128
#define OWS_ALL          ((1u << OWS_TILES) - 1)

struct ph_own_begin { struct ph_hdr h; uint32_t gen; uint8_t tiles, fmt; uint16_t tile_w, tile_h, chunk;
                      uint32_t tile_bytes, flags; uint32_t hash[OWS_TILES]; };
struct ph_own_chunk { struct ph_hdr h; uint32_t gen; uint8_t tile, idx, pad[2]; uint32_t n, pad2; uint8_t data[OWS_CHUNK]; };
struct ph_own_cancel { struct ph_hdr h; uint32_t gen, pad; };
struct ph_own_status { struct ph_hdr h; uint32_t gen, seq; uint8_t state, ready, pad[2]; int32_t code;
                       uint32_t have[OWS_CHUNKS / 32]; };

enum ows_state {
    OWS_S_NONE = 0,     // the host has no such gen (never seen, or released)
    OWS_S_RECEIVING,    // chunks still missing (have says which)
    OWS_S_PROVIDING,    // every byte in and checked, with the provider, not confirmed yet
    OWS_S_BUSY,         // waiting: the provider said busy (host retries), or no free stage (code OWS_C_NOSTAGE; app retries BEGIN)
    OWS_S_READY,        // the provider confirmed all eight tiles
    OWS_S_FAILED,       // final for this gen (code says why)
    OWS_S_CANCELLED,    // the answer to CANCEL
    OWS_S_STALE,        // a gen older than the host's current one for this app
    OWS_S_NOAPP,        // no registered app with this slug + token
};
enum ows_code { OWS_C_OK = 0, OWS_C_NOSTAGE, OWS_C_BAD, OWS_C_HASH, OWS_C_REFUSED, OWS_C_LOST, OWS_C_NOHOST };

#define OWS_HOST_IDLE_S 5.0   // the host drops a snapshot whose app it hasn't heard from for this long

// The messages' sizes: every one fits phoned's receive buffer (host.c net_poll: a ph_pic and 64 bytes).
_Static_assert(sizeof(struct ph_own_chunk) <= sizeof(struct ph_pic) + 64, "a chunk fits phoned's receive buffer");
_Static_assert(sizeof(struct ph_own_begin) <= sizeof(struct ph_pic), "begin fits");
_Static_assert(sizeof(struct ph_own_status) <= sizeof(struct ph_pic), "status fits");
_Static_assert(OWS_TILE_BYTES % OWS_CHUNK == 0 && OWS_CHUNKS % 32 == 0, "whole chunks");
_Static_assert(OWS_CHUNKS == 128 && OWS_TILES <= 8, "bitmaps: 4 x u32, ready: u8");

static inline uint32_t ows_hash(const uint8_t *p, size_t n) {   // FNV-1a
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}
static inline int ows_newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }
static inline void ows_hdr(struct ph_hdr *h, int type, size_t len, const char *slug, uint32_t token) {
    size_t i = 0;
    *h = (struct ph_hdr){0};
    h->type = (uint8_t)type; h->ver = PH_VER; h->len = (uint16_t)len; h->token = token;
    for (; slug && slug[i] && i < sizeof h->slug - 1; i++) h->slug[i] = slug[i];
}
