# React Native on the PS5 (no companion)

Research for #6. The goal is real React Native running in a FruitBasket app on the console, talking straight to an existing T3 Code server on the LAN. No PC-side helper process.

**[Canvas rendered a scrollable React screen on PS5](rn-probes/canvas/README.md).** The production Fabric JS renderer committed nested views. Yoga laid them out on the console. A custom renderer drew the thread list on the phone. Up and Down scrolled the cards, and Right filtered six local examples to three. No T3 data was used. The [earlier counter](rn-probes/phone/README.md) used three fixed labels.

Hermes ran in a separate process on the console. The original in-app Hermes worker remains suspended after a console panic. The [first PS5 trial](rn-probes/trial/README.md) executed embedded JavaScript, drained a promise, collected garbage and destroyed the VM with the game running. A later run from the phone app lost its heartbeat after the button press. The user reported a kernel panic. The cause remains unknown. A separate 2 MiB worker passed once on PS5 with the game closed. The current display app excludes Hermes. We compiled 221 of 222 sampled React Native C++ files. We haven't linked a complete React Native app or connected a client to T3. Long-session stability and memory use alongside the game remain unmeasured.

See the [SDK architecture](README.md) and [probe sources, patches and build notes](rn-probes/README.md).

## What I checked, and how

| | Pin |
|---|---|
| PS5 payload SDK | `~/.local/opt/ps5-payload-sdk`, libc++ 18.1, run through host clang 23.1.7 (`LLVM_CONFIG=/usr/bin/llvm-config`; the SDK's default `/usr/lib/llvm21` has no `ld.lld` here) |
| React Native | [v0.88.1](https://github.com/facebook/react-native/tree/v0.88.1) (`c30b7f8`) |
| Hermes | [hermes-v260318099.0.5](https://github.com/facebook/hermes/tree/hermes-v260318099.0.5) (`9a115f1`), the `sdks/.hermesv1version` in RN 0.88.1 (Hermes V1) |
| RN third-party | Folly 2024.11.18.00, fmt 12.1.0, double-conversion 1.1.6, fast_float 8.0.0, glog 0.3.5, Boost 1.83 (Android) / 1.84 (iOS), from `packages/react-native/gradle/libs.versions.toml` |
| T3 Code | [`6805981`](https://github.com/pingdotgg/t3code/tree/6805981a7bab4fed548013aa1d05d34622e972d6) (same as the review). Local server: `0.1.17-nightly.20261213.6145` |

Initial research builds went into `$TMPDIR/rnps5` (`~/.cache/tmp`). The initial compile survey preceded the hardware trial. The only request to T3 was an unauthenticated `GET /.well-known/t3/environment` on localhost.

## Build results and source review

### Toolchain and engine

- **C++20 link test.** A probe using threads, atomics, `shared_mutex`, exceptions, RTTI, `thread_local`, `std::format`, `mmap`/`madvise`/`mprotect`, `pthread_attr_get_np`, `CLOCK_THREAD_CPUTIME_ID`, `kqueue` and TCP sockets links into a PS5 ELF. The result only needs `libkernel_web`, `libSceLibcInternal` and `libSceNet`.
- **PS5 gaps found so far:** no `MAP_NORESERVE`, no `pthread_getattr_np`, no `pthread_get_name_np`, no separate `libm` (math is in libc; CMake checks want `-lm`, so I linked an empty stub `libm.a`). The target defines `__FreeBSD__=9`, `__SCE__`, `__PROSPERO__` and has a 32-byte `__BIGGEST_ALIGNMENT__` and default `new` alignment.
- **Yoga** (RN's copy, 19 files) compiles and links for PS5. The same test on the PC gives the expected layout.
- **Hermes V1 lean VM + JSI** (`hermesvmlean_a`, no compiler on the console) builds for PS5 with the payload SDK's CMake toolchain and a host `hermesc`. That took:
  - `-DHERMES_UNICODE_LITE=ON -DICU_FOUND=1 -DHERMES_ENABLE_INTL=OFF -DHERMES_ALLOW_BOOST_CONTEXT=0 -DHERMES_ENABLE_DEBUGGER=OFF -DHERMES_ENABLE_TOOLS=OFF`, plus `-L<stub>` for `libm`.
  - A small patch, all FreeBSD branches Hermes is missing: `MAP_NORESERVE` → 0, `MADV_FREE` to return memory, `pthread_getthreadid_np`, `pthread_attr_get_np`, `CLOCK_THREAD_CPUTIME_ID`, empty thread name, stub page-fault and RSS counts. The patch disables two llvh alignment assertions for the target. The 32-byte case showed 8-byte alignment with zero inline elements. Check the ABI before relying on this build. Measure resident memory independently because the patched counters are stubs.

  - A probe that runs `hermesc`-compiled bytecode through `makeHermesRuntime` + JSI (1,000 objects, `Map`, a Promise drained from the microtask queue) links into a **3.7 MB stripped PS5 ELF**. The same program built for the PC prints the expected result. The GC is Hades, JIT is off.
- **Folly:** all 29 files RN builds for Android compile for PS5 with RN's own flags. That needed one patch: `folly/lang/Exception.cpp` assumes FreeBSD means FreeBSD's `libcxxrt`, but the SDK ships LLVM `libc++abi`. Treat `__SCE__` like Linux+libc++. I used the system Boost 1.92 headers instead of 1.83, and a stand-in for glog.

### Fabric and the C++ platform host

RN 0.88.1 ships a [`ReactCxxPlatform`](https://github.com/facebook/react-native/tree/v0.88.1/packages/react-native/ReactCxxPlatform) and `platform/cxx` variants of the view, text, scrollview, image, graphics and text-layout code. That's a ready-made out-of-tree host: `ReactHost` (Hermes, bridgeless, TurboModules), `IMountingManager` (we implement `executeMount`), `IHttpClient`, a Boost.Beast `WebSocketClient`, `NetworkingModule`/`WebSocketModule`, timers and message-queue threads.

The [PS5 compile sweep](rn-probes/fabric.md) produced **221 objects from 222 files**. These include the host, Hermes integration, scheduler, UI manager, shadow tree and mounting code. Generating the module specs cleared 12 failures. Only Metro's `DevServerHelper.cpp` still needed OpenSSL headers. It compiled separately with desktop headers. That check says nothing about linking OpenSSL on PS5.

The [desktop JS renderer test](rn-probes/fabric.md#desktop-renderer-test) passed 20 fresh embedded Hermes runs with an in-memory UI manager. The C++ sweep uses a logging stand-in. The next milestone is to link a headless host without Metro, then mount, update and unmount a small View/Text tree.

**The C++ text layout is a stub.** [`platform/cxx/TextLayoutManager.cpp`](https://github.com/facebook/react-native/blob/v0.88.1/packages/react-native/ReactCommon/react/renderer/textlayoutmanager/platform/cxx/react/renderer/textlayoutmanager/TextLayoutManager.cpp) returns the minimum size for every string. We must write real text measuring and line breaking.

### T3 server and client

[T3 Code](rn-probes/reader/README.md) runs the UI, pairing, history, tool summaries and approval checks on the console. The direct build connects to the T3 server over plain LAN HTTP and WebSocket. This exposes credentials and messages to anyone able to observe traffic. It was enabled for this trusted-network test only. The separate HTTPS gateway build remains available.

### Already in FruitBasket

- [`apps/fruitbasket/net.c`](../../apps/fruitbasket/net.c): payload HTTPS through `libSceHttp`/`libSceSsl` can't verify any certificate authority (measured, verify error `0x20`). FruitBasket accepts that error and checks SHA-256 instead.
- The only free-form drawing surface is the [live page](../apps.md#live-pages-and-controller-input): one 256 × 256 BC7 mode 6 picture, up to 30 fps, with DualSense buttons (`PHONE_LIVE_PAD`).
- [`phone.h`](../../sdk/runtime/phone.h): `app_tick`, `app_event` and job completions all run on one main loop. The keyboard takes 255 UTF-16 units. `kernel_*` calls go through one lock (`kwrap.c`).

## Hypotheses (not tested)

- The smoke test completed with a 64 MiB JS heap cap. It requested a 4 MiB initial heap and Hermes reported 8 MiB before forced collection. Total resident memory under a realistic load is unknown.
- Boost.Asio picks `kqueue` because the target says FreeBSD. Payload sockets work with blocking calls in FruitBasket today. `kqueue` on them is unproven, and `BOOST_ASIO_DISABLE_KQUEUE` is the fallback.
- Startup and size: lean Hermes alone is 3.7 MB. Fabric, Folly, Boost.Asio, glog and fmt should bring the ELF to roughly 12–25 MB. The JS for React 19 + RN core + Effect + the client-runtime slice we need should be 2–5 MB of bytecode. I expect cold start in the low seconds. All of this needs measuring.
- Drawing: a 256 × 256 frame is about 32 characters per line at an 8 px font. Readability on a TV is the biggest unknown in the whole plan. A simple mode 6 encoder for 4,096 blocks should take a few ms per frame on one core. Only re-encode changed blocks.
- The console verified the pinned certificate on the temporary HTTPS endpoint using TLS 1.2.

- Without Hermes `Intl`, the date/number formatting T3's code calls should work through FormatJS polyfills (DateTimeFormat, NumberFormat), at the cost of bundle size and startup. The other choice is cross-compiling ICU, which is a big job.
- RN's own threads (JS thread, background executors) never touch `kernel_*`, so `kwrap` shouldn't matter. Every `phone_*` call must still happen on the FruitBasket main loop.

## Blockers, biggest first

1. **Native integration.** Canvas already draws a subset of React Native components and styles on a 256 × 256 live page. It uses its own UI manager, Yoga, software drawing and controller input. Full Fabric C++ mounting, event dispatch and list virtualization remain open.
2. **Text.** Canvas wraps and measures printable ASCII with a bitmap font. Chat needs Unicode, fallback fonts and shaping. Test readability from a TV seat.
3. **The RN build system for a new platform.** Integrate the tested `FBReactNativeSpec` generation and generate `rncore`, build real glog, and write one CMake superbuild for Hermes + Folly + fmt + double-conversion + fast_float + Boost headers + ReactCommon + ReactCxxPlatform. Carry the Hermes and Folly patches until upstream takes them.
4. **Networking.** Direct on-device pairing, live updates and reconnects remain open.

5. **Memory, lifecycle and hardware unknowns.** Measure repeated phone use, host and game restarts, and GC during sustained rendering.

## Reuse

| Reuse as-is | Adapt | Write new |
|---|---|---|
| Hermes V1 (lean VM), JSI, Yoga, Fabric core, RuntimeScheduler, `ReactCxxPlatform` (`ReactHost`, threads, timers, TurboModule provider, WebSocket client) | Hermes OS layer + Folly `Exception.cpp` patches, `hermesc` from the matching tag for bytecode | `IMountingManager` + rasterizer + BC7 encoder |
| Metro + `@react-native/metro-config` 0.88.1 for bundling on the PC (the build step only; the app gets the `.hbc`) | `client-runtime` / `contracts` / `shared` from T3 at a pinned commit, tree-shaken to auth + connection + shell/thread streams | Text measuring and drawing |
| FruitBasket live page, pad input, keyboard, jobs, settings, store packaging | `PlatformConstants`, `DeviceInfo`, `AppState` modules set for the phone | `IHttpClient`, pairing screen, a FruitBasket TurboModule (`phone_*`, keyboard, settings) |

## Proof stages

Keep integrated console testing paused until the incident is understood. Separately assess a 256 × 256 chat sample on a TV before investing in the full build. Stage 0 is a build check. Record measurements on a console for stages 1–5.

| # | Gate | Passes when | Rough effort |
|---|---|---|---|
| 0 | Reproducible build | One `make` builds Hermes/Folly/RN for PS5 from pinned sources plus patches. Codegen output checked in or regenerated. The probes from this doc rebuild. | 1–2 weeks |
| 1 | Hermes on hardware | The bytecode probe runs in a FruitBasket app with the game running. Record heap cap, RSS, cold start, GC pause, 50 phone open/close cycles with no leaks. The game frame rate doesn't change. | 2–4 days |
| 2 | Headless React | `ReactHost` loads a Metro-built `.hbc`. `AppRegistry` renders View/Text/Pressable. Mount transactions are logged. Timers, microtasks, re-renders and unmount are correct. | 2–3 weeks |
| 3 | Pixels and input | A FlatList of 200 rows scrolls at 20+ fps on the live page. Text is readable on a TV from the couch. Pad focus moves and presses register. Stale events after unmount are dropped. | 3–5 weeks |
| 4 | Direct T3, read-only | Verify the encrypted connection, pair in memory, show a live thread list and one thread, reconnect after sleep and handle expiry. | 2–4 weeks plus transport validation |

| 5 | Ship-ready | Packaged through the store. Survives host takeover and game restart. Memory stays flat over an hour. Send a message with confirmation (needs `orchestration:operate`). | 2–3 weeks |

**An optimistic estimate is 12–20 focused engineer-weeks.** That assumes one engineer familiar with C++ and React Native, no redesign after hardware testing, no ICU or Expo port, and read-only T3 until stage 5. Budget separately for verified transport and protected storage. If Hermes exceeds the memory budget or the live page is unreadable, revisit the [C client](README.md) before committing to the port.

## Connection requirements

Use authenticated encryption even on the LAN. Reject an untrusted server. Keep credentials in memory until protected storage is available. Keep them out of logs and preferences. Start with read-only access and test revocation. Expose only the UI and services the app needs to JavaScript.

## Open questions

- Does upstream want the Hermes FreeBSD/PS5 `OSCompat` branches, or do we carry the patch? The same question goes to Folly.
- Is the `SmallVector<T, 0>` alignment difference a clang PS5-ABI quirk or a bug?
- Can we get a bigger live surface than 256 × 256 without touching the game? If not, gate 3 decides whether chat text is usable at all.
- Do startup subscriptions need more than `orchestration:read`? Check while building stage 4.
