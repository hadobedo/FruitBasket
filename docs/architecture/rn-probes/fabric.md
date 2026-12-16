# Fabric compile sweep

This checks how much of React Native's C++ core (Fabric renderer, runtime, ReactCxxPlatform) compiles with the PS5 payload SDK compiler. It only compiles each file to an object on the desktop. Nothing is linked, run or mounted, and no hardware is involved.

Sources are the same revisions as the [probes README](README.md), checked out under `$TMPDIR/rnps5/src` (plus fmt, fast_float, double-conversion and glog headers). `inc/` holds the probe-only boost, double-conversion and glog headers from the earlier experiment. The overlay below uses the system Boost headers and the pinned double-conversion sources. The second glog stand-in takes precedence.

## Files here

| File | What it is |
|---|---|
| [fabric_sweep.sh](fabric_sweep.sh) | Compiles every listed `.cpp` with `prospero-clang++ -std=c++20 -O1 -fexceptions -frtti`, 8 jobs at a time, and writes `result.txt` (`OK file` or `FAIL file errfile`). |
| [fabric-files.txt](fabric-files.txt) | The 222 files in the sweep (ReactCommon and ReactCxxPlatform minus tests, benchmarks, Android, Apple and JNI). |
| [glog-logging.h](glog-logging.h) | Second version of the glog stand-in. `LOG(...)` now gives a real `std::ostream&`, and it adds `LOG_EVERY_N`, `LOG_FIRST_N`, `VLOG_IS_ON`, `GLOG_*` severities and `FlushLogFiles`. |

## Reproduce

```sh
d=/path/to/docs/architecture/rn-probes
R=$TMPDIR/rnps5
mkdir -p "$R/scripts" "$R/inc-fabric2/glog" "$R/probe" "$R/inc" "$R/codegen"
ln -sfn /usr/include/boost "$R/inc/boost"
ln -sfn "$R/src/double-conversion/src" "$R/inc/double-conversion"
cd "$R/codegen"
npm install --ignore-scripts --no-audit --no-fund --legacy-peer-deps @react-native/codegen@0.88.1 react-native@0.88.1
cli=node_modules/@react-native/codegen/lib/cli
node "$cli/combine/combine-js-to-schema-cli.js" schema.json node_modules/react-native/src
node "$cli/generators/generate-all.js" schema.json FBReactNativeSpec generated/FBReactNativeSpec com.facebook.fbreact.specs
cp "$d/fabric_sweep.sh" "$R/scripts/fabric_sweep2.sh"
cp "$d/glog-logging.h" "$R/inc-fabric2/glog/logging.h"
ln -sfn /usr/include/nlohmann "$R/inc-fabric2/nlohmann"   # header-only JSON, from the host
cp "$d/fabric-files.txt" "$R/probe/fabric-files-222.txt"
cd "$R" && FILES=probe/fabric-files-222.txt bash scripts/fabric_sweep2.sh
```

Output goes to a fresh folder in `$R/probe` (override with `OUT=`). Without `FILES`, pass directories and the script finds the files itself. The run takes about 50 s on 8 jobs.

## Results (2026-12-14)

| Run | OK | Fail |
|---|---|---|
| First sweep (`probe/fabric`, old glog stub) | 205 | 17 |
| Second sweep (include paths and logging) | 209 | 13 |
| Third sweep (generated module specs) | 221 | 1 |

The second sweep fixed four failures.

- `StubViewTree.cpp` and `UIManagerBinding.cpp`: glog stub gaps (temporary stream bound to `std::ostream&`, `LOG_EVERY_N`, `FlushLogFiles(GLOG_INFO)`).
- `ImageManager.cpp` (cxx platform): needs `-I ReactCommon/react/renderer/imagemanager` for its `#include "ImageManager.h"`.
- `PackagerConnection.cpp`: needs `nlohmann/json.hpp`, linked in from the host (header-only).

## Generated module specs

