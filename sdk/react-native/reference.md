# React Native reference

[Setup and examples](README.md) · [Keyboard](#keyboard) · [Images](#images-and-view-adapters) · [Networking](#networking) · [Controller](#controller) · [Picture quality](#text-and-picture-quality) · [Troubleshooting](#troubleshooting)

## What runs

[The platform](mount.js) reports `Platform.OS === 'fruitbasket'`. Use `Platform.select` with a
`fruitbasket`, `native` or `default` entry. Start with View, Text, Image, Pressable and one vertical ScrollView.
Text supports a line limit and truncation. Nested text takes the parent style. Use printable ASCII.
[FlatList](list.js) mounts six rows by default. Set `initialNumToRender` to change that window.
Move it with `ref.current.scrollToIndex({index})` or `scrollToEnd()`. Keep the selected row mounted.

Use numeric styles with `StyleSheet.create` or the supported [className utilities](styles.js).
Spacing numbers for padding, margin, gap and minimum width are multiplied by 2.5 and rounded.
Only margins can be negative. `p-2.5 -m-2.5` gives 6 and −6. `-mt-[3px]` gives −3 directly.
See the [spacing tests](../../tests/rn_spacing_test.py). Layout callbacks and measurement run after Yoga layout.
[Timers](timers.js) advance on rendered frames.

### Keyboard

Mount one `<TextInput autoFocus defaultValue={draft} onChangeText={setDraft} />` while editing.
The editor starts with `value`, then `defaultValue`, then an empty string in order of preference.
On acceptance the app gets the whole string through `onChangeText`, then `onSubmitEditing` with
`event.nativeEvent.text`. There are no per-keystroke changes. Handle `cancel` and `failed` in
`onButton` and keep the old draft. Unmount the input on all three outcomes so it won't reopen.
`Keyboard.dismiss()` clears the JS input registration. A custom `RN_ADAPTER` build only requests
the editor on an activation key, as described under [Controller](#controller).

### Images and view adapters

Give images a width and height. For a bundled PNG or JPEG use `<Image source={require('./mark.png')} style={{width:42,height:42}} />`. For a remote image use `source={{uri: url}}`. The [platform adapter](platform.js) supports contain, cover, stretch, onLoad and onError. It keeps up to eight images live. Each file can be up to 2 MiB, with at most 4096 pixels per side and four megapixels total. The longest rendered edge is capped at 224 pixels.

See NotebookTitle in [RN Notes](../../examples/rnnotes/App.jsx) for a custom view. Register a React implementation with `registerNativeView` from the FruitBasket Expo adapter before calling `requireNativeComponent` from react-native. Android and iOS native modules need their own adapters.

### Networking

Use `const response = await fetch(url)` and check `response.ok` or `response.status` before reading `await response.json()` or `await response.text()`. GET, POST, PUT, PATCH and DELETE accept a headers object and a text body up to 1 MiB. Responses are limited to 2 MiB. Requests run one at a time in a bounded queue.

Plain HTTP accepts IPv4 addresses with optional ports. Keep private data off plaintext connections. For HTTPS, configure one hostname, its IPv4 address and a trusted public CA certificate in DER format before including [app.mk](app.mk).

```make
RN_HOST := notes.test
RN_IP := 192.0.2.1
RN_CERT := $(CURDIR)/ca.der
```

Clean and rebuild after changing these settings. HTTPS checks the certificate and hostname. There is no system DNS lookup, redirect following, chunked transfer decoding, cookie jar or general WebSocket API. Run `python3 sdk/react-native/check-network.py` for local HTTP, TLS and remote image tests.

## Controller

**One press counts twice in a mixed app?** Check which page handled it. The game can send a native button event for a hidden row while the live page also sees Cross. Ignore the hidden page’s actions in C. A timer can drop genuine fast presses.

**Right also activates a row?** Set `globalThis.padCross = true` before the first input. Leave `padButtons` off. Cross then activates the selected row and Right goes to `onButton`.


Mark one Pressable with `accessibilityState={{selected:true}}`. Update selection yourself as focus moves.
Assign `globalThis.onButton = key => { /* navigation */ }` for navigation. Set flags on `globalThis` too. It also receives `open` on entry. Empty ticks don't call it.
The app gets one key per press through `onButton(key)`, unless Right or Cross runs the selected Pressable instead
(Cross alone with `padCross`).

| Button | Key | Held |
| --- | --- | --- |
| D-pad Up / Down | `up` / `down` | repeats after 0.34 s, then every 0.115 s. With `RN_PAGING`, `fastUp` / `fastDown` after 0.8 s |
| D-pad Left / Right | `left` / `right` | once |
| Cross | works as `right` | once |
| L1 / R1 | `pageUp` / `pageDown` with `RN_PAGING` | once |

For paging add `CFLAGS += -DRN_PAGING` **after** including app.mk, then clean and rebuild.
Handle page keys yourself. Fast repeats arrive every 75 ms at most. Paging takes priority over raw L1/R1.

Set `padButtons = true` (a global, like `onButton`) to get more buttons as their own keys: `cross`, `square`,
`triangle`, `l2`, `r2`, `l3`, `r3`, and `l1` / `r1` without `RN_PAGING`. Cross still runs the selected Pressable
first. Without it those buttons don't reach the app, so older apps see no new keys.

Set `padCross = true` instead to get just Cross as `cross` (say while a row of buttons or tabs uses Left / Right to
move). The other buttons still stay away. Cross still runs the selected Pressable first (once), but Right no longer
does: it always reaches `onButton` as `right`, so moving right can't open the selected row by accident. You can
switch it on and off between keys; `padButtons` wins when both are set, and Right runs the selected Pressable again.

- Options never reaches the app: it pauses the game. Circle leaves the app, unless the app opts in to Circle below.
- Opt-in Circle: `screen(app, circle=True)` in layout.py, then set `circleBack = true` (a global, like `padButtons`)
  while the app has a step to go back to. Circle then reaches `onButton` as `circle`, and wherever `circleBack` is
  false it still leaves the app. [circle.h](circle.h) waits for a held Circle to come up before handing it back to the
  game, and gives it back at once if the app is hidden, fails or a render takes over 2 s. Apps without it don't change.
- Without a key the next frame waits 100 ms (3 s with `RN_PAGING`). To show a "Loading" frame before a slow read,
  set `frameSoon = true` (a global) in that frame: the next one starts on the next tick, with or without a key. Set it
  back to false once the read ran.
- The game still sees every button, so the triggers and stick clicks also do what they do in the game.
- Presses that land together or during a slow frame arrive one after another in [input.h order](input.h). Pressing the same
  button twice during one frame counts once.
- A button still down when the phone keyboard closes is ignored until it's released.
- [input.h](input.h) maps the buttons, [keys.h](keys.h) the keys apps get. `python3 tests/rn_input_test.py` checks
  both, the client and the JS side.

## Text and picture quality

For small text, try `screen(app, high_resolution=True)` or `portrait.page(app, 1, high_resolution=True)` for an embedded page. A full frame grows from 128 to 240 KiB. Check scrolling on the console before switching a busy screen.

For stretched text and icons, build with `RN_ASPECT=1`. This changes the layout height to 455. Anchor the footer to the bottom instead of using a fixed Y position.


Standalone apps lay out at 256 × 512. The [painter](paint.h) draws at 512 × 1024 with half-pixel character spacing. The [portrait layout](../layout/phonekit/portrait.py) determines how many pixels reach the phone. Both modes keep the same layout, so text wraps in the same places.

| Call in layout.py | Output | Pictures | Full frame |
| --- | --- | --- | --- |
| `screen(app)` | 256 × 512 | One 256 square and four 128 squares | 128 KiB |
| `screen(app, high_resolution=True)` | 384 × 640 | One 256 square and eleven 128 squares | 240 KiB |

High resolution uses most of the available picture slots. The game stretches the finished frame to fit the phone. The default 256 × 512 layout makes circles look about 12.5% wider on the phone. With `RN_ASPECT=1`, the renderer draws at 512 × 910 and resizes to the same output dimensions. Single-pixel lines may look softer.

Leave `RN_ASPECT` unset for 512. Even `RN_ASPECT=0` enables 455 in the SDK. Use `useWindowDimensions().height` or `Dimensions.get("window").height` for the actual height.

Each changed view is repainted. The encoder skips unchanged 4 × 4 blocks. The [client](../runtime/client.c) sends changed pictures immediately on live hosts and retries them on the usual schedule. A small edit near the top left can still cost a full 64 KiB picture. The phone can briefly show parts of two frames during a large update. The drawing buffer uses 2 MiB plus a previous-frame cache of 512 KiB or 960 KiB and the font atlas.

For a fixed title or status line, a custom phone layout can reserve space above the canvas for a [native label](../layout/phonekit/ui.py) updated with [phone_text](../runtime/phone.h). The game places these labels when it loads the layout. Each app has ten dynamic text slots of up to 511 bytes each. They cannot track arbitrary Yoga positions, clipping and scrolling, so the standard renderer keeps the whole view in one coordinate system.

## Limits

Full Uniwind, animated touch gestures, nested text styles, general SVG and arbitrary Expo modules aren't available.
[Markdown](markdown.jsx) shows link destinations as text. Split long documents into pages.

### Troubleshooting

- Missing Yoga, hermesc or TLS library? Check that this shell uses the same absolute `RNPS5` as bootstrap.
  If the Hermes revision differs, bootstrap into a fresh folder.
- Bundle fails on an import? Check [available adapters](bundle.cjs). Replace unsupported dependencies or
  supply a React implementation. Installing an Android module alone won't make it run.
- Press does nothing? Check the selected row first. Its handler takes precedence over `onButton`.
- Seeing stale images or build options? Run `make -C examples/rnnotes clean` and repeat the build.
  For a JS error on the phone check the app log for `React Native:`.

## Toolchain

On Linux, install Bash, curl, bzip2, OpenSSL, Git, a C++20 compiler, Make, CMake, Ninja, LLVM with Clang and LLD, ICU and Readline development headers, xxd, Node 24 with npm, Python with Pillow and NumPy, DejaVu Sans and the [PS5 payload SDK v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50). The [SDK workflow](../../.github/workflows/react-native.yml) lists Ubuntu packages and checks the SDK download.

Setup downloads sources and builds [mbedTLS 3.6.8](setup-tls.sh). The [JS dependencies](toolchain/package.json)
include React 19.3.0, React Native and codegen 0.88.1, scheduler 0.28.0 and esbuild 0.25.12.
After setup the example builds offline.

The [bootstrap script](bootstrap.sh) builds the host compiler and PS5 runtime from the same pinned Hermes revision. The [PS5 patch](toolchain/hermes.patch) omits two alignment checks and reports no process memory statistics. The [npm lockfile](toolchain/package-lock.json) supplies the renderer, Yoga and JS build tools. No separate React Native checkout, T3 checkout or pairing is needed. Keep `RNPS5` set in new shells and run setup again when the pins change.

## Owned 512 × 1024 (experimental, desktop only)

`screen(app, owned=True)` puts eight 256 squares at 512 × 1024 over the 384 × 640 layout. The squares show only once all
eight are in. Treat this as a desktop experiment until a matching host and provider pass console checks.
`RN_NATIVE=1` is a separate desktop renderer test. It cannot be combined with `RN_SETTLE`. [owned.h](owned.h) is the app side:
it takes one paint as both `encodeNative` and `encodeHD`, writes the squares through a provider you pass in, and keeps
`TXT_FRUITBASKET_S0..7` and `INT_OWNED_READY` in a safe order. With no provider it shows the 384 × 640 layout as before.
`python3 tests/owned_present_test.py` runs it on the desktop SDK.

[client.c](client.c) uses it only when built with `RN_SETTLE=1` (in its own build folder, e.g.
`make RN_SETTLE=1 B=$TMPDIR/rn-settle`). Then the 384 × 640 pictures stay the live view, and after about 1 second with
no input and no change the client encodes the last paint as eight squares and hands them to owned.h
([settle.h](settle.h)). Any press, new frame or close goes back to the live view in the same tick. If the screen keeps
changing just after it settles, the wait doubles, up to 16 seconds, and shrinks again once things stay calm. The
provider comes from `RN_SETTLE_PROVIDER=path/to/provider.h` (it defines `rn_settle_provider()`). Without one nothing
extra runs. `python3 tests/owned_settle_test.py` runs it on the desktop SDK against a provider timing model.

With `FB_OWNED_PORTRAIT=1` as well (and no `RN_SETTLE_PROVIDER`), the snapshots go to phoned through the SDK's own
transfer ([phone_owned.h](../runtime/phone_owned.h)) via [owned_link.h](owned_link.h): each snapshot goes whole, and the
squares show only once phoned says its provider has all eight of that very snapshot. A newer frame, a press or a close
drops it. On a phoned without owned snapshots it takes no snapshots at all and keeps the 384 × 640 pictures. The app's
log says which (`owned: ...` lines: sent, showing 512 × 1024, back to 384 × 640 and why). `python3
tests/owned_rn_link_test.py` runs it on the desktop SDK against the real transfer code in one process.

The order rests on how [client.c](../runtime/client.c) sends values, which a provider has to live with:

- A tick sends its ints before its texts. owned.h writes a name one tick before its ready bit, and clears a name one tick
  after its bit.
- Values go out as UDP with no per-value reply, and everything is resent every 5 seconds. If the packet with a name
  gets lost but the later ready int arrives, a square can show its old picture or nothing for up to 5 seconds.
- A text set back to the value the host already has isn't sent. So a square that's dropped and made again gets its name
  cleared in one tick and written in a later one, so the host sees the change and looks the picture up again. It's not
  known yet whether the game looks it up again when the same name arrives a second time.
- A changed frame replaces only the squares that changed, in place, while they show. Without double buffering the
  phone can show parts of two frames for a moment, like the other modes.
- Pictures and ints travel separately. When the squares stop showing, the 384 × 640 pictures are redrawn in the same
  tick, but they can land after the int, so the phone may show an older frame for a moment.

## Legacy Canvas example

[Notes](notes.jsx) uses React state, a scroll view and [Markdown](markdown.jsx). Use the [Canvas probe instructions](../../docs/architecture/rn-probes/canvas/README.md). You can skip the T3 checkout, mobile dependencies and pairing. From the repository root, run

```sh
make -C docs/architecture/rn-probes/canvas ENTRY=../../../../sdk/react-native/notes.jsx check-canvas build/renderer.elf build/rncanvas.elf
```

Use Up and Down to scroll. Right shows titles only and Left restores the notes. To try your own screen, set ENTRY to the absolute path of a JSX file that exports a default component. Build both ELF targets and omit check-canvas, which expects this example's controls. The app still shares Canvas's name, icon and runtime. Run one Canvas renderer at a time.

Markdown renders headings, emphasis, quotes, lists, code and link destinations. It falls back to plain text when a block exceeds its view budget. Split long documents into pages before mounting them. Links are display only.
