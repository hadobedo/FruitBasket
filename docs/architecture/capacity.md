# More than 8 apps: how phoned decides

This is for developers. It covers the host side of the 0.3.0 capacity work: what limits how many apps run, where each one goes on the home screen, and what the store is told. The rules live in [capacity.h](../../sdk/runtime/capacity.h), which has no game memory, files or sockets. [host.c](../../sdk/runtime/host.c) drives it. [capacity_test.py](../../tests/capacity_test.py) checks it.

**The default limit is 18 (0.3.7; 8 before).** It is 18 on the two-page home screen (an empty `phoned/eight_apps` puts it back to 8): page 1's room after the game's own apps (2 next to GTA VI's 14) plus page 2's 16 tiles, never a fifth row. It is 16 until the game's app count is known, and 16 with a mixer that carries 16 audio slots (0.3.3 and older). The three-page trial ended in a confirmed kernel panic during game load, so that screen is never served and its old switch (`phoned/apps16`) is ignored. The three-page parts below document the experiment.

## The limits, by name

`PH_MAXAPPS` in proto.h stays 8. Older apps, hosts and mixers were built with it, and nothing on the wire carries it. Each resource now has its own name:

| Name | Value | What it bounds |
|---|---|---|
| `CAP_TABLE` | 18 | phoned's app table (`A[]`, staged registrations, list rows). host.c calls it `NAPPS`. |
| `CAP_LEGACY` | 8 | Apps at once with `phoned/eight_apps`, or until the home screen has its pages, the store included |
| `CAP_GRID` | 8 | Page 1's table of our entries (`GTAB`, CTL+0x340). Past it are the card's handles. Never written past 8. |
| `CAP_ICONS` | 18 | Painted icon slots (`ot_area` in owntex.c/.asm). One per app slot. An icon area a smaller host reserved keeps its count (8 or 16) for that game. |
| `CAP_TILES` | 16 | Page 2's tiles (`HP_SLOTS`), 4 rows of 4. |
| `CAP_TILES3` | 8 | The three-page screen's tiles (never served), or page 2 as an 8-tile host served it this game. |
| `CAP_SEEN` | 32 | Screens the game showed this session (`g_seen`), one per distinct app |
| `CAP_GOBJ` | 32 | Home grid entry objects made this session (`GO[]`), one per distinct app id |
| `AUDIO_V4_APPS` | 8 | Slots a v4 mixer reads (audio_proto.h, owned by the audio work) |

## The active limit

`cap_limit()` gives more than 8 only when all of these hold. Otherwise it gives 8 and says why:

1. `phoned/eight_apps` doesn't exist (an empty file there puts it back to 8; the store has no switch for it). Reason word: `setting`.
2. The mixer heard isn't a v4 one, per `audio_host_version()`: `audio`. No mixer heard doesn't hold apps back (audiod can connect late, or not at all): they get sound once a v5 one is.
3. Home screen pages are on and didn't fail this game: `pages`.
4. This game has loaded its home screen with pages: `home` if it hasn't yet. (`layout` came from 0.3.1 and older.)

A lower limit never stops a running app. It only turns new ones away. That covers the limit dropping mid-game (mixer replaced by an older one, switch turned off, the game restarted without the three-page screen).

## Admission

`cap_admit(used, store_in, is_store, limit)`:

- No room means `full`. The reason the limit is low goes in the `limit` line of the status file.
- **The store always gets a slot.** While FruitBasket isn't registered, other apps leave one free for it. You can always open the store and see why something isn't running. This changes the 8-app default a little: with the store missing, the 8th non-store app now waits. Normally the store is always running, so nobody should notice.
- New apps only take slots below `cap_slot_max()` (the limit). With 8, every app is in slots 0 to 7, so it keeps a painted icon and v4 audio. `ids_slot()` takes the same cap when giving an app its old id back.
- A staged re-registration (an update, a restart while shown) reuses its app's slot and isn't counted as new.

A refused app keeps running and tries to register every second (client.c). phoned logs the refusal once per change, not every second.

## Supervisor

`apps_launch()` doesn't start an installed app while there's no room. It doesn't use up one of the app's three tries either. It notes the app as `waiting`. An app that was refused and is still trying isn't launched again (no second copy). After three failed launches the app shows as `failed`, unless it's switched off. The store shows switched-off apps itself.

The store does the same after an install. If every slot is in use it doesn't start the new app and says it will start once there's room. phoned then starts it. Updating an already registered app reuses its slot, even when the host is full.

## Placement

`cap_place(n, game, cap, pages)` splits the ordered apps:

- Page 1 takes as many as fit after the game's own apps, at most `CAP_GRID`.
- Page 2 takes the rest, up to 16 (8 on the three-page screen). Page 3 (three-page screen only) takes the 8 after that.
- If the overflow pages are full, the rest stay on page 1 past its last row, as before. That's still capped at 8. Anything past that is `unplaced`, and the app is marked `hidden place`.

With 8 apps or fewer, `cap_place` matches `hp_keep` exactly for both two-page and three-page screens. The test checks every game count and page-1 size.

Before the game's count is known, page 1 takes up to 8 and the rest overflow, not all on page 1 as `hp_keep` did. With 8 or fewer the result is the same.

## The three-page home screen

`framework.home(pages=3)` emits `PROG_home_pages3`. phoned serves it instead of `PROG_home_pages` only when the switch is on at the moment the game loads its home screen, once a game. **The two-page program is byte-for-byte unchanged**, so the default path is the console-tested one.

Differences in the three-page program:

- Page 2's panel shows for page values ≥ 2. Page 3 is the same eight tiles, and phoned puts the next apps on them.
- The page value is still the page shown (1, 2, 3), so the game's dots light the same way.
- The page value can't also say how many pages there are, so phoned adds `HP_FOCUS_3` (128) to the focus value while a page 3 exists. Dot 3 is bound to `focus > 127`. Every focus map in the program takes both forms.
- The game's name label is see-through on pages 2 and 3.

It binds the first 5 of the 9 page objects (`PGENT`) and 10 of the 18 values (`PGVAL`).

`pages.state` records the layout as `4` (two pages, 16 tiles), `1` (two pages with 8 tiles, as 0.3.1 and older wrote it) or `3`. A phoned before 0.3.0 reads any non-zero value as two pages. It then only ever shows pages 1 and 2. The third dot stays hidden because it never adds the flag.

Navigation: L1/R1 and the D-pad past an end go round the pages that have apps (`hp_step`). With two pages, either key goes to the other page, as before.

## Session history and grid entries

- `g_seen` holds 32 distinct apps per game. It never evicts: the game may still reference any screen it showed, and a different build of one made it exit (0x8b). When full, an app it has no entry for isn't placed until the next game. It's marked `hidden history`, logged once.
- `seen_save()` writes the apps registered now first. A phoned before 0.3.0 taking over reads only the first 8 entries, and those are the ones still on screen. The file format is unchanged (`FBSEEN1`, same entry header).
- `GO[]` holds 32 entry objects per game. When full, no new ones are made. Before, the next allocation was dropped and requested again forever. The app is marked `hidden grid`.

Both clear when the game changes.

## Audio

- READY goes through `audio_ready_version()` and `audio_host_ready()`. The state goes through `audio_host_encode()` at the version `audio_host_version()` picks.
- Slot k of the state is app k. With v5, all 18 when the mixer's READY carries `18` after the NUL of its `audiod v5` slug (this host's audiod), else 16 (the state never carries more: a 16-slot mixer drops it). With v4, slots 0 to 7 only.
- `PH_CAP_AUDIO` in an app's ACK now also needs its slot to be carried. If the mixer drops back to v4, apps in slots 8 to 15 stop seeing the capability instead of sending audio into nothing.
- The limit needs v5. With a v4 mixer, no new app comes in past 8.

