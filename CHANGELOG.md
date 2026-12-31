# Changelog

## Unreleased

- Fixed the PS5's home screen freezing when you close GTA, with FruityMusic installed. FruitBasket and FruityMusic could both load their sound into the home screen at the same moment; now they take turns, and FruitBasket waits 20 seconds after a game closes. Update FruityMusic as well
- Fixed only 8 apps showing until you closed GTA once, on some PS5s. Every app now shows the first time, even when FruitBasket's sound isn't ready
- Fixed FruitBasket's sound not starting by itself on those PS5s
- Fixed the second home page or the lists missing for a whole game now and then: FruitBasket looks at a new object again before giving up on it
- The first phone open of a game shows FruitBasket's apps sooner with many apps installed: page 1's go in first, the rest is made after

## 0.3.10

- Fixed a random GTA crash that could happen when a text on the phone changes, like when an app shows something new

## 0.3.9

- Fixed GTA sometimes crashing a few minutes in after you restart the PS5, mostly with FruityMusic running

## 0.3.8

- Fixed a kernel panic (the PS5 crashing) that could happen on GTA's loading screen with FruitBasket running
- Fixed the PS5 not waking from Rest Mode with FruitBasket running. FruitBasket and your apps now close before sleep and reopen about 15 seconds after waking ([store #19](https://github.com/hadobedo/FruitBasket-repo/issues/19), thanks bemfavivaEC807E52 for finding the cause and the first fix)
- After sleeping with the game open, [FGNG](https://github.com/Swordpdf/ps5-fgng) keeps running, but changes to its settings only work after you restart the game
- Fixed an app not opening when it's the only one on page 2 ([#22](https://github.com/hadobedo/FruitBasket/issues/22), thanks ziernaht for finding the cause)
- Fixed the PS5's menus freezing for several seconds after FruitBasket starts
- The "FruitBasket is ready" popup shows the version

### For developers

- Apps are closed before Rest Mode and started again after waking. Save data as it changes
- Payloads with `stop` and `running` are also stopped and restarted. With the game open, `stop: kill` ones are ended without their stop file, so their code in the game has to keep working alone. A `boot` payload then restarts when the game closes, or right away with `update: live`
- `phone_game_read` and `phone_game_write` return `PHONE_GAME_FAULT` for the game's graphics memory (`0x80000000000` to `0xF0000000000`). Touching it with a debugger call (`mdbg_copyout` / `mdbg_copyin`) while the game loads can panic the console. Rebuild your app to get this
- Apps that use `list_view` now say to restart the game when their lists don't load, instead of asking for a newer FruitBasket. Rebuild your app to get this

## 0.3.7

- **Up to 18 apps on your phone now, not 8!** Page 1 fits 2 next to the game's own apps, and the rest go on page 2. Apps that said **Waiting** should show up on their own once FruitBasket updates, with their own icons after a game restart (#13, thanks rigid94)
- Fixed list rows sometimes showing their text in the wrong place after loading a save (#13, thanks rigid94)

### For developers

- Emoji are taken out of the text your app sends to the game, since GTA VI's fonts draw them as boxes. Rebuild your app to get this, no code changes needed (#20, thanks rigid94)
- `sdk/emoji.mk` (opt-in) draws emoji as pictures for `phone_picture` or over your own pictures, about 940 KB per app (#20, thanks rigid94)
- `phone_claim("bluetooth")` lets apps take turns with things only one app can use at a time, like the PS5's Bluetooth. Another app gets told who has it (`phone_holder`), and a claim is let go by itself if the app exits or crashes
- An empty `/data/fruitbasket/phoned/eight_apps` puts the limit back to 8. `more_apps` isn't needed any more

## 0.3.6

- **New in the store: [FGNG](https://github.com/Swordpdf/ps5-fgng), Swordpdf's frame generation, with all its settings on your phone!** If you have ps5-mvfg, FGNG should show up as its update, and getting it swaps the old app and payload for FGNG's
- Apps that need a newer FruitBasket now get it first when you install them, and tell you to restart the game if you open them too early
- After you pick a tab, Left and Right keep moving between tabs until you go up or down
- Up now goes all the way to the top of About pages and Home

### For developers

- `list_view(adjust=True)` sends Left and Right on list rows, and `looks=` gives rows different heights
- `scroll_stop()` lets Up reach the top of a page, even with nothing to select up there
- `App(tab_keys=True)` sends L1 / R1 to your app (`PHONE_EV_TAB_L1` / `PHONE_EV_TAB_R1`), for tabs your app draws itself
- `App(replaces=['old'])` (or `replaces` in a mirror) shows your package as the update for an old one, and removes the old one when it's installed
- The build works out which FruitBasket your app needs. The store installs that first, and your Needs screen says when it's only waiting for a game restart
- `credits_row` takes `left`, `upto`, `caps`, `right0` and `logo_size`, and About takes `links_title` and `more_links`
- Mirrors can name a stop file in `running`, and `{version}` in `asset`

## 0.3.5

- Nothing new on the phone. This one is for app makers, and [FruityMusic](https://github.com/hadobedo/FruityMusic) 0.5.1 is built on it

### For developers

- `App(focus_first=['BTN_...'])` picks the button a page starts on, instead of the first one on the page. FruityMusic uses it to start on Play/Pause

## 0.3.4

- **Fixed the game crashing when a car's radio is on [FruityMusic](https://github.com/hadobedo/FruityMusic)'s station.** Update FruityMusic to 0.5.0 as well ([#19](https://github.com/hadobedo/FruitBasket/pull/19), thanks rigid94)
- **Stopped apps now keep their icon on the home screen, and opening it starts the app again.** Apps that close when you leave them, like Gully Bird, now only do that when another app needs the slot ([#18](https://github.com/hadobedo/FruitBasket/pull/18), thanks rigid94)
- App alerts that come in while you watch TV in the game now show as a PS5 notification, instead of all showing up at once when you stop watching ([#16](https://github.com/hadobedo/FruitBasket/pull/16), thanks rigid94)
- Fixed FruityMusic's logo flashing for a moment when you open another app ([#17](https://github.com/hadobedo/FruitBasket/pull/17), thanks rigid94)
- Settings now has an About page, with everyone who helped make FruitBasket

### For developers

- Apps built on SDK 0.3.4 read and write game memory in one-page pieces, so a big copy can no longer stall and spill past its end. Rebuild if your app copies more than a few KB at once ([#19](https://github.com/hadobedo/FruitBasket/pull/19))
- The About page (`App(about=...)`) shows your version, a smaller line under Made by (`also=`) and contributors (`contributors=[(name, what, url)]`), with links and contributors two to a row. It no longer shows the Made by strip above the tabs, and `no_credits` pages now give that strip's space back
- `close_on_exit` apps now keep running after the player leaves, until another app is waiting for a slot
- `PH_CAP_TOAST_POPUP` says the host sends held-back toasts to a PS5 popup, so there's nothing to check in your app

## 0.3.3

- **Fixed the game crashing when you load a save with [FruityMusic](https://github.com/hadobedo/FruityMusic)'s station on the radio wheel.** Update FruityMusic to 0.4.1 as well, then restart the game ([#14](https://github.com/hadobedo/FruitBasket/pull/14), thanks rigid94)
- Fixed the phone's home screen icons sometimes stopping partway through, after which FruitBasket apps stopped responding until you restarted the game ([#13](https://github.com/hadobedo/FruitBasket/pull/13), thanks rigid94)

### For developers

- If your app adds a radio station, rebuild it on 0.3.3 to get the save-load crash fix. It's built into your app, not FruitBasket
- Installers now write the FruitBasket version on the console to `install.log`, next to the SDK version they were built with

## 0.3.2

- **Apps that hook into the game no longer need you to open the in-game phone first!** They now start on their own about a minute after you load into the world. [FruityMusic](https://github.com/hadobedo/FruityMusic) should join the radio wheel by itself

### For developers

- Your app can now add its own station to the radio wheel, with its own name and picture. See [fbstation.h](https://github.com/hadobedo/FruitBasket/blob/v0.3.2/sdk/runtime/fbstation.h)

### Added in v0.3.1 (missed in its notes)

- Mixed C and React Native apps: your C code shares its state with the JS side and gets messages back. [Hello World](https://github.com/hadobedo/FruitBasket/tree/v0.3.1/apps/hello) 0.2.0 shows how, with a Native tab and a React Native tab
- New [React Native reference](https://github.com/hadobedo/FruitBasket/blob/v0.3.1/sdk/react-native/reference.md) for text input, lists, images, networking and the controller

### Added in v0.3.0 (missed in its notes)

- New [SDK start page](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/sdk/README.md) with steps for moving from 0.2.x, and [App calls at a glance](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/calls.md) listing every call
- One-page apps can use Circle to go back a step with [`circle_int()`](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/apps.md) (React Native: `screen(app, circle=True)`)
- [`app_stop()`](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/jobs.md) runs once when your app is closing, and [`phone_status.h`](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/sdk/runtime/phone_status.h) turns status codes into names for your logs

### Added in v0.2.9 (missed in its notes)

- Payloads without a phone app get the same tools as apps (game memory, native calls, toasts, hook sites, notifications), straight from `sdk/runtime`. See [SDK version](https://github.com/hadobedo/FruitBasket/blob/v0.2.9/docs/apps.md#sdk-version)
- **Writing the native-call block (`FB_NC_*`) yourself still works, but it's going away.** Use [Native calls](https://github.com/hadobedo/FruitBasket/blob/v0.2.9/docs/apps.md#native-calls) instead

### Added in v0.2.8 (missed in its notes)

- Fixed a payload's update sometimes never starting when its old copy wouldn't close

### Added in v0.2.7 (missed in its notes)

- `"author"` is optional in your `mirrors.json` line (your GitHub name is used), there's a new `depiction=` option, and [docs/apps.md](https://github.com/hadobedo/FruitBasket/blob/v0.2.7/docs/apps.md) lists the game's text codes for new lines, colors, bold and button glyphs

## 0.3.1

- Fixed two things staying highlighted when switching home screen pages. Pressing Cross on an app could also pause your music, skip a song or open Reminders
- Fixed the [FruityMusic](https://github.com/hadobedo/FruityMusic) widget showing another app’s picture when you moved between icons
- Fixed home screen icons getting mixed up after updating an app and the wrong icons showing up when you reopened FruitBasket
- You can now mix C and React Native pages in one app: your C code shares its state with the JS side and gets messages back. [Hello World](https://github.com/hadobedo/FruitBasket/tree/v0.3.1/apps/hello) 0.2.0 shows how, with a Native tab and a React Native tab sharing one tap count
- New [React Native reference](https://github.com/hadobedo/FruitBasket/blob/v0.3.1/sdk/react-native/reference.md) for text input, lists, images, networking and the controller

## 0.3.0

### Added

- **You can now build phone apps with [React Native](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/sdk/react-native/README.md)! And what better way to demo this than by releasing [T3Code-FruitBasket](https://github.com/hadobedo/T3Code-FruitBasket), my 'port' of [T3 Code](https://github.com/pingdotgg/t3code) to FruitBasket, made possible by the React Native SDK? ;)**
- **You can now have more than 8 apps installed!** Only 8 can run at once, including FruitBasket. Go to **Installed** and pick an app to **Start** or **Stop** it without losing its settings
- [Gully Bird](https://github.com/hadobedo/GullyBird) and the [ps5-mvfg](https://github.com/hadobedo/ps5-mvfg) menu close two seconds after you back out. Frame generation keeps running, as do FruitBasket and [FruityMusic](https://github.com/hadobedo/FruityMusic)
- **Tweaks** is at the top left of FruitBasket. **District Title Cards** shows the name and logo again when you return to an area. It waits a minute before repeating the same card

### Fixed

- Apps you reinstall while all 8 slots are in use should now start once there's room
- Updating FruitBasket mid-game could leave icons missing or spill extra icons onto the first page
- Fixed icons briefly showing up beside the wrong app when switching tabs or paging through Apps and Installed
- Fixed FruitBasket crashing if you left a blank line in `sources.txt`

### For developers

- **You can now preview and test [your apps](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/desktop.md) directly on your machine w/o running in-game!** Start with [Starter](https://github.com/hadobedo/FruitBasket/tree/v0.3.0/apps/starter) for C or [RN Notes](https://github.com/hadobedo/FruitBasket/tree/v0.3.0/examples/rnnotes) for React Native
- Use the same [names for text boxes and other slots](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/named-slots.md) in your layout and C code
- Run slow work in a [background job](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/jobs.md) so your app can still respond to button presses
- Use [`App(close_on_exit=True)`](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/apps.md#closing-when-the-player-leaves) to free up a slot when someone backs out of your app
- [`phone_picture_shown()`](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/sdk/runtime/phone.h) tells you when the game has drawn the latest picture
- Run [`make check`](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/desktop.md#check-an-app-before-a-release) to catch mistakes in your app's name, icon or version before sharing it
- New [SDK start page](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/sdk/README.md) with steps for moving from 0.2.x, and [App calls at a glance](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/calls.md) listing every call
- One-page apps can use Circle to go back a step with [`circle_int()`](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/apps.md) (React Native: `screen(app, circle=True)`)
- [`app_stop()`](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/docs/jobs.md) runs once when your app is closing, and [`phone_status.h`](https://github.com/hadobedo/FruitBasket/blob/v0.3.0/sdk/runtime/phone_status.h) turns status codes into names for your logs

## 0.2.9

- **The phone's home screen now uses pages,** when there are too many apps for one screen, app overflow now goes to a next page. You can switch pages with L1 / R1 / dpad left/right on first/last icons of page.
- Installing, updating or uninstalling an app shows a popup at the top right with its icon
- Apps that change things in the game, like PedSwitcher, should respond faster
- The first time you open the phone in a game, our apps should come in with their own icons instead of plain ones. They still take a moment to show up
- Options can work as Start in apps that support it, instead of pausing GTA. [Digamma](https://github.com/Bentley734/Digamma) by Bentley734 should get it soon ([PR open](https://github.com/Bentley734/Digamma/pull/2))
- FruitBasket and app logs no longer fill up your drive, and the first start of 0.2.9 clears out old leftover files (sorry)
- In the store, uninstalling an app takes you back to the list, grayed-out buttons (like Unavailable, or Previous on a README's first page) can't be pressed, App audio and Dark Mode moved to Settings at the top right of the home tab, and FruitBasket audio no longer shows up as its own app

**For developers**

- Apps can show [GTA's own popups](docs/apps.md#the-games-own-toasts-and-help-text) with your app's icon, GTA's help text box, as well as [PS5 popups](docs/apps.md#notifications)
- Apps can open the [PS5 keyboard](docs/apps.md#text-input) over the game to let players type
- Apps can show a real list of up to 32 rows with icons and values, filled from C. See [Lists](docs/apps.md#lists)
- Apps can [save settings](docs/apps.md#settings) with a few lines of code
- Grayed-out buttons made with the SDK can't be pressed. See [Grayed-out buttons](docs/apps.md#elements)
- Live pages can interpret/pass through [Options button as proper input](docs/apps.md#options-as-start)
- Apps can read and write the game's memory from any thread without freezing the console, and say which game version they're made for. See [The game's memory](docs/apps.md#the-games-memory)
- Apps can call the game's natives without getting in each other's way, and look up game addresses that FruitBasket checks against your game version. See [Native calls](docs/apps.md#native-calls) and [Game addresses](docs/apps.md#game-addresses)
- Let FruitBasket put the jump at your hook site in the game's code, so two mods can't trip over the same site. See [Hook sites](docs/apps.md#hook-sites)
- Check which [SDK version](https://github.com/hadobedo/FruitBasket/blob/v0.2.9/docs/apps.md#sdk-version) built an app in its log or `app.json`
- Payloads without a phone app get the same tools as apps (game memory, native calls, toasts, hook sites, notifications), straight from `sdk/runtime`. See [SDK version](https://github.com/hadobedo/FruitBasket/blob/v0.2.9/docs/apps.md#sdk-version)
- **Writing the native-call block (`FB_NC_*`) yourself still works in this release, but it's going away.** Use [Native calls](https://github.com/hadobedo/FruitBasket/blob/v0.2.9/docs/apps.md#native-calls) instead

## 0.2.8

- **Phone apps can play sounds through your TV and controller!** Sound should start after you restart the game once
- Gully Bird is the first app with sounds, update it to hear your flaps, points and crashes
- Set the TV and controller volume and the controller delay in FruitBasket's new App audio page (Credits & Settings)
- Works alongside FruityMusic, so your music keeps playing under app sounds
- Fixed a payload's update sometimes never starting when its old copy wouldn't close
- For developers: play sounds from your app with a few lines of code. See [App audio](docs/apps.md#app-audio)

## 0.2.7

- **Apps in the store now have a README page!** Open it from an app's page to read its whole README
- App pages show a longer description and the app's release notes as What's New, with "more" to open long ones
- Fixed FruitBasket updates sometimes waiting until you opened another app
- For developers: the store page's text now comes from your README and release notes, no extra work. See [docs/store.md](docs/store.md)
- For developers: `"author"` is optional in your `mirrors.json` line (your GitHub name is used), there's a new `depiction=` option, and [docs/apps.md](https://github.com/hadobedo/FruitBasket/blob/v0.2.7/docs/apps.md) lists the game's text codes for new lines, colors, bold and button glyphs

## 0.2.6

- FruitBasket should now work alongside LeonidaLoader ([#10](https://github.com/hadobedo/FruitBasket/pull/10), thanks Bentley734)
- Fixed home screen icons for apps like PedSwitcher and Gully Bird sometimes not showing up
- App pages in FruitBasket scroll all the way back up to the icon and name again
- Less clutter under an app's name: just its version, size and where it's from

## 0.2.5

- **Home screen icons got a rework!** Any app can have its own now instead of just three, so PedSwitcher and Gully Bird finally show theirs (update them too)
- The store shows each app's author
- Fixed apps acting up after loading a save
- Apps that come with a payload say + PAYLOAD in the lists
- Fixed FruitBasket sometimes staying off for a whole game session when the game started (it happened with payloads that patch the game at boot, like fps unlocks)
- Apps can keep Circle for themselves on a page, so a game can use it as a button and leave with another combo ([#11](https://github.com/hadobedo/FruitBasket/pull/11), thanks Bentley734)
- Want your app in the store? PR it here or to [FruitBasket-repo](https://github.com/hadobedo/FruitBasket-repo)!

## 0.2.4

- **Phone apps can now show moving pictures at up to 30 frames a second**
- Apps can use DualSense buttons while their live page is open ([#9](https://github.com/hadobedo/FruitBasket/pull/9), thanks [Bentley734](https://github.com/Bentley734))
- Fixed some pages starting on a hidden button, so pressing Cross could do two things at once

## 0.2.3

- **Fixed saves failing to load with FruitBasket running.** Loading a save after opening the phone, or loading twice in a row, no longer closes the game ([#8](https://github.com/hadobedo/FruitBasket/issues/8), thanks [tepaseointenso](https://github.com/tepaseointenso) for tracking it down)
- Fixed FruitBasket apps missing from the phone for some characters or at some points in the story, and after loading a save
- Fixed phone apps sometimes only updating their screen every few seconds. Things that move in apps should now be smooth
- This update needs the game closed once
- Update FruityMusic and PedSwitcher too. Older versions won't start with this FruitBasket, and you should get a notification about it

## 0.2.2

- Installers now show a popup when they're done
- App installers can now include the payload the app needs, so apps like FruityMusic install from one file

## 0.2.1

- **FruitBasket updates no longer need a game restart!**
- Payloads that don't require a game restart can now update while you play, and should pick up where they left off. If one needs the game closed, you get a PS5 notification
- Fixed closing an app sometimes leaving the wrong pictures in the game ([#4](https://github.com/hadobedo/FruitBasket/pull/4), thanks [Bentley734](https://github.com/Bentley734))
- Fixed app pictures sometimes staying half-drawn
- App pages now show when an app loads and when it updates
- When an app is missing something it needs (like its payload), its "Needs" screen now only lists what's actually missing instead of everything
- New app releases on GitHub should now reach the store by themselves
- App makers can now release just one file, `install-<app>.elf`, for both the store and offline installs

## 0.2.0

### Added
- Live updates: phoned and apps update mid-game, payloads once the game closes. No reboot
- PS5 popup when an update needs the game closed
- "Needs FruitBasket 0.2.0" screen for apps on an older phoned
- Installed lists apps sent straight to the console (`make send`, test builds)
- Crash guard after 2 crashes in a row (`phoned/unguard` lifts it)
- SDK: `phone_page`, `phone_repeat`, stepper/slider rows
- SDK: `phone_code_alloc`, `phone_data_alloc`, `phone_code_write`, `phone_rodata_write` (+ `fb_*` versions)
- SDK: `PHONE_EV_GAME` / `phone_game_pid()` for game restarts
- SDK: native calls with the phone closed (NCREQ 4)
- SDK: credits logos

### Changed
- Limits raised: 96 events, 16 pages, 7 ints, 10 texts
- phoned's hooks moved out of the code padding VI-Patch uses
- Home screen card: full-width title, smaller buttons
- FruityFish radio renamed FruityMusic radio
- App icons cached, only re-fetched when they change
- Updating from 0.1 needs one game restart

### Fixed
- 0x8b crash on an updated app's screen
- Apps sharing a texture losing their pictures
- Crash when an app restarted as the phone opened
- "App area full" after many updates in one session
- Uninstalled app's tile opening another app
- Safer host memory copies, picture upload checks ([#1](https://github.com/hadobedo/FruitBasket/pull/1), [#2](https://github.com/hadobedo/FruitBasket/pull/2), thanks [Bentley734](https://github.com/Bentley734))

## 0.1

- First release
