# Mount the upstream T3 screens

The [test app](index.jsx) imports [HomeScreen](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/src/features/home/HomeScreen.tsx), [ThreadFeed](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/src/features/threads/ThreadFeed.tsx) and [ThreadComposer](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/src/features/threads/ThreadComposer.tsx) through three small entry points. Keep the upstream checkout unchanged.

Follow the [SDK setup](../../../../../sdk/react-native/README.md#build-the-mobile-example), then run these commands from docs/architecture/rn-probes/canvas.

```sh
make READER=1 DIRECT=1 SCREEN=mobile check-screen test-sequence
for screen in home feed composer; do
  make READER=1 DIRECT=1 SCREEN="$screen" check-screen paint-screen || exit 1
done
```

The [JS check](check.js) verifies text at each step. The native test paints Home, opens the selected row with Right, enters a local draft and goes back with Left. Look in build/direct for mobile-open.png, mobile-right.png, mobile-draft.png and mobile-left.png. The first and last frames should match.

To build the isolated PS5 test, run `make READER=1 DIRECT=1 SCREEN=mobile build/direct/screen-test.elf`. Compare the four hashes on the worker PASS mobile line in /data/fruitbasket/rntrial.log with the desktop run of the same bundle. This checks rendering before the game displays the image.

The [profile](profile.cjs) combines the [home](../home/profile.cjs), [feed](../feed/profile.cjs) and [composer](../composer/profile.cjs) adapters. Every row opens the same sample exchange with the selected title. The SDK supplies a list and text input. Markdown, gestures, animations and provider icons have limited support. Pairing, real sends, attachment picking and approval decisions are outside this test. The [paired client](../README.md) supplies live data to the same components.
