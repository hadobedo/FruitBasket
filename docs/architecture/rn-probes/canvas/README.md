# Canvas

Open **Canvas → Open threads** on the phone. Use Up and Down to scroll. Hold either direction to repeat. Right shows active threads. Left shows all six. The data is local sample text.

The PS5 trial on FruitBasket 0.2.8 reached the last card and returned to the first. The header stayed put and the scroll indicator moved. React state changed the card list, badge text and color. The renderer ran alongside the game on a separate PS5 process. No PC companion or host upgrade was needed.

## Write another screen

[Threads](demo.jsx) and [Grid](grid.jsx) use the same renderer and phone app. Export a default React component. You can import local components and use JSX. The small platform adapter exposes View, Text, ScrollView and StyleSheet from the react-native module. The app can assign the probe's onButton callback to handle left and right. Up and Down scroll the viewport in 36-pixel steps. Reopening the page or changing filters returns to the top.

[The bundler](../render.cjs) includes the production Fabric JS renderer. [The SDK adapter](../../../../sdk/react-native/mount.js) reads its committed tree and flattens styles. [The renderer](renderer.cpp) builds a Yoga tree, measures text and clips the visible area. [The SDK painter](../../../../sdk/react-native/paint.h) draws a 256 × 256 frame and encodes it for FruitBasket. [The phone app](app.c) requests missing parts over console loopback and displays complete frames only. Scrolling reuses the layout. The renderer exits after 15 minutes without requests.

## Build and test

Use the [Hermes and Yoga sources](../README.md) and the [pinned JS packages](../fabric.md#desktop-renderer-test). Install esbuild alongside them. Run from this folder.

```sh
(cd "$TMPDIR/rnps5/codegen" && npm install --ignore-scripts --legacy-peer-deps --no-audit --no-fund esbuild@0.25.12)
make check-canvas
make ENTRY=grid.jsx check-canvas
make build/renderer.elf build/rncanvas.elf
```

The checks use the desktop Hermes VM, Yoga, the frame encoder and the SDK desktop fixture. Inspect build/top.png, build/bottom.png and build/active.png after each check. The two example screens share the same checks. Custom screens can use `make ENTRY=my-screen.jsx build/renderer.elf` without the demo assertions. Run one renderer at a time. Start the renderer before the phone app.

The hardware run used React.createElement. The equivalent JSX build produced byte-identical decoded top and filtered frames in desktop testing. Grid was tested on desktop and cross-compiled only.

## Supported subset

- Nested rows and columns, wrapping, flex growth and shrink, alignment, gaps, margins, padding, absolute positioning and numeric or percentage dimensions.
- Opaque #RRGGBB backgrounds, rounded fills, rectangular clipping, text alignment, line height and regular or bold DejaVu Sans. Printable ASCII only, sizes 10–28. The font atlas is generated locally.
- One vertical scroll viewport. The full tree is built in memory. The probe caps it at 512 nodes, 32 levels and 4096 bytes per label.
- This is a custom host for React Native's JS renderer. It does not implement the full native component library, C++ Fabric mounting, nested scrolling, images, gestures, delayed timers, rich text or virtualized lists. Unsupported styles may be ignored. Input and frame delivery have only been tested in short sessions.