The matching npm packages supplied the JS specs missing from the sparse checkout. React Native codegen generated `FBReactNativeSpec/FBReactNativeSpecJSI.h`. All 12 affected translation units then compiled.

The only remaining source in the list, `DevServerHelper.cpp`, uses SHA-256. A separate compile-only check with the desktop OpenSSL headers succeeded. Keep these headers out of a real target build. Either omit development support and verify that no dependencies remain or supply a target-built library.

```sh
mkdir -p inc-dev
ln -sfn /usr/include/openssl inc-dev/openssl
grep DevServerHelper.cpp probe/fabric-files-222.txt >probe/dev-only.txt
CPLUS_INCLUDE_PATH="$PWD/inc-dev" FILES=probe/dev-only.txt bash scripts/fabric_sweep2.sh
```

## Remaining work

The sweep uses a logging stand-in and checks selected translation units only. A complete target link still needs real dependencies, generated code and platform implementations. The first runtime test should mount a small View/Text tree and verify its update and unmount. The standalone JS test below covers the renderer with a recording host. Native mounting remains untested.

## Desktop renderer test

[render.cjs](render.cjs) bundles the production React Native 0.88.1 JS renderer, React 19.3.0 and Scheduler 0.28.0. [The recording host](recording-host.js) supplies the private interface and an in-memory UI manager. The component mounts a view with text, updates it through React state without replacing the view, then stops the surface. The test checks all three commits.

Run from this directory with the host Hermes build described in the [probe guide](README.md). Generated dependencies and bytecode stay in the disposable build directory.

```sh
set -e
d=$PWD
cd "$TMPDIR/rnps5"
mkdir -p codegen
(
  cd codegen
  npm install --ignore-scripts --no-audit --no-fund --legacy-peer-deps react-native@0.88.1 react@19.3.0 scheduler@0.28.0
  node "$d/render.cjs" > render.js
  ../build/host/bin/hermesc -O -emit-binary -out render.hbc render.js
)
c++ -std=c++20 -O2 -DNDEBUG -Isrc/hermes/API -Isrc/hermes/API/jsi -Isrc/hermes/public \
  "$d/render-lean.cpp" build/host/lib/libhermesvmlean_a.a build/host/jsi/libjsi.a \
  build/host/external/boost/*/libs/context/libboost_context.a \
  -licui18n -licuuc -licudata -o codegen/lean
codegen/lean codegen/render.hbc
```

All 20 fresh desktop VMs passed. The embedded VM needed timer globals that the Hermes CLI already provided. This test rejects delayed timers. Event dispatch, styling, AppRegistry, native Fabric mounting and graphics remain untested. The compiler also warns about console, global and Node references on paths this probe skips.

## Standalone PS5 result

One run passed on December 14, 2026. The [worker](trial/stack_worker.c) confirmed a 2 MiB stack. The production JS renderer committed the initial text, a state update on the same view and an empty surface after unmount. The UI manager recorded these in memory. Nothing was drawn on the phone.

The build appended [app.js](app.js) after the renderer assertions so the existing engine also checked its promise and JSON result. A thrown assertion fails the worker. The desktop and PS5 builds used the same 240,061-byte bundle. The fresh PS5 log reported VM creation 1.8 ms, combined execution 1.0 ms, GC 0.8 ms, teardown 0.6 ms and a successful join. Hermes reported 532 KiB used before forced GC and 372 KiB afterward. These are single-run JS heap measurements, not total process memory.

To rebuild both standalone workers without sending them, start in this directory after installing the packages above.

```sh
set -e
d=$(mktemp -d "$TMPDIR/rnps5/renderer.XXXXXX")
gen=$PWD/render.cjs
(cd "$TMPDIR/rnps5/codegen" && node "$gen") > "$d/test.js"
cat app.js >> "$d/test.js"
make -C trial B="$d" ENGINE_JS="$d/test.js" "$d/stack_worker" "$d/stack_worker.elf"
"$d/stack_worker"
```
