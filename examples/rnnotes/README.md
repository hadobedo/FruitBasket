# RN Notes

Follow [SDK setup](../../sdk/react-native/README.md#build-a-standalone-app) once. From the FruitBasket root run

```sh
make -C examples/rnnotes test check release
```

1. Open `examples/rnnotes/build/open.png`. Look for “Field notes”, the bundled image and full notes.
2. Compare `down.png` for scrolling and `right.png` for titles only. The final `left.png` still shows
   titles. Press Right or Cross again in the app to restore full notes.
3. In [App.jsx](App.jsx), follow the selected Pressable to `toggle(!compact)`. Change a note and rerun
   `make -C examples/rnnotes test`. These are scripted frames, not an interactive emulator.

[layout.py](layout.py) gives the app its icon, slug and portrait screen. [Makefile](Makefile) picks the
React Native build. The release target writes `build/rnnotes.elf` and `build/install-rnnotes.elf` here.
Neither is bundled in the root release. [Copy the example](../../sdk/react-native/README.md#your-first-jsx-app)
to start your own app.

## Separate display experiments

Run `python3 examples/rnnotes/resolution_trial_test.py` to compare [two test frames](ResolutionTrial.jsx)
at three output sizes on desktop. See `$TMPDIR/resolution-trial/compare/` for phone-shaped previews.
The [owned portrait trial](resolution-trial/Makefile) uses its own slug and build directory.
Keep it offline. See [rendering limits](../../sdk/react-native/README.md#text-and-picture-quality).
