# React Native on FruitBasket

Start with [RN Notes](../../examples/rnnotes) for a JSX app or [Hello World](../../apps/hello/README.md) for a React Native tab in a C app. Both run on the PS5.

[Supported components and controls](reference.md) · [Troubleshooting](reference.md#troubleshooting) · [C apps](../../docs/apps.md)

## Build a standalone app

On Linux, install the [build dependencies](reference.md#toolchain) and [PS5 payload SDK v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50). Adjust the paths below and run these commands from the repo root. Use a dedicated `RNPS5` folder. Setup replaces its JS dependencies.

```sh
export TMPDIR="$HOME/.cache/tmp"
mkdir -p "$TMPDIR"
export PS5_PAYLOAD_SDK="$HOME/.local/opt/ps5-payload-sdk"
export RNPS5="$HOME/.cache/fruitbasket/rnps5"
bash sdk/react-native/bootstrap.sh
make -C examples/rnnotes test
make -C examples/rnnotes check
make -C examples/rnnotes release
```

Keep the same environment variables in new shells. After setup, RN Notes builds offline.

Open `examples/rnnotes/build/open.png` to see the first frame. On the PS5, run `rnnotes.elf` once or use `install-rnnotes.elf` to keep it. Both are in the same build folder.

## Your first JSX app

From the repository root in Bash, copy the four source files.

```sh
mkdir -p examples/myapp
cp examples/rnnotes/{Makefile,layout.py,App.jsx,mark.png} examples/myapp/
```

Set `APP := myapp` in the Makefile and `slug="myapp"` in layout.py. Change the name and description. Keep `header=False` and `screen(app)` for edge-to-edge portrait layout. Export your root component as the default export of [App.jsx](../../examples/rnnotes/App.jsx). Run `make -C examples/myapp test` and `make -C examples/myapp release`.

For a first edit, change “Field notes” in your copy. Compare `build/open.png` and `build/right.png`
after `test`. See the [example walkthrough](../../examples/rnnotes/README.md) for the expected changes.
Use `make -C examples/myapp check` before packaging.

## React Native on a page of a C app

[Hello World 0.2.0](../../apps/hello/README.md) shares one counter between C and JSX. It needs this branch of the SDK. The v0.3.0 tag predates this example.

```sh
make -C apps/hello HYBRID=1 test check release
```

Compare the tabs in `apps/hello/build/hybrid/frames/sheet.png`. An [earlier hardware trial](../../docs/architecture/rn-probes/trial/README.md) ended in a reported console panic. The cause is unknown.

1. In [layout.py](../../apps/hello/layout.py), use `App(header=False, tab_hotkey=2, ...)` without credits or a footer. Call `portrait.page(app, 1)` before adding other pictures.
2. In the [Makefile](../../apps/hello/Makefile), set `RN_PAGE := 1` before including `../../sdk/react-native/app.mk`.
3. In [app.c](../../apps/hello/app.c), forward initialization, ticks and events to [embed.h](embed.h). Publish changed values with `rn_embed_state(json)`. Handle button messages in `rn_embed_message` on the main loop.
4. In [App.jsx](../../apps/hello/App.jsx), read the shared state inside your component and send a message when the player presses the button.

```jsx
import React from 'react';
import {NativeModules, Pressable, Text} from 'react-native';

const host = NativeModules.FruitBasket;

export default function Counter() {
  const state = React.useSyncExternalStore(host.subscribe, host.getState);
  return (
    <Pressable accessibilityState={{selected: true}} onPress={() => host.send('tap')}>
      <Text>{state?.taps ?? 0}</Text>
    </Pressable>
  );
}
```

The page renders only while visible. Returning to it reads the current count. Circle goes back to page 0.

## Controller

Mark one `Pressable` as selected. Cross and Right activate it by default. Set `globalThis.padCross = true` to reserve Right for navigation. See [all controls](reference.md#controller).

### Keyboard

Use one `TextInput` with `autoFocus`. The PS5 keyboard returns the whole string when the player accepts. Keep the old draft on cancel or failure. See [keyboard events](reference.md#keyboard).

## Text and picture quality

Use `screen(app, high_resolution=True)` for small text. Build with `RN_ASPECT=1` to match the phone’s proportions. [Compare sizes and limits](reference.md#text-and-picture-quality).

## Build the T3 mobile example

Follow the [T3 Code port’s setup guide](https://github.com/hadobedo/T3Code-FruitBasket#build). Its [source](https://github.com/hadobedo/T3Code-FruitBasket/tree/main/src) shows how to handle keyboard input, page through chats and switch tabs with the D-pad.