## What the store is told: `phoned/capacity`

Written when it changes, checked once a second. `phoned/version` carries the word `cap` when phoned writes it.

```
FBCAP 1
limit <active> <table> <why>       e.g. limit 8 16 setting
used <n>
wide <0|1>
audio <0|4|5>
<state> <slug> <why>               one per app that needs explaining
```

States: `refused` (turned away within the last 6 s), `waiting` (installed and on, not started while full), `hidden` (running, no place on the home screen: `place`, `history` or `grid`), `failed` (launches gave up), `stopped` (stopped and not launched again until Start; why is `none`). An older store ignores `stopped`.

Words never contain spaces. New ones are only added at the end of `cap_why_word()`. `cap_status_app()` is the store's parser. `phoned/version` also carries `start` (0.3.0): it reports `stopped` apps and launches one again on the store's Start.

The store shows `Waiting`, `Hidden`, `Failed` or `Stopped` in Installed. The app's page explains why in plain words, from the per-app state and the `limit` reason.

## Stopped apps, Start and Stop

With the limit at 8, more than 8 installed apps work by taking turns, not by a bigger home screen. The rules are in
capacity.h (`cap_user_left`, `cap_close_due`, `cap_run_action`) and [dormant_test.py](../../tests/dormant_test.py) checks them.

- **Stopped.** An app that stopped itself (its `stop` trigger, then BYE) has always stayed stopped until phoned
  restarts. phoned now lists it as `stopped` (`launch_dormant`). Its slot is free, so the supervisor starts a
  `waiting` app in its place. Nothing evicts a running app to make room.
- **Start.** The store writes `<dir>/start`, the file it already used to switch a payload back on. Before each launch
  pass `launch_wake` clears the app's stopped flag and its tries. The app then launches, or waits if every slot is
  taken. `apps_launch` removes the file as before.
