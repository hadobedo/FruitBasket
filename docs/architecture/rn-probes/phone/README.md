# React Demo on the phone

Verified on PS5 with FruitBasket 0.2.8. The phone showed “React Native” and “0 presses”. Cross on **Add one** changed the text to “1 press”. Three more presses produced commits 2, 3 and 4. Leaving the app and opening it again showed “4 presses”.

[Counter](counter.js) uses React state and React Native's production Fabric JS renderer. [The host](../../../../sdk/react-native/fabric-host.js) supplies a minimal private interface. The phone entry reads the latest committed RCTView with three RCTText children. [The renderer](renderer.cpp) runs in its own PS5 process on a 2 MiB thread. [The phone app](app.c) sends a press over loopback and binds the resulting strings to [three native labels](layout.py). The layout, styling and button are FruitBasket controls. There is no PC service, React Native C++ mounting layer, Yoga layout or general style support.

## Reproduce

Build Hermes per the [probe guide](../README.md) and install the [JS packages](../fabric.md#desktop-renderer-test). From this directory run:

```sh
make check-renderer
make build/renderer.elf build/rndemo.elf
```

The first command starts a temporary desktop renderer and checks the phone bindings through two presses. The second builds the two PS5 processes. Start the renderer first, then the phone app. The renderer exits after 15 minutes without requests. Restart both processes for a fresh test. No startup entry is installed.

This single-client demo accepts one outstanding press at a time. The phone retries until it gets a matching response. Repeating the same sequence number returns the previous frame without advancing state. With the renderer offline the phone can keep showing the last frame. Closing the phone screen leaves the React tree mounted.
