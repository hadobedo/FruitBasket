#!/usr/bin/env bash
# Prepare host and PS5 dependencies in a dedicated build tree.
set -euo pipefail
: "${TMPDIR:?Set TMPDIR to a disk-backed scratch directory}"
here=$(cd "$(dirname "$0")" && pwd)
export RNPS5=${RNPS5:-"$TMPDIR/rnps5"}
[[ $RNPS5 = /* ]] || { echo "RNPS5 must be an absolute path" >&2; exit 1; }
sdk=${PS5_PAYLOAD_SDK:-"$HOME/.local/opt/ps5-payload-sdk"}
export LLVM_CONFIG=${LLVM_CONFIG:-$(command -v llvm-config)}
jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-4}
rev=9a115f15785851f4ff2747ebb090ddd066fc8ad2
test -x "$sdk/bin/prospero-cmake" || { echo "Set PS5_PAYLOAD_SDK to your PS5 SDK directory" >&2; exit 1; }
mkdir -p "$RNPS5"
cd "$RNPS5"
mkdir -p src stub codegen
if [[ ! -d src/hermes/.git ]]; then
  git init -q src/hermes
fi
if ! git -C src/hermes rev-parse --verify --quiet HEAD >/dev/null; then
  git -C src/hermes fetch --depth=1 https://github.com/facebook/hermes.git "$rev"
  git -C src/hermes checkout --detach FETCH_HEAD
fi
[[ $(git -C src/hermes rev-parse HEAD) == "$rev" ]] || { echo "Wrong Hermes revision. Choose a fresh RNPS5 directory." >&2; exit 1; }
patch="$here/toolchain/hermes.patch"
if ! git -C src/hermes apply --reverse --check "$patch" 2>/dev/null; then
  git -C src/hermes apply "$patch"
fi

ar rcs stub/libm.a
common=(-G Ninja -S src/hermes -DCMAKE_BUILD_TYPE=Release -DHERMES_ENABLE_DEBUGGER=OFF -DHERMES_ENABLE_INTL=OFF)
cmake "${common[@]}" -B build/host
cmake --build build/host -j "$jobs" --target hermesc hermesvmlean_a jsi
"$sdk/bin/prospero-cmake" "${common[@]}" -B build/ps5 \
  -DCMAKE_EXE_LINKER_FLAGS="-L$PWD/stub" \
  -DIMPORT_HOST_COMPILERS="$PWD/build/host/ImportHostCompilers.cmake" \
  -DHERMES_UNICODE_LITE=ON -DICU_FOUND=1 -DHERMES_ALLOW_BOOST_CONTEXT=0 -DHERMES_ENABLE_TOOLS=OFF -DHERMES_ENABLE_TEST_SUITE=OFF
cmake --build build/ps5 -j "$jobs" --target hermesvmlean_a jsi
# (npm ci installs everything again and makes the files new, so only when the packages changed)
lock="$(node --version) $(cat "$here"/toolchain/package{,-lock}.json | sha256sum | cut -d' ' -f1)"
if [[ ! -d codegen/node_modules || $(cat codegen/.installed 2>/dev/null) != "$lock" ]]; then
  rm -f codegen/.installed
  cp "$here"/toolchain/package{,-lock}.json codegen/
  (cd codegen && npm ci --ignore-scripts --no-audit --no-fund)
  echo "$lock" > codegen/.installed
fi
bash "$here/setup-tls.sh"