- **Stop.** The store writes `<dir>/stop` for a registered, installed phone app. Never for the store, phoned, payloads
  or apps sent straight to the ELF loader. The app leaves the usual way, so its settings and files stay.
- **Close on exit.** An app that registers with `PH_REG2_CLOSE_ON_EXIT` (`ph_reg.flags2`, which was padding) and is left
  by the player while the phone is still out (`shown_tick`: the home grid or another app) gets its `stop` file after
  `CAP_CLOSE_S` (2 s) off screen. Coming back, or the phone going away, cancels it. Hiding for any other reason (phone
  away, reset, re-registration, a takeover's first phone) never arms it. The store's registration never sets it.
- The store shows Start and Stop only when `phoned/version` has the word `start`. Older phoneds ignore `flags2`
  and the store's `start` file for phone apps. An older store never shows the buttons.
- The stopped flag lives in phoned's memory, like before. After a console boot or a phoned update, installed apps
  start again, up to the limit, and the rest wait.

## Handoffs

| Takeover | What happens |
|---|---|
| old → new, mid-game | New phoned reads `pages.state` layout 1, so two pages and 8 tiles on page 2 until the next game. Past those, apps go on page 1. |
| new → old, mid-game | Old phoned reads layout 4 (or 3) as two pages with 8 tiles. Its table is 8: apps past that are refused as before 0.3.0. It reads the first 8 `seen` entries, the running ones. |
| mixer v5 → v4 | Limit drops to 8, running apps stay. Slots 8 to 15 lose audio and `PH_CAP_AUDIO`. |
| switch turned on mid-game | The limit goes to 16 within a second if the game has its paged home screen (`home` until it does) |
| switch turned off with 16 running | Nobody is stopped. New apps wait until fewer than 8 run. The next game gets two pages, and apps past 16 places show as `hidden place`. |

## Tests

[capacity_test.py](../../tests/capacity_test.py) compiles capacity.h and home_pages.h with a C harness and checks:

- The limit for every reason
- Admission at 0, 1, 8, 9, 16 and 17 apps, the store's reserved slot, a dropping limit and a leftover high slot
- `cap_place` against `hp_keep` for every n ≤ 8, and reachability for 0 to 40 apps with pages off, two and three, including no free room on page 1
- The status file and its parser, including overflow of its buffer
- Three-page navigation and the focus flag

It also checks host.c and owntex.c by text: no `PH_MAXAPPS` in host.c code, the GTAB clamp and its CTL room, `GO[]` never grown past its room, audio through audio_host.h, every owntex entry point guarded for slots past 8, and painted-icon names never looked up past slot 7. For the three-page program it checks binding counts (32 per value), no binding to the game's own model, and that both programs are generated.

## Not tested yet (needs the console)

The [standalone PS5 probe](../../tests/capacity_probe.c) passed with 16 synthetic records, 32 game icon counts and 1,000 v4/v5 audio encode/decode round trips. For 14 game icons the computed split was 2 / 8 / 6. The [desktop transition test](../../tests/capacity_transition_test.py) also covers downgrade, reuse and recovery.

On a live 0.2.9 host with six existing apps, two temporary apps registered and the ninth waited. One second after the seventh app stopped, the ninth registered with the freed ID. This tests the legacy baseline only.

### Live three-page trial

The first launch selected two pages because logical AND reduced the requested count to 1. After preserving the count, the host reported three pages at 05:31:52, limit 16, six apps and audio v5. Moonlight disconnected during loading. The first temporary app could not connect and FTP timed out. No extra app was confirmed running. The console owner confirmed a kernel panic. Its cause is unknown. Hermes had already exited before launch.

The saved log ends at 05:31:31 before the next boot. The later 05:31:52 message came from live FTP output. There is no panic trace in the saved app logs. The previous launch reached gameplay with the v5 mixer and two pages. Both the layout and the host build changed on the next launch, so the comparison cannot establish cause.

The two generated home programs have 29 fragments each. The three focus maps grow from 8, 8 and 73 entries to 16, 81 and 146. The largest key changes from 127 to 255. The number of path records stays at 474. No confirmed engine limit explains the failure. For a future desktop test, separate page navigation from the third dot and its focus flag before changing the number of apps.

Keep the three-page option out of the release until a full game load and navigation pass. The opt-in file survives a restart.

Before turning 16 on by default:

- 16 apps with pages on and off, page 1 full of the game's apps, repeated updates past 32 distinct ids
- The three-page screen: dots, L1/R1, the D-pad off each end, Cross from page 3, the name label
- Takeovers between 8- and 16-app phoneds both ways mid-game, mixer pairs old/new both ways, long sessions with app updates
- Whether each admitted app shows exactly once and its audio follows it
