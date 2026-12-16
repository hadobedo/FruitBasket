// fbstation.h - your own station on GTA VI's radio wheel (FruitBasket 0.2.9's phoned or newer, game 01.002.001).
//
//   fb_station *st; fb_station_desc d = { .slug = "myapp", .id = "main", .name = "My Radio", .flags = FB_STATION_PAD };
//   if (fb_station_open(&d, &st) == FB_STATION_OK) {
//       fb_station_song(st, "Song", "Artist", "~INPUT_SCRIPT_LT~ ~INPUT_SCRIPT_RT~ Skip");
//       for (;;) { fb_station_event ev; while (fb_station_poll(st, &ev) > 0) { ... } usleep(50000); }
//       fb_station_close(st);
//   }
//
// The station is made by the game's own station code (a copy of an unused game station, so it has the game's tracks
// and plays that station's sound), gets its own row on the wheel, its own name text and, if you ask, its own picture.
// Several apps can each have stations: they share one row table and one lock (docs/apps.md "Radio stations").
//
// Link fbstation.c (sdk/station.mk: FB_STATION_SRC) and kwrap.c (apps get it from app.mk; payloads: sdk/kwrap.mk and
// kwrap_enable() first thing in main). Use one thread for all calls on a station (any thread; open blocks for a
// second or two while the game makes the station).
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct fb_station fb_station;

#define FB_STATION_PAD        0x1   // report L2 / R2 / L3 while the wheel is open on this station
#define FB_STATION_BLANK_SONG 0x2   // hide the game's song title and artist lines under the name (your label says it)

typedef struct {
    const char *slug;    // your app's slug ("fruitymusic"); with id, it names the station: the same two, the same station
    const char *id;      // which of your stations ("main"); NULL: "main"
    const char *name;    // the name on the wheel (the first line of the label); UTF-8
    int32_t order;       // place on the wheel: 0 = after the game's stations; else the game's sort key (smaller = earlier)
    unsigned flags;      // FB_STATION_*
    void (*log)(const char *fmt, ...);   // where to log (phone_log, printf, ...); NULL: quiet
} fb_station_desc;

enum {
    FB_STATION_OK = 0,
    FB_STATION_NOGAME = -1,      // no game, the radio isn't loaded yet (try again in a few seconds), or the game closed
    FB_STATION_WRONG_GAME = -2,  // another game build than 01.002.001
    FB_STATION_OLDHOST = -3,     // phoned isn't running, or is older than FruitBasket 0.2.9 (needs data space and native calls)
    FB_STATION_FULL = -4,        // no room: the game's station list, the wheel's rows, or 16 stations in this game run
    FB_STATION_TAKEN = -5,       // the name is used by the game or by another running app (or another copy of yours)
    FB_STATION_FAILED = -6,      // the game didn't make the station (see the log); nothing is shown
    FB_STATION_BUSY = -7,        // another app held the stations' lock too long; try again
    FB_STATION_VERSION = -8,     // another app uses a different version of this library: update one of them
    FB_STATION_BAD = -9,         // bad arguments
    FB_STATION_ICON_TAKEN = -10, // (not returned any more: every station has its own picture)
};

// Make your station (or find it again: it's kept for the game's run) and show it on the wheel. *out is valid until
// fb_station_close. Blocks for up to a few seconds.
int fb_station_open(const fb_station_desc *d, fb_station **out);
// The whole label: UTF-8 with the game's ~n~ line breaks and ~INPUT_...~ button glyphs, up to 191 bytes (cut at a
// character, never inside a ~token~). The open wheel shows the change within about half a second.
int fb_station_label(fb_station *s, const char *text);
// The label as "name, title, artist", then an empty line and footer (any of them NULL or ""). '~' in title and artist
// shows as '-'; long texts are cut so the footer always fits.
int fb_station_song(fb_station *s, const char *title, const char *artist, const char *footer);
// The name used by fb_station_song (the label isn't changed until the next fb_station_song)
int fb_station_name(fb_station *s, const char *name);
// Your picture on the wheel: 256 x 256 BC7 in the texture's tiled order (65,536 bytes; phonekit's picture.bc7 makes
// it), NULL = none again (the plain picture). Each station has a texture of its own (the game loads it a moment after
// the first call; the row shows your picture once it's painted, has_icon says when), so every station's picture shows
// at once. Call it again with a new picture any time: it's painted in within a second. FB_STATION_FAILED: the game's
// picture catalog took no picture (see the log); the station stays, with the plain picture.
#define FB_STATION_ICON_BYTES 65536
int fb_station_icon(fb_station *s, const uint8_t *bc7);

// ---- what happens on the wheel ----
enum {
    FB_STATION_EV_TUNED = 1,     // the player's radio is on your station now
    FB_STATION_EV_UNTUNED,       // ... and not any more
    FB_STATION_EV_FOCUSED,       // the radio wheel is open on your station (highlighted or tuned)
    FB_STATION_EV_UNFOCUSED,     // the wheel closed or moved on
    FB_STATION_EV_NEXT,          // R2 on the wheel (FB_STATION_PAD)
    FB_STATION_EV_PREV,          // L2 on the wheel (FB_STATION_PAD)
    FB_STATION_EV_L3,            // L3 on the wheel (FB_STATION_PAD)
    FB_STATION_EV_GONE,          // the game closed: close this station; open it again when a game runs
};
typedef struct { int type; } fb_station_event;
// Call every 50 ms or so (it also keeps the label and picture in place): 1 = *ev filled, 0 = nothing new.
int fb_station_poll(fb_station *s, fb_station_event *ev);

typedef struct {
    uint32_t hash;       // the station's name hash (the game's GET_RADIO_STATION_NAME gives it)
    uint64_t object;     // the station's object in the game (for apps that play their own sound on it)
    int index;           // its place in the game's station list (-1: not in it)
    int on_wheel;        // 1: shown on the wheel
    int tuned;           // 1: the player's radio is on it
    int focused;         // 1: the wheel is open on it
    int tracks;          // tracks the game made for it (0 right after open; > 0 a moment later, else it stays silent)
    int has_icon;        // 1: your picture is in (on the wheel)
    int song_blanked;    // 1: FB_STATION_BLANK_SONG is working
    uint64_t icon_key;   // your picture's texture key (fb_station_icon_key): a phone image with TiledTextureId
                         // "fbst_<slug>_<id>" shows the same picture while it's in
} fb_station_state;
int fb_station_state_get(fb_station *s, fb_station_state *st);

// Hide your station (the game keeps it for its run: opening it again shows it again), take its row, name and picture
// out. Frees s.
void fb_station_close(fb_station *s);

const char *fb_station_err(int st);
uint32_t fb_station_hash(const char *slug, const char *id);   // the station's hash: joaat("fb.<slug>.<id>")
// The key of the station's own picture texture: the game's texture key of the name "fbst_<slug>_<id>" (lower case; id
// NULL: "main"), as phonekit's picture.station_key(slug, id) and a TiledTextureId of that name in a phone screen.
uint64_t fb_station_icon_key(const char *slug, const char *id);
