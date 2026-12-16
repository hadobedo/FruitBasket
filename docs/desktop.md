# Build, preview and test apps on your PC

Run these C examples from the repo root. For JSX preview frames, see [RN Notes](../examples/rnnotes). To compare the same screen in C and JSX, use [Hello World](../apps/hello/README.md).

```sh
make layout APP=listdemo
make preview APP=hello PREVIEW_FLAGS='--state complete'
make test APP=hello
make preview APP=listdemo
make test APP=listdemo
make test APP=imetest
make check APP=hello
```

Layout, preview and check need Python, NumPy and Pillow. App tests also need a desktop C compiler (`cc` by default, or
set `DESKTOP_CC=clang`). None of these need the PS5 payload SDK. `make test` without an app runs the repository tests and needs Node.js.
`make check` without an app checks every app that goes in the release.

## Preview

Open `apps/listdemo/build/preview/app.html` after running `make preview`. The preview also writes `app.png` if a headless
Chromium browser is available. The 864 × 1536 canvas, font sizes, spacing and texture previews approximate the in-game
phone. Check exact layout and controller navigation on the console.

List Demo has four states you can try with `make preview APP=listdemo PREVIEW_FLAGS='--state empty --no-png'`. Choose
`empty`, `filled`, `loading` or `error`. Define your own states in `layout.py` with keys for `texts` (binding paths to
strings), `ints` (binding paths to numbers), `rows` (sample row count) and `focus` (button name or `'none'`). Each key is
optional. You can also use [named slots](named-slots.md) as keys, as in [Hello World](../apps/hello/layout.py).

```python
PREVIEW_STATES = {
    'loading': {'rows': 0, 'texts': {TEXT(0): 'Loading rows…'}},
}
```

Pass options through `PREVIEW_FLAGS` or run `python3 sdk/tools/render.py apps/listdemo --help` directly.

- `--debug` outlines and labels elements. `--tree` prints positions and sizes.
- `--focus BTN_NAME` controls the highlighted button. `--focus none` shows the screen without a highlight.
- `--sample KEY=VALUE`, `--int PATH=N` and `--rows N` override the state's samples.
- `--rbf FILE` renders another built screen, such as `build/rbf/screen_p1.rbf`. `--live` builds the layout in memory.
- `--scale N` sets the display scale. `--out FILE` sets the HTML path. `--no-png` skips the screenshot.

## Test app logic

Put a `test.c` with `main()` next to your app's `app.c`. The build links it with your app and the desktop implementation
of `phone.h`. Include `phone_desktop.h` for fixture controls and `app_gen.h` for the layout's event and slot constants.

- Call `desktop_start()` to run `app_init()`. The clock starts at zero. Each `desktop_advance(ms)` adds that many
  milliseconds and runs one `app_tick()`.
- Send button, page and row events with `desktop_event(ev)`. Set capabilities with `desktop_caps()`, phone visibility
  with `desktop_phone()`, and the game PID and version with `desktop_game()`. The phone and game setters send their
  change events after startup. Queue a named trigger with `desktop_trigger()`.
- Read current slot values, rows, focus and picture replacements from `desktop_screen()`. Picture setters copy their
  input bytes. The recorded picture pointer lasts until the next update to that slot.
- Read a pending keyboard request from `desktop_keyboard()`. Finish it with `desktop_keyboard_finish()` to deliver
  `PHONE_EV_TEXT` with text, cancel, or an error.
- Game memory and native calls return the SDK's no-game results by default. Provide callbacks with `desktop_game_calls()`
  for specific cases. Console services such as audio, settings storage and notifications have stub responses.

The [Hello World test](../apps/hello/test.c) runs a real background job. `desktop_advance()` delivers finished jobs
before the next tick. It advances the simulated app clock, while worker threads run on real time. Use `desktop_wait_jobs(2000)` to wait up to two seconds for workers before advancing the clock. Call
`desktop_stop()` at the end to cancel outstanding jobs and run the optional `app_stop()` callback.

The List Demo fixture checks selection after rows refresh. The Keyboard Test fixture accepts text, cancels an edit,
then checks the initial text when reopening.

## Check an app before a release

`make check APP=hello` builds the layout and looks over what the store will show. It stops on:

- a slug that isn't 1 to 23 lowercase letters, digits or `_`, or one another app or package already uses
- a version that isn't numbers and dots (`1.2.0` works, `v1.2` and `1.2-beta` don't, since stores compare the numbers)
- a name over 47 bytes, a glyph that doesn't exist, or an empty description
- an `icon=` file that isn't there, or an icon picture you changed after the last layout build (touch `layout.py` and
  run `make layout` again)

It warns about a description over 95 characters (store lists cut it there), a missing author, and an icon that isn't
square or is smaller than 128 × 128. Each app that passes gets a line with its slug, version and icon.

Add `REPO=<your repo folder>` to compare with what's already published there. An older version than the repo's fails the
check. The same version gets a warning, because stores won't offer the update unless you bump it.

```sh
make check
make check APP=mvfg REPO=../FruitBasket-repo
```

You can also run `python3 sdk/tools/check_app.py apps/<app>` directly. `--no-build` checks `build/` as it is.
