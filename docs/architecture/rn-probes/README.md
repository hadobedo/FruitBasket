# Standalone engine and layout probes

For the on-device checks, see [Hermes and phone display trial](trial/README.md).

These are two small programs for the [PS5 feasibility study](../react-native-ps5.md). Neither mounts a React Native component. The patches capture the experiment and are unsuitable for production. In particular, Hermes skips two alignment checks and stubs memory statistics.

## Source layout

Set `d` to the absolute path of this directory. Work in a separate directory under `$TMPDIR` with clean checkouts at these revisions.

| Directory | Source |
|---|---|
| src/hermes | [Hermes 9a115f1](https://github.com/facebook/hermes/tree/9a115f15785851f4ff2747ebb090ddd066fc8ad2) |
| src/rn | [React Native c30b7f8](https://github.com/facebook/react-native/tree/c30b7f86850d47422637a64c70508e7411dbd8ea) |
| src/folly | [Folly 0660ead](https://github.com/facebook/folly/tree/0660ead5b610047a279cc291129e98e3f2a1fc37) |

## Build notes

For the standalone SDK, use the [tested bootstrap script](../../../sdk/react-native/bootstrap.sh). The commands below are for the original experiments. [Folly's patch](folly.patch) was used only for the separate React Native compile survey. The empty math archive satisfies CMake checks on this SDK, which provides math in libc.

```sh
git -C src/hermes apply "$d/hermes.patch"
export LLVM_CONFIG=/usr/bin/llvm-config
S="$HOME/.local/opt/ps5-payload-sdk"
mkdir -p stub
ar rcs stub/libm.a
cmake -G Ninja -S src/hermes -B build/host -DCMAKE_BUILD_TYPE=Release \
  -DHERMES_ENABLE_DEBUGGER=OFF -DHERMES_ENABLE_INTL=OFF
cmake --build build/host --target hermesc hermesvmlean_a jsi
"$S/bin/prospero-cmake" -G Ninja -S src/hermes -B build/ps5 \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXE_LINKER_FLAGS="-L$PWD/stub" \
  -DIMPORT_HOST_COMPILERS="$PWD/build/host/ImportHostCompilers.cmake" \
  -DHERMES_UNICODE_LITE=ON -DICU_FOUND=1 -DHERMES_ENABLE_INTL=OFF \
  -DHERMES_ALLOW_BOOST_CONTEXT=0 -DHERMES_ENABLE_DEBUGGER=OFF -DHERMES_ENABLE_TOOLS=OFF -DHERMES_ENABLE_TEST_SUITE=OFF
cmake --build build/ps5 --target hermesvmlean_a jsi
```

## Link the probes

Run in the same shell. Generate the bytecode with the matching host compiler. Run xxd in the output directory so its symbol names match [the probe](hermesprobe.cpp).

```sh
out=$(mktemp -d)
common=src/rn/packages/react-native/ReactCommon
build/host/bin/hermesc -O -emit-binary -out "$out/app.hbc" "$d/app.js"
(cd "$out" && xxd -i app.hbc | sed 's/^unsigned/extern "C" const unsigned/' > app_hbc.cpp)
"$S/bin/prospero-clang++" -std=c++20 -O2 -Isrc/hermes/API -Isrc/hermes/public \
  -I"$common/jsi" "$d/hermesprobe.cpp" "$out/app_hbc.cpp" \
  build/ps5/lib/libhermesvmlean_a.a "$common/jsi/jsi/jsi.cpp" -lpthread -o "$out/hermes.elf"
"$S/bin/prospero-clang++" -std=c++20 -O2 -I"$common/yoga" "$d/yogatest.cpp" \
  $(find "$common/yoga/yoga" -name '*.cpp') -o "$out/yoga.elf"
file "$out/"*.elf
```

Desktop reference output for [app.js](app.js) and [Yoga](yogatest.cpp), in order. The last value on the first line checks that the promise callback ran.

```text
{"sum":499500,"len":1000,"last":"row 999","mapLen":1} answer=42
4 4 248 77
4 89 248 78
4 175 248 77
```
