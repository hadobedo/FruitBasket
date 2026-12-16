# FruitBasket 0.3.0 architecture review

[Browse 14 UML diagrams](fruitbasket.html) · [Edit the PlantUML source](fruitbasket.puml)

**Keep the Python layout compiler, public C API and existing app protocol.** Give apps one predictable way to update the UI from background work. Use a small T3 client to prove it. Treat a React Native platform and a 16-app host as separate experiments with their own release checks.

## What “current” means

Views 1–11 describe the 0.2.9 baseline at `fe61736`. Views 12–14 are proposals. See the [0.3.0 plan](../plans/0.3.0.md), [capacity rollout](capacity.md) and [hardware trial](rn-probes/trial/README.md) for the implementation and test results.

## Reading the current system

| Views | What owns the state | Design consequence |
|---|---|---|
| 1–3 • Processes, build, UI | [Phonekit](../../sdk/layout/phonekit/app.py) emits screens, event IDs, pictures and metadata. [app.mk](../../sdk/app.mk) links the client into each app. | A client improvement needs an app rebuild to use it. Preserve the wire format for already installed apps. |
| 4–5 • Registration and lifecycle | The [client loop](../../sdk/runtime/client.c) owns callbacks, time, retries, dirty values and visibility. ACK, screen delivery, phone readiness, focus and app visibility are distinct. | Initialize before connecting. Re-register and replay state after a host change. Never repeat a user command just because state was replayed. |
| 6 • Rendering | [phoned](../../sdk/runtime/host.c) keeps per-app rows and projects the visible list into shared game models. The [layout rules](../../docs/internals.md#rules-learned-the-hard-way) constrain focus and screen identity. | Reuse fixed pages and update values. A hidden page must surrender focus. Don't rebuild screens on each render. |
| 7 • Services | [phone.h](../../sdk/runtime/phone.h) combines local preferences, logging, system notifications, host requests, game access and keyboard input. [Keyboard work](../../sdk/runtime/text_input.h) already completes on the app loop. | Separate ordinary UI from advanced game services. An optional JS client needs no access to arbitrary game calls or memory. |
| 8 • Audio | [audiod](../../sdk/audiod/audiod.c) receives PCM directly from apps. The host supplies identity, visibility and [speaker policy](../../sdk/runtime/audio_settings.h). | Keep real-time samples out of general job queues. Test mixer and host versions independently. |
| 9–10 • Distribution and updates | The [store](../../apps/fruitbasket/app.c) installs packages. The [supervisor](../../sdk/runtime/host.c) owns launch, replacement, crash policy and recovery. [Payload menus](../../docs/menus.md) can exchange files outside the phone protocol. | Preserve ownership tokens, staged store updates and safe handoff. An installed package, running process and visible tile are different states. |
| 11 • Capacity | Active slots, session history, icon slots and mixer state share a count. The game grid has its own hard limit. | Changing one constant breaks assumptions across process boundaries. |

## 0.3.0 in merge order

1. **Freeze observable behavior.** Start with the plan's API table and lifecycle timeline. For every public call record minimum host, capability, fallback, allowed thread, blocking time, completion, ownership and error family. Preserve numeric values. Give each family a status-name helper. Test old ACK lengths, missing caps, host reset and Needs-screen re-registration before moving code.
2. **Name the existing slots.** Add named text, integer and page IDs beside existing event and picture IDs. Reserve numbered references first, then allocate deterministically. Reject collisions after C-name normalization, duplicate reservations, overflow and more than 32 bindings per value. Keep raw numbered layouts working. Generate the header and preview summary from the same allocation. Emit a machine-readable manifest only when the JS experiment consumes it.
3. **Make preview and tests work without the PS5 toolchain.** Move compiler discovery behind console targets. Route preview through [render.py](../../sdk/tools/render.py). Use a fake clock, recorded UI and scripted host events behind the real callback loop. Keep game calls unavailable by default. Run the same app fixtures through preview and tests for empty, loading, filled and failed states. Confirm unchanged generated output for legacy layouts.
4. **Add bounded background work.** Start with one worker and a bounded completion queue. Keep all UI mutations on the app loop. Copy or transfer inputs explicitly. Return busy when full. Each completion carries an owner and generation. Always release results, even after cancellation. Stop accepting work before optional shutdown cleanup. A page change invalidates a page fetch, never an accepted install or message send. Use finite timeouts for blocking operations. A long-lived T3 subscription needs its own I/O loop so it cannot occupy the only worker.
5. **Prove the design in real apps.** Test [List Demo](../../apps/listdemo/app.c) across reorder, deletion and a 33rd item. Preserve selection by stable ID. In [Keyboard Test](../../apps/imetest/app.c), cancellation keeps the last accepted text. It already uses asynchronous input, so avoid wrapping it in another worker. Migrate one store fetch before changing installs. Build the two-page starter from these patterns, include one saved preference and a visible error, then add the planned metadata check.
6. **Extract host code only along tested boundaries.** First separate admission and page placement as pure decisions. Next isolate audio serialization. Keep the existing host loop, game adapter and process boundaries. Split supervision from presentation when each has regression coverage. No new daemon or protocol revision is needed for steps 1–5.

### Three text limits

The plan conflates labels and rows. [Ordinary text](../../sdk/runtime/proto.h) has 511 UTF-8 bytes plus NUL. Each [row title or subtitle](../../sdk/runtime/proto.h) has 255 bytes plus NUL. The [keyboard](../../sdk/runtime/phone.h) accepts 255 UTF-16 code units. Keep the full draft separately. Split display text at character boundaries, preferably words, and test emoji, accented characters, empty input and exact limits. Never send the clipped preview as the prompt.

## Capacity rollout

**Ship a clear “all 8 slots in use” message first.** The store itself uses a slot. [Registration refusal](../../sdk/runtime/host.c) currently logs the failure. Report actual host admission to the store, distinguish disabled and failed launches, and avoid repeated launches while full. Keep the old host fallback conservative if the reason is unknown.

- Separate the active registry from session history. [GO already holds 32 entries](../../sdk/runtime/host.c). [g_seen still holds eight](../../sdk/runtime/host.c). Test history load, save and exhaustion across changes of owner. If history cannot safely track another screen, defer it and show why. Do not evict a screen the game still references.
- Bound both placement and [grid publication](../../sdk/runtime/host.c) to eight custom entries on page one. [hp_keep](../../sdk/runtime/home_pages.h) can return all apps when counts are unknown. With 16 registered and room for only two custom tiles on page one, 14 need overflow space. Eight overflow tiles leave six unreachable. Prefer a third page reusing the eight-tile design. Version page state and keep eight painted [icon slots](../../sdk/runtime/owntex.c) with glyph fallback. Limit admission to reachable slots when pages are off or incompatible.
- [AUDIO_READY](../../sdk/runtime/host.c) compares exact versions and the [mixer](../../sdk/audiod/audiod.c) checks packet size. Keep the v4 wire struct fixed at eight. Add a counted v5 format with length checks and explicit negotiation. New mixers must still advertise v4 compatibility to old hosts. Prefer v5 once mutually confirmed, with no downgrade on a late v4 announcement. Keep PCM v1. During rollout cap active slots at eight with a v4 mixer.
- Run old/old, old/new, new/old and new/new host/mixer pairs. Test 0, 1, 8, 9, 16 and 17 apps, pages off, no free first-page room, repeated updates past 32 distinct IDs, host takeover in both directions and interrupted updates. Verify each admitted app is reachable exactly once and audio follows its owner. Defer incompatible handoffs until the next game session. Keep 16 disabled until console tests pass.

## T3 Code as the proving app

[T3 mobile at 6805981](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/package.json) already uses React Native 0.88.1, Expo and native terminal, source and diff modules. Its [shared client runtime](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/packages/client-runtime/package.json) exports RPC, environment, thread stream and history utilities. The [RPC client](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/packages/client-runtime/src/rpc/client.ts) includes shell and thread subscriptions. Pin this revision for a prototype and verify the actual server handshake. Their PS5 compatibility is untested.

### Direct connection to T3

The target is a standalone PS5 client. View 13 records the earlier companion idea for comparison. The updated design
connects to the existing T3 server directly. The PS5 runs React Native and the client code. The server keeps running
the coding agents and working with the project files. No extra service sits between them.

[Mobile platform bindings](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/src/connection/platform.ts)
depend on Expo network and app state, persistence, wakeups and client metadata. Supply PS5 implementations of the
small subset used by the [connection runtime](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/src/connection/runtime.ts).
Start with the upstream session and subscription code. Test its JS dependencies and platform assumptions before
committing to upstream UI reuse.

**First demo** — open T3, select a thread, see a reply arrive, leave and return without losing your place.

1. Replay recorded shell and thread fixtures. Keep a stable thread ID across reorders, show at most 32 rows, and
   page long text. Discard updates for previous selections. Coalesce display changes and refresh on revision gaps.
2. On hardware, pair with an existing server over an authenticated, encrypted connection. Verify certificate checks
   and session revocation. Keep sessions in memory until protected persistence is available. Keep provider credentials
   on the server. Start read-only.
3. Add keyboard input and explicit destination confirmation. Preserve the full draft, report unknown send outcomes
   and reconcile before retrying. Leave terminals, file editing, approvals and full diffs outside the first demo.

### What would count as React Native?

See the [PS5 build results and hardware checks](react-native-ps5.md) for the standalone port.

A JS binding that calls named setters is useful, but it does not implement [Fabric](https://reactnative.dev/architecture/fabric-renderer). React Native's [render, commit and mount pipeline](https://reactnative.dev/architecture/render-pipeline) expects a host that can apply changes to native views. FruitBasket currently changes values in prebuilt screens. A real port is an [out-of-tree platform](https://reactnative.dev/docs/out-of-tree-platforms).

1. In a separate app process, prove a compatible JS engine, JSI, C++ runtime, timers and scheduling on hardware. Measure cold start, memory, idle CPU and repeated close/open cycles against the C demo. Keep JS and garbage collection out of phoned.
2. Mount one actual RN component tree with View, Text and Pressable. Map a bounded subset to predeclared slots. Support insertion, removal, text measurement, layout, focus, press, keyboard completion and teardown. Explicitly reject unsupported layouts. Test stale events after unmount. If only setters work, label the result a FruitBasket JS SDK.
3. If flexible layout is essential, compare a raster experiment using the [live page](../../docs/apps.md#live-pages-and-controller-input). A 256 × 256 frame occupies 65,536 bytes. At 30 fps that is 1.875 MiB/s before packet overhead. Measure text readability, encoding time, dropped frames and input latency on the console. Keep native labels for chat if text is hard to read.
4. Replay identical T3 fixtures through C and RN. Advance only if navigation, drafts, reconnects and long replies match, repeated mounts release resources, and the game remains responsive. Reassess Expo dependencies one by one after that. A working three-component renderer alone cannot run the complete upstream mobile app.

The [hardware trial](rn-probes/trial/README.md) covers Hermes and chat readability separately. No live T3 session or complete React Native runtime has been tested.
