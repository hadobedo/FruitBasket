# Hello World

Select **Tap me** on the Native tab. Press R1 to switch to React Native. The count should stay the same. Press **Reset**, then L1 to check the Native tab. Both tabs share one app slot.

Cross activates the selected button. Right does nothing on the React Native tab. Circle returns to Native, then leaves the app. The count lasts until the app stops.

## Build

For **0.2.0**, follow the [React Native setup](../../sdk/react-native/README.md#build-a-standalone-app). From the repo root, run

```sh
make -C apps/hello HYBRID=1 test check release
```

Open `apps/hello/build/hybrid/frames/sheet.png` to compare the desktop frames. Install `apps/hello/build/hybrid/install-hello.elf` on the PS5. The first switch to React Native can take a moment. It uses 384 × 640 pictures and a 9:16 layout.

For **0.1** (C only), run `make -C apps/hello test release`. This is the version bundled by the root release build. The installer is about 0.4 MB, compared with 10 MB for both tabs.

## Follow a tap

1. [App.jsx](App.jsx) sends `tap` when you press the button.
2. [app.c](app.c) increments the count and updates both views.
3. [layout.py](layout.py) binds the native labels and progress bar. The React Native tab reads the same values through `NativeModules.FruitBasket`.

[Add a React Native page to your own app](../../sdk/react-native/README.md#react-native-on-a-page-of-a-c-app)
