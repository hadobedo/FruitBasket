# Hermes and phone display trial

**Console incident.** The original FruitBasket Trial combined a phone UI with a Hermes job. The host received Run Hermes, lost the app heartbeat four seconds later and the user reported a console kernel panic. No result was logged. The cause is unknown. A worker stack difference might explain an app failure, but does not establish why the console panicked. Do not repeat this combination on hardware.

The current app, Chat View, only shows pictures. It contains no Hermes runtime and submits no jobs. The engine and worker tests run separately on desktop. The standalone engine program is kept as a build reference. Neither test implements React Native or connects to T3.

## First PS5 run

With the game running and FruitBasket 0.2.9 active, the standalone program returned PASS. The 1,163-byte bundle produced the expected result for 1,000 objects and a Map, then the promise callback set the answer to 42. The following timings in milliseconds come from one run.

| Create VM | Evaluate and drain promises | Force GC | Destroy VM |
|---:|---:|---:|---:|
| 3.2 | 0.3 | 1.8 | 0.9 |

Hermes reported 404 KiB allocated in an 8 MiB heap before collection and 284 KiB after. The original phone app registered and drew its screen before the incident. Its first layout had no entry focus. Grouping the actions fixed navigation and the host received the button press. The desktop worker test passed 50 cycles. These observations do not establish sustained memory use or rendering performance.

## Build

Work in this directory. The display app needs Pillow, NumPy and DejaVu Sans. Only the engine targets need the pinned [engine build](../README.md) and matching bytecode compiler. The trial stays out of normal FruitBasket builds, store packages and releases.

```sh
make test
make                 # Chat View only
make engine-test worker-test  # desktop
make standalone      # cross-compile only
```

The UI test checks the two picture buffers, reopening the page and both focus bindings. The engine and worker tests use real Hermes. Set `RNPS5` to the source and build directory if it differs from `$TMPDIR/rnps5`. The desktop engine needs ICU and the Boost.Context library from the host build.

## Display check

After recovery the clean 0.2.9 host accepted Chat View and its 65,536-byte picture. On game build 01.002.001, Moonlight showed both samples. Left and Right changed the picture and label together. Back returned to the list and opening Sample B directly also worked. Start at 14 px for body text. The 11 px sample was harder to read, especially the timestamps. TV viewing distance remains untested.

On the same host, [Starter](../../../../apps/starter) ran a plain C job, reported 25 primes through 100 and 168 through 1,000, and restored the saved limit after an app relaunch. This confirms a simple SDK job can complete on hardware. It does not identify the cause of the earlier panic.

Open Chat View and select Sample A (11 px) or Sample B (14 px). Release the controls and switch with left and right. Read the timestamps, last message and message box from the same seat. Check that Back returns to the size list. The app logs each queued picture in `/data/fruitbasket/apps/chatview/chatview.log`. A queued picture alone doesn't prove that the display changed.

## Limits

Heap values describe JS memory. They exclude native allocations, stacks, graphics and the rest of the process. One forced collection doesn't measure worst-case pauses during normal use. Hardware lifecycle, resident memory and game frame time remain unverified.

## Worker stack investigation

[The PS5 measurement](stack_info.c) reported 65,536 bytes for a new default pthread. The [desktop sweep](stack_test.c) ran the same Hermes workload in isolated child processes with core files disabled. A 64 KiB stack produced SIGSEGV. At 128, 256, 512, 1024 and 2048 KiB, all ten VM cycles per size completed. The host OS, C++ libraries and VM configuration differ from PS5. This reproduces a user-space failure mode, not the console panic.

The optional `make stack-test` diagnostic reports a failure for any child that exits abnormally. The normal `make worker-test` now uses an explicit 2 MiB SDK worker stack and passed 50 cycles. The separate [one-shot worker](stack_worker.c) checks its actual stack before creating Hermes. Its desktop run passed. With the game closed, one isolated PS5 run confirmed 2,097,152 bytes and passed. VM creation took 1.7 ms, execution 0.3 ms, GC 0.7 ms and teardown 0.4 ms. The worker joined with status 0. This leaves the in-game SDK worker unverified. Keep the engine out of the display app.
